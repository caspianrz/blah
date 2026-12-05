#include "internal/blah_resource_platform.h"
#include <algorithm>
#include <atomic>
#include <blah_hardware.h>
#include <cmath>
#include <condition_variable>
#include <mutex>
#if !defined(__EMSCRIPTEN__) && !defined(BLAH_NO_THREADING)
#include <thread>
#endif

namespace Blah {
	namespace {
		using Metric   = ResourceMetric;
		using Category = ResourceCategory;
		using Clock	   = ResourceClock;
		using namespace std::chrono;
		constexpr std::array<ResourceMetadata, resource_metric_count> metrics{{
#define RESOURCE(id, key, unit, category, scope, description)                  \
	{Metric::id,		  key, unit, description, Category::category,          \
	 ResourceScope::scope},
#include <blah_resource_metrics.inc>
#undef RESOURCE
		}};
		struct Ring {
			std::vector<ResourceSample> data;
			std::size_t					next = 0, count = 0;
			void						push(ResourceSample sample) {
				if (data.empty())
					return;
				data[next] = sample;
				next	   = (next + 1) % data.size();
				count	   = std::min(count + 1, data.size());
			}
			const ResourceSample &at(std::size_t index) const {
				return data[(next + data.size() - count + index) % data.size()];
			}
		};
		struct State {
			std::mutex								lifecycle, mutex;
			std::condition_variable					wake;
			std::atomic<bool>						running{false};
			bool									initialized = false;
			ResourceConfig							config;
			std::array<Ring, resource_metric_count> history;
			ResourceSnapshot						latest;
			Clock::time_point						hardware_at{};
			std::atomic<Clock::duration::rep>		frame_tick{0};
			std::atomic<std::uint64_t>				gpu_time{0};
			std::array<Clock::time_point, resource_category_count> last{};
			std::array<unsigned, resource_category_count>		   generation{};
			ResourcePlatform::Raw								   previous;
			std::optional<double> cpu_allowance;
#if !defined(__EMSCRIPTEN__) && !defined(BLAH_NO_THREADING)
			std::thread worker;
			~State() {
				running = false;
				wake.notify_all();
				if (worker.joinable())
					worker.join();
			}
#endif
		} state;
		constexpr auto index(Category category) {
			return static_cast<std::size_t>(category);
		}
		void publish(Metric metric, Clock::time_point now,
					 std::optional<double> value) {
			const auto i			= static_cast<std::size_t>(metric);
			state.latest.metrics[i] = {now, value};
			state.history[i].push({now, value});
		}
		std::optional<double> utilization(const ResourcePlatform::Raw::Cpu &a,
										  const ResourcePlatform::Raw::Cpu &b) {
			if (a.id != b.id || b.total <= a.total || b.busy < a.busy ||
				b.busy - a.busy > b.total - a.total)
				return {};
			return 100.0 * double(b.busy - a.busy) / double(b.total - a.total);
		}
		std::optional<double> cpu_usage(const ResourceCpuEntry &a,
										const ResourceCpuEntry &b,
										double					elapsed) {
			if (!a.user_seconds || !a.kernel_seconds || !b.user_seconds ||
				!b.kernel_seconds || elapsed <= 0 ||
				*b.user_seconds < *a.user_seconds ||
				*b.kernel_seconds < *a.kernel_seconds)
				return {};
			return 100 *
				   ((*b.user_seconds - *a.user_seconds) +
					(*b.kernel_seconds - *a.kernel_seconds)) /
				   elapsed;
		}
		void sample() {
			const auto				   now = Clock::now();
			ResourcePlatform::Due	   due{};
			decltype(state.last)	   last;
			decltype(state.generation) generation;
			{
				std::lock_guard lock(state.mutex);
				last	   = state.last;
				generation = state.generation;
				for (std::size_t i = 1; i < due.size(); ++i)
					due[i] = state.config.enabled[i] &&
							 (last[i] == Clock::time_point{} ||
							  now - last[i] >= state.config.interval[i]);
			}
			if (std::none_of(due.begin(), due.end(),
							 [](bool value) { return value; }))
				return;
			auto wants = [&](Category category) {
				return due[index(category)];
			};
			bool refresh_hardware =
				wants(Category::Capacity) || wants(Category::Power) ||
				(wants(Category::Cpu) && now - state.hardware_at >= seconds(2));
#ifdef _WIN32
			refresh_hardware = refresh_hardware || wants(Category::Gpu);
#endif
			if (refresh_hardware) {
				HardwareInfo::refresh(state.config.game_path,
									  state.config.save_path);
				state.hardware_at = now;
			}
			ResourcePlatform::Raw raw;
			ResourcePlatform::sample(due, raw);
			auto &old	= state.previous;
			auto &next	= raw.snapshot;
			auto  value = [](const ResourceSnapshot &snapshot, Metric metric) {
				return snapshot[metric].value;
			};
			auto elapsed = [&](Category category) {
				return duration<double>(now - last[index(category)]).count();
			};
			auto continuous = [&](Category category) {
				return last[index(category)] != Clock::time_point{};
			};

			if (wants(Category::Cpu)) {
				const auto limits	 = HardwareInfo::limits();
				auto	   allowance = limits.affinity_logical_cores
										   ? limits.affinity_logical_cores
										   : limits.available_cores;
				if (!allowance)
					allowance = HardwareInfo::cpu().logical_cores;
				std::optional<double> effective;
				if (allowance && *allowance)
					effective = *allowance;
				if (limits.cpu_quota_cores && *limits.cpu_quota_cores > 0)
					effective = effective ? std::min(*effective,
													 *limits.cpu_quota_cores)
										  : limits.cpu_quota_cores;
				if (limits.job_cpu_rate_percent && effective)
					*effective *= *limits.job_cpu_rate_percent / 100;
				if (continuous(Category::Cpu)) {
					if (old.cpu && raw.cpu) {
						if (const auto host = utilization(*old.cpu, *raw.cpu))
							raw.set(Metric::SystemCpu, host);
					}
					const auto usage =
						cpu_usage({0,
								   {},
								   value(old.snapshot, Metric::UserTime),
								   value(old.snapshot, Metric::KernelTime),
								   {}},
								  {0,
								   {},
								   value(next, Metric::UserTime),
								   value(next, Metric::KernelTime),
								   {}},
								  elapsed(Category::Cpu));
					raw.set(Metric::ProcessCpuCore, usage);
					if (usage && effective && *effective > 0 &&
						effective == state.cpu_allowance)
						raw.set(Metric::ProcessCpu, *usage / *effective);
				}
				if (!continuous(Category::Cpu)) {
					raw.set(Metric::SystemCpu, {});
					for (auto &core: next.cores)
						core.utilization.reset();
				}
				state.cpu_allowance = effective;
				for (const auto &core: raw.cores) {
					const auto entry = std::lower_bound(
						old.cores.begin(), old.cores.end(), core.id,
						[](const auto &candidate, unsigned id) {
							return candidate.id < id;
						});
					const auto load =
						continuous(Category::Cpu) && entry != old.cores.end()
							? utilization(*entry, core)
							: std::nullopt;
					next.cores.push_back({core.id,
										  load,
										  core.user_seconds,
										  core.kernel_seconds,
										  {}});
				}
				old.cpu	  = raw.cpu;
				old.cores = std::move(raw.cores);
				old.set(Metric::UserTime, value(next, Metric::UserTime));
				old.set(Metric::KernelTime, value(next, Metric::KernelTime));
			}
			if (wants(Category::Threads)) {
				for (auto &thread: next.threads) {
					const auto previous = std::lower_bound(
						old.snapshot.threads.begin(),
						old.snapshot.threads.end(), thread.id,
						[](const auto &candidate, std::uint64_t id) {
							return candidate.id < id;
						});
					const auto identity = std::lower_bound(
						raw.thread_identity.begin(), raw.thread_identity.end(),
						std::pair<std::uint64_t, std::uint64_t>{thread.id, 0});
					if (continuous(Category::Threads) &&
						previous != old.snapshot.threads.end() &&
						previous->id == thread.id &&
						identity != raw.thread_identity.end() &&
						identity->first == thread.id &&
						std::binary_search(old.thread_identity.begin(),
										   old.thread_identity.end(),
										   *identity))
						thread.utilization = cpu_usage(
							*previous, thread, elapsed(Category::Threads));
				}
				old.snapshot.threads = next.threads;
				old.thread_identity	 = std::move(raw.thread_identity);
			}
			if (wants(Category::Storage)) {
				raw.set(Metric::ReadBytes, raw.read_bytes);
				raw.set(Metric::WriteBytes, raw.write_bytes);
				if (continuous(Category::Storage)) {
					const auto seconds = elapsed(Category::Storage);
					raw.set(Metric::ReadRate,
							ResourcePlatform::rate(old.read_bytes,
												   raw.read_bytes, seconds));
					raw.set(Metric::WriteRate,
							ResourcePlatform::rate(old.write_bytes,
												   raw.write_bytes, seconds));
					raw.set(Metric::ReadOps,
							ResourcePlatform::rate(old.read_ops, raw.read_ops,
												   seconds));
					raw.set(Metric::WriteOps,
							ResourcePlatform::rate(old.write_ops, raw.write_ops,
												   seconds));
				}
				old.read_bytes	= raw.read_bytes;
				old.write_bytes = raw.write_bytes;
				old.read_ops	= raw.read_ops;
				old.write_ops	= raw.write_ops;
			}
			if (wants(Category::Capacity)) {
				const auto storage = HardwareInfo::query().save_storage;
				raw.set(Metric::StorageTotal, storage.total_bytes);
				raw.set(Metric::StorageUsed, storage.used_bytes);
				raw.set(Metric::StorageFree, storage.available_bytes);
			}
			if (wants(Category::Power)) {
				const auto &before = old.throttle_counts;
				const auto &after  = raw.throttle_counts;
				if (continuous(Category::Power) && !before.empty() &&
					before.size() == after.size()) {
					bool valid = true, throttled = false;
					for (std::size_t i = 0; i < before.size(); ++i) {
						valid = valid && before[i].first == after[i].first &&
								before[i].second <= after[i].second;
						throttled =
							throttled || before[i].second < after[i].second;
					}
					if (valid)
						raw.set(Metric::Throttling, throttled ? 1 : 0);
				}
				old.throttle_counts = std::move(raw.throttle_counts);
				old.frequencies_hz	= std::move(raw.frequencies_hz);
				const auto power	= HardwareInfo::power();
				raw.set(Metric::Battery, power.battery_percent);
				if (power.battery)
					raw.set(Metric::BatteryState,
							static_cast<double>(*power.battery));
				if (power.thermal)
					raw.set(Metric::Thermal,
							static_cast<double>(*power.thermal));
			}
			if (wants(Category::Gpu)) {
				const auto nanoseconds =
					state.gpu_time.exchange(0, std::memory_order_relaxed);
				if (nanoseconds)
					raw.set(Metric::GpuTime, double(nanoseconds - 1) / 1e6);
				const auto gpu = HardwareInfo::gpu();
				if (gpu.active_adapter) {
					const auto &adapter = *gpu.active_adapter;
					raw.set(Metric::GpuBudget,
							adapter.local_budget_bytes
								? adapter.local_budget_bytes
								: adapter.recommended_working_set_bytes);
					if (adapter.unified_memory) {
						if (*adapter.unified_memory)
							raw.set(Metric::GpuShared,
									adapter.local_usage_bytes);
						else {
							raw.set(Metric::GpuDedicated,
									adapter.local_usage_bytes);
							raw.set(Metric::GpuShared,
									adapter.nonlocal_usage_bytes);
						}
					} else if (adapter.dedicated_bytes &&
							   *adapter.dedicated_bytes == 0) {
						raw.set(Metric::GpuShared, adapter.local_usage_bytes);
					}
				}
			}

			std::lock_guard lock(state.mutex);
			for (std::size_t i = 1; i < due.size(); ++i) {
				due[i] = due[i] && generation[i] == state.generation[i];
				if (due[i])
					state.last[i] = now;
			}
			for (const auto &info: metrics)
				if (wants(info.category))
					publish(info.metric, now, next[info.metric].value);
			if (wants(Category::Power) || wants(Category::Cpu)) {
				if (wants(Category::Cpu))
					state.latest.cores.swap(next.cores);
				for (auto &core: state.latest.cores) {
					const auto &frequencies = old.frequencies_hz;
					const auto	position	= std::lower_bound(
						frequencies.begin(), frequencies.end(), core.id,
						[](const auto &entry, std::uint64_t id) {
							return entry.first < id;
						});
					core.frequency_hz =
						state.config.enabled[index(Category::Power)] &&
								position != frequencies.end() &&
								position->first == core.id
							? std::optional<double>(position->second)
							: std::nullopt;
				}
			}
			if (wants(Category::Threads))
				state.latest.threads.swap(next.threads);
			state.latest.sample_duration = Clock::now() - now;
			state.latest.timestamp = std::max(now, state.latest.timestamp);
		}
		void stop_locked() {
			state.running = false;
			state.wake.notify_all();
#if !defined(__EMSCRIPTEN__) && !defined(BLAH_NO_THREADING)
			if (state.worker.joinable())
				state.worker.join();
#endif
		}
	} // namespace

