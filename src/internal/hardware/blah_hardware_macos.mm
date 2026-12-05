#include "blah_hardware_platform.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <unistd.h>

namespace Blah::HardwarePlatform {
	namespace {
		template <typename T>
		std::optional<T> sysctl_value(const char *name) {
			T value{};
			size_t size = sizeof(value);
			if (sysctlbyname(name, &value, &size, nullptr, 0) == 0 && size == sizeof(value))
				return value;
			return {};
		}

		std::optional<std::string> sysctl_string(const char *name) {
			size_t size = 0;
			if (sysctlbyname(name, nullptr, &size, nullptr, 0) || size <= 1)
				return {};
			std::string value(size, '\0');
			if (sysctlbyname(name, value.data(), &size, nullptr, 0))
				return {};
			value.resize(size - 1);
			return value;
		}

		void caches(CpuHardwareInfo &cpu, const std::string &prefix) {
			const struct {
				unsigned level;
				const char *kind, *key;
			} details[] = {
				{1, "Data", "l1dcachesize"}, {1, "Instruction", "l1icachesize"},
				{2, "Unified", "l2cachesize"}, {3, "Unified", "l3cachesize"},
			};
			for (const auto &detail : details) {
				const auto key = prefix + detail.key;
				const auto wide = sysctl_value<std::uint64_t>(key.c_str());
				const auto narrow = wide ? std::nullopt : sysctl_value<unsigned>(key.c_str());
				const auto bytes = wide.value_or(narrow.value_or(0));
				if (!bytes)
					continue;
				if (!cpu.caches)
					cpu.caches.emplace();
				cpu.caches->push_back({detail.level, detail.kind, bytes, {}});
			}
		}
	}

	void detect_static(HardwareSnapshot &snapshot) {
		@autoreleasepool {
			snapshot.system.os_name = "macOS";
			const auto version = NSProcessInfo.processInfo.operatingSystemVersion;
			snapshot.system.os_version = std::to_string(version.majorVersion) + "." +
				std::to_string(version.minorVersion) + "." + std::to_string(version.patchVersion);
			if (sysctl_value<int>("hw.optional.arm64") == 1)
				snapshot.system.architecture = "arm64";
			else
				snapshot.system.architecture = sysctl_string("hw.machine");

			auto &cpu = snapshot.cpu;
			cpu.vendor = sysctl_string("machdep.cpu.vendor");
			cpu.model = sysctl_string("machdep.cpu.brand_string");
			cpu.physical_cores = sysctl_value<unsigned>("hw.physicalcpu_max");
			cpu.logical_cores = sysctl_value<unsigned>("hw.logicalcpu_max");
			cpu.nominal_frequency_hz = sysctl_value<std::uint64_t>("hw.cpufrequency");
			const auto levels = sysctl_value<unsigned>("hw.nperflevels");
			if (levels == 2) {
				cpu.performance_cores = sysctl_value<unsigned>("hw.perflevel0.physicalcpu_max");
				cpu.efficiency_cores = sysctl_value<unsigned>("hw.perflevel1.physicalcpu_max");
				caches(cpu, "hw.perflevel0.");
				caches(cpu, "hw.perflevel1.");
			}
			if (!cpu.caches)
				caches(cpu, "hw.");
			snapshot.memory.total_bytes = sysctl_value<std::uint64_t>("hw.memsize");
			if (const auto size = sysconf(_SC_PAGESIZE); size > 0)
				snapshot.memory.page_size_bytes = size;

			if (@available(macOS 10.13, *)) {
				NSArray<id<MTLDevice>> *devices = MTLCopyAllDevices();
				if (devices) {
					auto &adapters = snapshot.gpu.adapters.emplace();
					for (id<MTLDevice> device in devices) {
						GpuAdapterInfo adapter;
						if (const char *name = device.name.UTF8String; name && *name)
							adapter.name = name;
						if (@available(macOS 10.15, *))
							adapter.unified_memory = static_cast<bool>(device.hasUnifiedMemory);
						if (const auto recommended = device.recommendedMaxWorkingSetSize)
							adapter.recommended_working_set_bytes = recommended;
						adapters.push_back(std::move(adapter));
					}
#if !__has_feature(objc_arc)
					[devices release];
#endif
				}
			}
		}
	}

	void detect_dynamic(HardwareSnapshot &snapshot, std::optional<std::uint64_t>) {
		detect_posix_limits(snapshot.limits);
		snapshot.limits.available_cores = sysctl_value<unsigned>("hw.logicalcpu");
		vm_statistics64_data_t stats{};
		mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
		const auto host = mach_host_self();
		vm_size_t host_page_bytes = 0;
		if (host_page_size(host, &host_page_bytes) == KERN_SUCCESS && host_page_bytes &&
			host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats), &count) == KERN_SUCCESS) {
			// Report free pages. Other page queues can be reclaimed under pressure.
			snapshot.memory.available_bytes = static_cast<std::uint64_t>(stats.free_count) * host_page_bytes;
		}
		mach_port_deallocate(mach_task_self(), host);

		@autoreleasepool {
			auto *process = NSProcessInfo.processInfo;
			if (@available(macOS 12.0, *))
				snapshot.power.power_saving = static_cast<bool>(process.lowPowerModeEnabled);
			if (@available(macOS 10.10.3, *)) {
				switch (process.thermalState) {
					case NSProcessInfoThermalStateNominal: snapshot.power.thermal = ThermalState::Nominal; break;
					case NSProcessInfoThermalStateFair: snapshot.power.thermal = ThermalState::Fair; break;
					case NSProcessInfoThermalStateSerious: snapshot.power.thermal = ThermalState::Serious; break;
					case NSProcessInfoThermalStateCritical: snapshot.power.thermal = ThermalState::Critical; break;
					default: break;
				}
			}
		}
	}
}
