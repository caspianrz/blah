#include "blah_hardware_platform.h"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <climits>
#include <fstream>
#include <map>
#include <sched.h>
#include <set>
#include <sstream>
#include <string_view>
#include <sys/utsname.h>
#include <tuple>
#include <unistd.h>

namespace Blah::HardwarePlatform {
	namespace {
		namespace fs = std::filesystem;
		using Bytes = std::uint64_t;
		const fs::path cpu_root = "/sys/devices/system/cpu";

		std::string trim(std::string value) {
			const auto first = value.find_first_not_of(" \t\r\n");
			if (first == std::string::npos)
				return {};
			return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
		}

		std::string line(const fs::path &path) {
			std::ifstream file(path);
			std::string value;
			std::getline(file, value);
			return trim(std::move(value));
		}

		std::optional<Bytes> number(std::string_view value, int base = 10) {
			if (base == 16 && value.substr(0, 2) == "0x")
				value.remove_prefix(2);
			Bytes result{};
			const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result, base);
			if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size())
				return result;
			return {};
		}

		std::vector<unsigned> cpu_list(std::string_view list) {
			std::vector<unsigned> cpus;
			while (!list.empty()) {
				const auto comma = list.find(',');
				const auto range = list.substr(0, comma);
				const auto dash = range.find('-');
				const auto first = number(range.substr(0, dash));
				const auto last = dash == std::string_view::npos ? first : number(range.substr(dash + 1));
				if (!first || !last || *last < *first || *last >= 1024 * 1024)
					return {};
				for (auto cpu = *first; cpu <= *last; ++cpu)
					cpus.push_back(static_cast<unsigned>(cpu));
				if (comma == std::string_view::npos)
					break;
				list.remove_prefix(comma + 1);
			}
			return cpus;
		}

		void cpu_identity(CpuHardwareInfo &cpu) {
			std::ifstream file("/proc/cpuinfo");
			std::string entry;
			std::set<std::string> vendors, models;
			while (std::getline(file, entry)) {
				const auto colon = entry.find(':');
				if (colon == std::string::npos)
					continue;
				const auto key = trim(entry.substr(0, colon));
				const auto value = trim(entry.substr(colon + 1));
				if (value.empty())
					continue;
				if (key == "vendor_id" || key == "CPU implementer")
					vendors.insert(value);
				if (key == "model name")
					models.insert(value);
			}
			if (vendors.size() == 1)
				cpu.vendor = *vendors.begin();
			if (models.size() == 1)
				cpu.model = *models.begin();
		}

		void topology(CpuHardwareInfo &cpu) {
			auto cpus = cpu_list(line(cpu_root / "present"));
			if (cpus.empty()) {
				if (const auto count = sysconf(_SC_NPROCESSORS_CONF); count > 0)
					cpu.logical_cores = static_cast<unsigned>(count);
				return;
			}
			cpu.logical_cores = static_cast<unsigned>(cpus.size());
			std::set<std::string> cores;
			std::map<Bytes, std::set<std::string>> capacity_classes;
			std::set<Bytes> frequencies;
			bool complete_topology = true, complete_capacity = true, complete_frequency = true;
			using Cache = std::tuple<unsigned, std::string, Bytes, std::optional<unsigned>>;
			std::set<Cache> caches;
			for (const auto id : cpus) {
				const auto dir = cpu_root / ("cpu" + std::to_string(id));
				auto siblings = line(dir / "topology/core_cpus_list");
				if (siblings.empty())
					siblings = line(dir / "topology/thread_siblings_list");
				if (siblings.empty())
					complete_topology = false;
				else
					cores.insert(siblings);
				const auto capacity = number(line(dir / "cpu_capacity"));
				if (capacity && !siblings.empty())
					capacity_classes[*capacity].insert(siblings);
				else
					complete_capacity = false;
				const auto base = number(line(dir / "cpufreq/base_frequency"));
				if (base && *base <= UINT64_MAX / 1000)
					frequencies.insert(*base * 1000);
				else
					complete_frequency = false;

				std::error_code error;
				for (fs::directory_iterator it(dir / "cache", error), end; !error && it != end; it.increment(error)) {
					if (it->path().filename().string().rfind("index", 0) != 0)
						continue;
					const auto level = number(line(it->path() / "level"));
					const auto kind = line(it->path() / "type");
					auto size = line(it->path() / "size");
					const auto suffix = size.empty() ? '\0' : size.back();
					const Bytes multiplier = suffix == 'K' ? 1024 : suffix == 'M' ? 1048576 : 1;
					if (multiplier != 1)
						size.pop_back();
					const auto bytes = number(size);
					const auto shared = cpu_list(line(it->path() / "shared_cpu_list"));
					std::optional<unsigned> sharing;
					if (!shared.empty())
						sharing = static_cast<unsigned>(shared.size());
					if (level && bytes && *bytes <= UINT64_MAX / multiplier)
						caches.emplace(static_cast<unsigned>(*level), kind, *bytes * multiplier, sharing);
				}
			}
			if (complete_topology)
				cpu.physical_cores = static_cast<unsigned>(cores.size());
			if (complete_capacity && capacity_classes.size() == 2 &&
				capacity_classes.begin()->second.size() + capacity_classes.rbegin()->second.size() == cores.size()) {
				cpu.efficiency_cores = static_cast<unsigned>(capacity_classes.begin()->second.size());
				cpu.performance_cores = static_cast<unsigned>(capacity_classes.rbegin()->second.size());
			}
			if (complete_frequency && frequencies.size() == 1)
				cpu.nominal_frequency_hz = *frequencies.begin();
			if (!caches.empty()) {
				auto &list = cpu.caches.emplace();
				for (const auto &[level, kind, bytes, sharing] : caches)
					list.push_back({level, kind.empty() ? std::nullopt : std::optional(kind), bytes, sharing});
			}
		}

		std::optional<unsigned> affinity() {
			for (int count = CPU_SETSIZE; count <= 1024 * 1024; count *= 2) {
				const auto size = CPU_ALLOC_SIZE(count);
				auto *set = CPU_ALLOC(count);
				if (!set)
					return {};
				CPU_ZERO_S(size, set);
				const int status = sched_getaffinity(0, size, set);
				const int failure = errno;
				const auto cores = CPU_COUNT_S(size, set);
				CPU_FREE(set);
				if (status == 0)
					return static_cast<unsigned>(cores);
				if (failure != EINVAL)
					break;
			}
			return {};
		}

		std::string unescape_mount(std::string_view value) {
			std::string result;
			for (std::size_t i = 0; i < value.size(); ++i) {
				if (value[i] == '\\' && i + 3 < value.size()) {
					const auto escaped = number(value.substr(i + 1, 3), 8);
					if (escaped && *escaped <= 255) {
						result += static_cast<char>(*escaped);
						i += 3;
						continue;
					}
				}
				result += value[i];
			}
			return result;
		}

		template <typename T>
		void reduce_limit(std::optional<T> &limit, T bound) {
			limit = limit ? std::min(*limit, bound) : bound;
		}

		void read_cgroup(const fs::path &path, bool unified, bool cpu, bool memory, bool tasks,
						 ResourceLimitInfo &limits) {
			if (cpu) {
				std::string quota, period;
				if (unified) {
					std::istringstream input(line(path / "cpu.max"));
					input >> quota >> period;
				} else {
					quota = line(path / "cpu.cfs_quota_us");
					period = line(path / "cpu.cfs_period_us");
				}
				const auto allowance = number(quota);
				const auto interval = number(period);
				if (allowance && interval && *interval)
					reduce_limit(limits.cpu_quota_cores, static_cast<double>(*allowance) / *interval);
			}
			if (tasks) {
				if (const auto max = number(line(path / "pids.max")))
					reduce_limit(limits.container_tasks, *max);
			}
			if (memory) {
				const auto cap = number(line(path / (unified ? "memory.max" : "memory.limit_in_bytes")));
				// v1 reports a page-aligned LONG_MAX sentinel for an unlimited controller.
				const auto page_size = sysconf(_SC_PAGESIZE);
				const auto unlimited_v1 = page_size > 0
					? static_cast<Bytes>(LONG_MAX) / page_size * page_size
					: static_cast<Bytes>(LONG_MAX);
				if (cap && (unified || *cap < unlimited_v1)) {
					reduce_limit(limits.container_memory_bytes, *cap);
					const auto usage = number(line(path / (unified ? "memory.current" : "memory.usage_in_bytes")));
					if (usage)
						reduce_limit(limits.container_memory_headroom_bytes, *usage >= *cap ? 0 : *cap - *usage);
				}
			}
		}

		bool has_controller(const std::string &controllers, const char *name) {
			return ("," + controllers + ",").find(std::string(",") + name + ",") != std::string::npos;
		}

		void cgroups(ResourceLimitInfo &limits) {
			std::map<std::string, fs::path> memberships;
			std::ifstream groups("/proc/self/cgroup");
			std::string entry;
			while (std::getline(groups, entry)) {
				const auto first = entry.find(':');
				const auto second = first == std::string::npos ? first : entry.find(':', first + 1);
				if (second == std::string::npos)
					continue;
				const auto controllers = entry.substr(first + 1, second - first - 1);
				const auto path = fs::path(entry.substr(second + 1));
				// A namespace can expose a path above its root. It cannot be resolved here.
				if (!path.is_absolute() || std::find(path.begin(), path.end(), "..") != path.end())
					continue;
				if (controllers.empty())
					memberships["cgroup2"] = path;
				if (has_controller(controllers, "cpu"))
					memberships["cpu"] = path;
				if (has_controller(controllers, "memory"))
					memberships["memory"] = path;
				if (has_controller(controllers, "pids"))
					memberships["pids"] = path;
			}

			std::ifstream mounts("/proc/self/mountinfo");
			while (std::getline(mounts, entry)) {
				const auto separator = entry.find(" - ");
				if (separator == std::string::npos)
					continue;
				std::istringstream fields(entry.substr(0, separator)), tail(entry.substr(separator + 3));
				std::string ignored, root, mount, type, controllers;
				fields >> ignored >> ignored >> ignored >> root >> mount;
				tail >> type >> ignored >> controllers;
				const auto mount_path = fs::path(unescape_mount(mount));
				const auto root_path = fs::path(unescape_mount(root));
				for (const auto &[controller, membership] : memberships) {
					const bool unified = type == "cgroup2" && controller == "cgroup2";
					if (!unified && (type != "cgroup" || !has_controller(controllers, controller.c_str())))
						continue;
					const auto relative = membership.lexically_relative(root_path);
					if (relative.empty() || *relative.begin() == "..")
						continue;
					const auto leaf = relative == "." ? mount_path : mount_path / relative;
					auto path = leaf;
					while (true) {
						const bool memory = unified || (controller == "memory" &&
							(path == leaf || line(path / "memory.use_hierarchy") == "1"));
						read_cgroup(path, unified, unified || controller == "cpu",
									memory, unified || controller == "pids", limits);
						if (path == mount_path)
							break;
						path = path.parent_path();
					}
				}
			}
		}

		void memory_info(MemoryHardwareInfo &memory, bool installed) {
			std::ifstream file("/proc/meminfo");
			std::string entry;
			while (std::getline(file, entry)) {
				std::istringstream fields(entry);
				std::string key, unit;
				Bytes kilobytes{};
				if (!(fields >> key >> kilobytes >> unit) || unit != "kB" || kilobytes > UINT64_MAX / 1024)
					continue;
				if (installed && key == "MemTotal:") {
					memory.total_bytes = kilobytes * 1024;
					break;
				}
				if (!installed && key == "MemAvailable:") {
					memory.available_bytes = kilobytes * 1024;
					break;
				}
			}
		}

		void gpu_inventory(GpuHardwareInfo &gpu) {
			std::error_code error;
			std::vector<GpuAdapterInfo> adapters;
			for (fs::directory_iterator it("/sys/class/drm", error), end; !error && it != end; it.increment(error)) {
				const auto name = it->path().filename().string();
				if (name.rfind("card", 0) != 0 || !number(std::string_view(name).substr(4)))
					continue;
				const auto device = it->path() / "device";
				const auto vendor = number(line(device / "vendor"), 16);
				GpuAdapterInfo adapter;
				if (vendor && *vendor <= 0xffff)
					adapter.vendor_id = static_cast<unsigned>(*vendor);
				// This driver pool may be carved out of system RAM on an APU.
				adapter.device_local_bytes = number(line(device / "mem_info_vram_total"));
				adapters.push_back(std::move(adapter));
			}
			if (!error)
				gpu.adapters = std::move(adapters);
		}
	}

	void detect_static(HardwareSnapshot &snapshot) {
		utsname os{};
		if (uname(&os) == 0) {
			snapshot.system.os_name = os.sysname;
			snapshot.system.os_version = os.release;
			snapshot.system.architecture = os.machine;
		}
		cpu_identity(snapshot.cpu);
		topology(snapshot.cpu);
		gpu_inventory(snapshot.gpu);
		memory_info(snapshot.memory, true);
		if (const auto size = sysconf(_SC_PAGESIZE); size > 0)
			snapshot.memory.page_size_bytes = size;
	}

	void detect_dynamic(HardwareSnapshot &snapshot, std::optional<std::uint64_t>) {
		auto &limits = snapshot.limits;
		limits.affinity_logical_cores = affinity();
		detect_posix_limits(limits);
		cgroups(limits);
		memory_info(snapshot.memory, false);
		const auto profile = line("/sys/firmware/acpi/platform_profile");
		if (profile == "low-power")
			snapshot.power.power_saving = true;
		else if (profile == "balanced" || profile == "performance")
			snapshot.power.power_saving = false;
	}
}