	const std::array<ResourceMetadata, resource_metric_count> &
	ResourceMonitor::metadata() {
		return metrics;
	}
	std::optional<ResourceMetric>
	ResourceMonitor::metric(std::string_view key) {
		for (const auto &info: metrics)
			if (info.key == key)
				return info.metric;
		return {};
	}
	void ResourceMonitor::initialize(ResourceConfig config) {
		std::lock_guard lifecycle(state.lifecycle);
		stop_locked();
		std::lock_guard lock(state.mutex);
		config.retention =
			std::clamp(config.retention, seconds(1), seconds(3600));
		config.samples_per_metric =
			std::clamp<std::size_t>(config.samples_per_metric, 1, 120000);
		for (std::size_t i = 0; i < config.interval.size(); ++i)
			config.interval[i] =
				std::clamp(config.interval[i],
						   milliseconds(i == index(Category::Frame) ? 0 : 10),
						   milliseconds(60000));
		state.config	  = std::move(config);
		state.latest	  = {};
		state.last		  = {};
		state.previous	  = {};
		state.hardware_at = {};
		state.frame_tick  = 0;
		state.gpu_time	  = 0;
		state.cpu_allowance.reset();
		for (const auto &info: metrics) {
			auto &ring = state.history[static_cast<std::size_t>(info.metric)];
			const auto interval =
				info.category == Category::Frame
					? 8
					: state.config.interval[index(info.category)].count();
			ring = {};
			ring.data.resize(std::min(
				state.config.samples_per_metric,
				static_cast<std::size_t>(
					state.config.retention.count() * 1000 / interval + 1)));
		}
		state.initialized = true;
	}
	void ResourceMonitor::start() {
		std::lock_guard lifecycle(state.lifecycle);
		if (!state.initialized || state.running)
			return;
		{
			std::lock_guard lock(state.mutex);
			state.last		 = {};
			state.frame_tick = 0;
		}
		state.running = true;
#if !defined(__EMSCRIPTEN__) && !defined(BLAH_NO_THREADING)
		state.worker = std::thread([] {
			while (state.running) {
				sample();
				std::unique_lock lock(state.mutex);
				state.wake.wait_for(lock, milliseconds(10),
									[] { return !state.running; });
			}
		});
#endif
	}
	void ResourceMonitor::stop() {
		std::lock_guard lifecycle(state.lifecycle);
		stop_locked();
	}
	void ResourceMonitor::shutdown() {
		std::lock_guard lifecycle(state.lifecycle);
		stop_locked();
		std::lock_guard lock(state.mutex);
		state.initialized = false;
		state.latest	  = {};
		state.history	  = {};
		state.previous	  = {};
	}
	void ResourceMonitor::update(double target_fps) {
		if (!state.running)
			return;
		const auto now		= Clock::now();
		const auto previous = state.frame_tick.exchange(
			now.time_since_epoch().count(), std::memory_order_relaxed);
		{
			std::unique_lock lock(state.mutex, std::try_to_lock);
			const auto		 frame = index(Category::Frame);
			if (lock && state.running && state.config.enabled[frame]) {
				auto &last = state.last[frame];
				if (last == Clock::time_point{} ||
					now - last >= state.config.interval[frame]) {
					const auto seconds =
						duration<double>(
							now - Clock::time_point(Clock::duration(previous)))
							.count();
					if (previous && seconds > 0) {
						publish(Metric::FrameTime, now, seconds * 1000);
						publish(Metric::Fps, now, 1 / seconds);
						if (std::isfinite(target_fps) && target_fps > 0) {
							publish(
								Metric::Dropped, now,
								std::max(0.0, std::floor(seconds * target_fps +
														 0.05) -
												  1));
							publish(Metric::Spike, now,
									seconds * target_fps >= 2
										? std::optional<double>(seconds * 1000)
										: std::nullopt);
						}
					}
					last				   = now;
					state.latest.timestamp = now;
				}
			}
		}
#if defined(__EMSCRIPTEN__) || defined(BLAH_NO_THREADING)
		sample();
#endif
	}
	ResourceSnapshot ResourceMonitor::snapshot() {
		std::lock_guard lock(state.mutex);
		return state.latest;
	}
	ResourceSample ResourceMonitor::current(ResourceMetric metric) {
		std::lock_guard lock(state.mutex);
		const auto		i = static_cast<std::size_t>(metric);
		return i < metrics.size() ? state.latest.metrics[i] : ResourceSample{};
	}
	bool ResourceMonitor::is_available(ResourceMetric metric) {
		return current(metric).value.has_value();
	}
	void ResourceMonitor::history(ResourceMetric metric, duration<double> span,
								  std::vector<ResourceSample> &output,
								  Clock::time_point end, std::size_t limit) {
		output.clear();
		const auto i = static_cast<std::size_t>(metric);
		if (i >= metrics.size() || !std::isfinite(span.count()) ||
			span.count() <= 0)
			return;
		std::unique_lock lock(state.mutex);
		const auto		&ring = state.history[i];
		const auto		 start =
			end - duration_cast<Clock::duration>(
					  std::min(span, duration<double>(state.config.retention)));
		auto bound = [&](Clock::time_point time, bool inclusive) {
			std::size_t first = 0, last = ring.count;
			while (first < last) {
				const auto mid = first + (last - first) / 2;
				if (ring.at(mid).timestamp < time ||
					(inclusive && ring.at(mid).timestamp == time))
					first = mid + 1;
				else
					last = mid;
			}
			return first;
		};
		for (;;) {
			const auto last	 = bound(end, true);
			auto	   first = bound(start, false);
			if (limit && last - first > limit)
				first = last - limit;
			if (last - first <= output.capacity()) {
				for (; first < last; ++first)
					output.push_back(ring.at(first));
				return;
			}
			const auto capacity = last - first;
			lock.unlock();
			output.reserve(capacity);
			lock.lock();
		}
	}
	std::vector<ResourceSample>
	ResourceMonitor::history(ResourceMetric metric, duration<double> span) {
		std::vector<ResourceSample> result;
		history(metric, span, result);
		return result;
	}
	ResourceStatistics ResourceMonitor::statistics(ResourceMetric	 metric,
												   duration<double>	 span,
												   Clock::time_point end) {
		std::vector<ResourceSample> samples;
		history(metric, span, samples, end);
		return ResourcePlatform::summarize(samples,
										   metric == Metric::FrameTime);
	}
	void ResourceMonitor::set_sampling_interval(Category	 category,
												milliseconds interval) {
		std::lock_guard lock(state.mutex);
		if (index(category) < resource_category_count)
			state.config.interval[index(category)] = std::clamp(
				interval, milliseconds(category == Category::Frame ? 0 : 10),
				milliseconds(60000));
	}
	void ResourceMonitor::set_enabled(Category category, bool enabled) {
		std::lock_guard lock(state.mutex);
		const auto		i = index(category);
		if (i >= resource_category_count || state.config.enabled[i] == enabled)
			return;
		state.config.enabled[i] = enabled;
		state.last[i]			= {};
		++state.generation[i];
		if (category == Category::Frame)
			state.frame_tick = 0;
		if (!enabled) {
			for (const auto &info: metrics)
				if (info.category == category)
					publish(info.metric, Clock::now(), {});
			if (category == Category::Cpu)
				state.latest.cores.clear();
			if (category == Category::Threads)
				state.latest.threads.clear();
			if (category == Category::Power)
				for (auto &core: state.latest.cores)
					core.frequency_hz.reset();
			if (category == Category::Gpu)
				state.gpu_time = 0;
		}
	}
	void ResourceMonitor::reset_history() {
		std::lock_guard lock(state.mutex);
		for (auto &ring: state.history)
			ring.next = ring.count = 0;
	}

