#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace Blah {
	using ResourceClock = std::chrono::steady_clock;
	enum class ResourceCategory {
		Frame,
		Cpu,
		Threads,
		Memory,
		Gpu,
		Storage,
		Network,
		Power,
		Capacity,
		Count
	};
	enum class ResourceScope { System, Process, Device };
	enum class ResourceMetric {
#define RESOURCE(id, key, unit, category, scope, description) id,
#include "blah_resource_metrics.inc"
#undef RESOURCE
		Count
	};
	inline constexpr auto resource_metric_count =
		static_cast<std::size_t>(ResourceMetric::Count);
	inline constexpr auto resource_category_count =
		static_cast<std::size_t>(ResourceCategory::Count);

	struct ResourceMetadata {
		ResourceMetric	 metric;
		std::string_view key, unit, description;
		ResourceCategory category;
		ResourceScope	 scope;
	};
	struct ResourceSample {
		ResourceClock::time_point timestamp;
		std::optional<double>	  value;
	};
	struct ResourceCpuEntry {
		std::uint64_t		  id;
		std::optional<double> utilization, user_seconds, kernel_seconds,
			frequency_hz;
	};
	struct ResourceSnapshot {
		ResourceClock::time_point						  timestamp;
		std::chrono::duration<double>					  sample_duration{};
		std::array<ResourceSample, resource_metric_count> metrics{};
		std::vector<ResourceCpuEntry>					  cores, threads;
		const ResourceSample &operator[](ResourceMetric metric) const {
			return metrics[static_cast<std::size_t>(metric)];
		}
	};
	struct ResourceStatistics {
		std::size_t			  count = 0;
		std::optional<double> current, minimum, maximum, average,
			rolling_average;
		std::optional<double> median, standard_deviation, p95, p99, p999,
			one_percent_low;
	};
	struct ResourceConfig {
		std::array<std::chrono::milliseconds, resource_category_count> interval{
			std::chrono::milliseconds(0),	 std::chrono::milliseconds(250),
			std::chrono::milliseconds(500),	 std::chrono::milliseconds(500),
			std::chrono::milliseconds(500),	 std::chrono::milliseconds(1000),
			std::chrono::milliseconds(1000), std::chrono::milliseconds(2000),
			std::chrono::milliseconds(5000)};
		std::array<bool, resource_category_count> enabled{
			true, true, true, true, true, true, true, true, true};
		std::chrono::seconds  retention{300};
		std::size_t			  samples_per_metric = 36000;
		std::filesystem::path game_path, save_path;
	};

	class ResourceMonitor {
	  public:
		static void				initialize(ResourceConfig config = {});
		static void				shutdown();
		static void				start();
		static void				stop();
		static void				update(double target_fps = 0);
		static ResourceSnapshot snapshot();
		static ResourceSample	current(ResourceMetric metric);
		static const std::array<ResourceMetadata, resource_metric_count>									  &
		metadata();
		static std::optional<ResourceMetric> metric(std::string_view key);
		static void
		history(ResourceMetric metric, std::chrono::duration<double> duration,
				std::vector<ResourceSample> &output,
				ResourceClock::time_point	 end   = ResourceClock::now(),
				std::size_t					 limit = 0);
		static std::vector<ResourceSample>
		history(ResourceMetric metric, std::chrono::duration<double> duration);
		static ResourceStatistics
		statistics(ResourceMetric				 metric,
				   std::chrono::duration<double> duration,
				   ResourceClock::time_point	 end = ResourceClock::now());
		static void set_sampling_interval(ResourceCategory			category,
										  std::chrono::milliseconds interval);
		static void set_enabled(ResourceCategory category, bool enabled);
		static bool is_available(ResourceMetric metric);
		static void reset_history();
	};
} // namespace Blah
