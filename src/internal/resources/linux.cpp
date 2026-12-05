#include "../blah_resource_platform.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/resource.h>
#include <unistd.h>

namespace Blah::ResourcePlatform {
	namespace {
		using Metric   = ResourceMetric;
		using Category = ResourceCategory;
		double timeval_seconds(timeval value) {
			return value.tv_sec + value.tv_usec / 1e6;
		}
		void cpu(Raw &raw) {
			rusage usage{};
			if (getrusage(RUSAGE_SELF, &usage) == 0) {
				raw.set(Metric::UserTime, timeval_seconds(usage.ru_utime));
				raw.set(Metric::KernelTime, timeval_seconds(usage.ru_stime));
			}
			const auto	  ticks = sysconf(_SC_CLK_TCK);
			std::ifstream file("/proc/stat");
			std::string	  line;
			while (std::getline(file, line) && line.compare(0, 3, "cpu") == 0) {
				std::istringstream input(line);
				std::string		   name;
				std::uint64_t user, nice, sys, idle, wait, irq, softirq, steal;
				if (!(input >> name >> user >> nice >> sys >> idle >> wait >>
					  irq >> softirq >> steal))
					continue;
				const auto busy = user + nice + sys + irq + softirq + steal;
				Raw::Cpu   entry{0, busy, busy + idle + wait};
				if (ticks > 0) {
					entry.user_seconds	 = double(user + nice) / ticks;
					entry.kernel_seconds = double(sys + irq + softirq) / ticks;
				}
				if (name == "cpu") {
					raw.cpu = entry;
					raw.set(Metric::SystemUserTime, entry.user_seconds);
					raw.set(Metric::SystemKernelTime, entry.kernel_seconds);
				} else if (name.size() > 3 &&
						   name.find_first_not_of("0123456789", 3) ==
							   std::string::npos) {
					entry.id =
						static_cast<unsigned>(std::stoul(name.substr(3)));
					raw.cores.push_back(entry);
				}
			}
			std::sort(raw.cores.begin(), raw.cores.end(),
					  [](const auto &a, const auto &b) { return a.id < b.id; });
		}
		void threads(Raw &raw) {
			const auto ticks = sysconf(_SC_CLK_TCK);
			if (ticks <= 0)
				return;
			std::error_code						error;
			std::filesystem::directory_iterator it("/proc/self/task", error),
				end;
			unsigned count = 0;
			for (; !error && it != end; it.increment(error)) {
				++count;
				std::ifstream file(it->path() / "stat");
				std::string	  line;
				if (!std::getline(file, line))
					continue;
				const auto name_end = line.rfind(')');
				if (name_end == std::string::npos)
					continue;
				unsigned		   id;
				std::istringstream prefix(line);
				if (!(prefix >> id))
					continue;
				std::istringstream values(line.substr(name_end + 1));
				std::string		   ignore;
				for (int field = 3; field < 14; ++field)
					values >> ignore;
				std::uint64_t user, kernel, start;
				values >> user >> kernel;
				for (int field = 16; field < 22; ++field)
					values >> ignore;
				if (values >> start) {
					raw.snapshot.threads.push_back({id,
													{},
													double(user) / ticks,
													double(kernel) / ticks,
													{}});
					raw.thread_identity.emplace_back(id, start);
				}
			}
			if (!error)
				raw.set(Metric::ThreadCount, count);
			std::sort(raw.snapshot.threads.begin(), raw.snapshot.threads.end(),
					  [](const auto &a, const auto &b) { return a.id < b.id; });
			std::sort(raw.thread_identity.begin(), raw.thread_identity.end());
		}
		template<class Visitor>
		void values(const char *path, Visitor visit) {
			std::ifstream file(path);
			std::string	  line;
			while (std::getline(file, line)) {
				std::istringstream input(line);
				std::string		   key, unit;
				std::uint64_t	   value;
				if (input >> key >> value) {
					input >> unit;
					visit(key, value, unit);
				}
			}
		}
		void memory(Raw &raw) {
			std::optional<double> total, available, swap_total, swap_free;
			values("/proc/meminfo",
				   [&](const std::string &key, auto value, const auto &) {
					   const double bytes = double(value) * 1024;
					   if (key == "MemTotal:")
						   total = bytes;
					   if (key == "MemAvailable:")
						   available = bytes;
					   if (key == "SwapTotal:")
						   swap_total = bytes;
					   if (key == "SwapFree:")
						   swap_free = bytes;
				   });
			raw.set(Metric::RamTotal, total);
			raw.set(Metric::RamAvailable, available);
			if (total && available && *total >= *available)
				raw.set(Metric::RamUsed, *total - *available);
			if (swap_total && swap_free && *swap_total >= *swap_free)
				raw.set(Metric::Swap, *swap_total - *swap_free);
			values("/proc/self/status",
				   [&](const std::string &key, auto value, const auto &unit) {
					   if (unit != "kB")
						   return;
					   const double bytes = double(value) * 1024;
					   if (key == "VmRSS:")
						   raw.set(Metric::Resident, bytes);
					   if (key == "VmSize:")
						   raw.set(Metric::Virtual, bytes);
					   if (key == "VmHWM:")
						   raw.set(Metric::Peak, bytes);
					   if (key == "VmSwap:")
						   raw.set(Metric::ProcessSwap, bytes);
				   });
			std::optional<double> private_clean, private_dirty, shared_clean,
				shared_dirty;
			values("/proc/self/smaps_rollup",
				   [&](const std::string &key, auto value, const auto &) {
					   const double bytes = double(value) * 1024;
					   if (key == "Private_Clean:")
						   private_clean = bytes;
					   if (key == "Private_Dirty:")
						   private_dirty = bytes;
					   if (key == "Shared_Clean:")
						   shared_clean = bytes;
					   if (key == "Shared_Dirty:")
						   shared_dirty = bytes;
				   });
			if (private_clean && private_dirty)
				raw.set(Metric::Private, *private_clean + *private_dirty);
			if (shared_clean && shared_dirty)
				raw.set(Metric::Shared, *shared_clean + *shared_dirty);
		}
		void gpu(Raw &raw) {
			std::error_code						error;
			std::filesystem::directory_iterator it("/sys/class/drm", error),
				end;
			std::filesystem::path device;
			for (; !error && it != end; it.increment(error)) {
				const auto name = it->path().filename().string();
				if (name.size() <= 4 || name.compare(0, 4, "card") != 0 ||
					name.find_first_not_of("0123456789", 4) !=
						std::string::npos)
					continue;
				// Without matching a renderer PCI address, report usage only
				// for a sole DRM card.
				if (!device.empty())
					return;
				device = it->path() / "device";
			}
			if (error || device.empty())
				return;
			std::ifstream usage(device / "gpu_busy_percent");
			double		  percent;
			if (usage >> percent && percent >= 0 && percent <= 100)
				raw.set(Metric::GpuUse, percent);
		}
		void power(Raw &raw) {
			std::error_code						error;
			std::filesystem::directory_iterator it("/sys/devices/system/cpu",
												   error),
				end;
			double total = 0;
			for (; !error && it != end; it.increment(error)) {
				const auto name = it->path().filename().string();
				if (name.size() <= 3 || name.compare(0, 3, "cpu") != 0 ||
					name.find_first_not_of("0123456789", 3) !=
						std::string::npos)
					continue;
				const auto id =
					static_cast<unsigned>(std::stoul(name.substr(3)));
				std::ifstream file(it->path() / "cpufreq/scaling_cur_freq");
				double		  frequency;
				if (file >> frequency && frequency > 0) {
					total += frequency * 1000;
					raw.frequencies_hz.emplace_back(id, frequency * 1000);
				}
				std::ifstream throttle(it->path() /
									   "thermal_throttle/core_throttle_count");
				std::uint64_t count;
				if (throttle >> count)
					raw.throttle_counts.emplace_back(id, count);
			}
			std::sort(raw.frequencies_hz.begin(), raw.frequencies_hz.end());
			std::sort(raw.throttle_counts.begin(), raw.throttle_counts.end());
			if (!raw.frequencies_hz.empty())
				raw.set(Metric::Frequency, total / raw.frequencies_hz.size());
		}
	} // namespace
	void sample(const Due &flags, Raw &raw) {
		if (due(flags, Category::Cpu))
			cpu(raw);
		if (due(flags, Category::Threads))
			threads(raw);
		if (due(flags, Category::Memory))
			memory(raw);
		if (due(flags, Category::Power))
			power(raw);
		if (due(flags, Category::Gpu))
			gpu(raw);
		if (due(flags, Category::Storage))
			values("/proc/self/io",
				   [&](const std::string &key, auto value, const auto &) {
					   if (key == "read_bytes:")
						   raw.read_bytes = value;
					   if (key == "write_bytes:")
						   raw.write_bytes = value;
					   // syscr/syscw include sockets and cached I/O, so they
					   // cannot measure storage IOPS.
				   });
	}
} // namespace Blah::ResourcePlatform