	void ResourcePlatform::submit_gpu_time(std::uint64_t nanoseconds) {
		if (nanoseconds != UINT64_MAX && state.running)
			state.gpu_time.store(nanoseconds + 1, std::memory_order_relaxed);
	}
	std::optional<double>
	ResourcePlatform::rate(std::optional<std::uint64_t> before,
						   std::optional<std::uint64_t> after, double seconds) {
		if (!before || !after || *after < *before || !std::isfinite(seconds) ||
			seconds <= 0)
			return {};
		return double(*after - *before) / seconds;
	}
	ResourceStatistics
	ResourcePlatform::summarize(const std::vector<ResourceSample> &samples,
								bool							   frame_time) {
		ResourceStatistics result;
		if (samples.empty())
			return result;
		result.current = samples.back().value;
		std::vector<double> sorted;
		sorted.reserve(samples.size());
		double		mean = 0, squared = 0, recent = 0;
		std::size_t recent_count = 0;
		const auto	recent_start = samples.back().timestamp - seconds(5);
		for (const auto &sample: samples) {
			if (!sample.value || !std::isfinite(*sample.value))
				continue;
			const auto value = *sample.value;
			sorted.push_back(value);
			const auto delta = value - mean;
			mean += delta / sorted.size();
			squared += delta * (value - mean);
			if (sample.timestamp >= recent_start) {
				recent += value;
				++recent_count;
			}
		}
		if (sorted.empty())
			return result;
		std::sort(sorted.begin(), sorted.end());
		auto percentile = [&](double p) {
			const double rank  = p * (sorted.size() - 1);
			const auto	 lower = static_cast<std::size_t>(rank);
			const auto	 upper = static_cast<std::size_t>(std::ceil(rank));
			return sorted[lower] +
				   (sorted[upper] - sorted[lower]) * (rank - lower);
		};
		result.count   = sorted.size();
		result.minimum = sorted.front();
		result.maximum = sorted.back();
		result.average = mean;
		if (recent_count)
			result.rolling_average = recent / recent_count;
		result.median = percentile(0.5);
		result.p95	  = percentile(0.95);
		result.p99	  = percentile(0.99);
		result.p999	  = percentile(0.999);
		result.standard_deviation =
			std::sqrt(std::max(0.0, squared / sorted.size()));
		if (frame_time) {
			const auto count = (sorted.size() + 99) / 100;
			double	   slow	 = 0;
			for (auto it = sorted.rbegin(); it != sorted.rbegin() + count; ++it)
				slow += *it;
			if (slow > 0)
				result.one_percent_low = 1000 * count / slow;
		}
		return result;
	}
} // namespace Blah
