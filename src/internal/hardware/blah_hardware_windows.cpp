#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "blah_hardware_windows.h"

#include <algorithm>
#include <map>
#include <set>
#include <windows.h>
#include <winternl.h>

namespace Blah::HardwarePlatform {
	namespace {
		std::string utf8(const wchar_t *value) {
			const auto length = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
			if (length <= 1)
				return {};
			std::string result(length, '\0');
			WideCharToMultiByte(CP_UTF8, 0, value, -1, result.data(), length, nullptr, nullptr);
			result.pop_back();
			return result;
		}

		std::optional<std::string> architecture(WORD value) {
			switch (value) {
				case PROCESSOR_ARCHITECTURE_AMD64: return "x86_64";
				case PROCESSOR_ARCHITECTURE_INTEL: return "x86";
				case PROCESSOR_ARCHITECTURE_ARM64: return "arm64";
				case PROCESSOR_ARCHITECTURE_ARM: return "arm";
				default: return {};
			}
		}

		void cpu_registry(CpuHardwareInfo &cpu) {
			const auto root = L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor";
			HKEY key{};
			if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, root, 0, KEY_READ, &key) != ERROR_SUCCESS)
				return;

			std::set<std::string> vendors, models;
			std::set<DWORD> frequencies;
			bool complete_frequency = true;
			for (DWORD index = 0;; ++index) {
				wchar_t subkey[64]{};
				DWORD length = 64;
				const auto result = RegEnumKeyExW(key, index, subkey, &length, nullptr, nullptr, nullptr, nullptr);
				if (result != ERROR_SUCCESS)
					break;
				const auto read_string = [&](const wchar_t *name, std::set<std::string> &values) {
					wchar_t value[256]{};
					DWORD bytes = sizeof(value);
					if (RegGetValueW(key, subkey, name, RRF_RT_REG_SZ, nullptr, value, &bytes) == ERROR_SUCCESS) {
						auto converted = utf8(value);
						if (!converted.empty())
							values.insert(std::move(converted));
					}
				};
				read_string(L"VendorIdentifier", vendors);
				read_string(L"ProcessorNameString", models);
				DWORD mhz{}, bytes = sizeof(mhz);
				if (RegGetValueW(key, subkey, L"~MHz", RRF_RT_REG_DWORD, nullptr, &mhz, &bytes) == ERROR_SUCCESS && mhz)
					frequencies.insert(mhz);
				else
					complete_frequency = false;
			}
			RegCloseKey(key);
			if (vendors.size() == 1)
				cpu.vendor = *vendors.begin();
			if (models.size() == 1)
				cpu.model = *models.begin();
			if (complete_frequency && frequencies.size() == 1)
				cpu.nominal_frequency_hz = static_cast<std::uint64_t>(*frequencies.begin()) * 1000000;
		}

		unsigned bit_count(ULONG_PTR mask) {
			unsigned count = 0;
			while (mask) {
				mask &= mask - 1;
				++count;
			}
			return count;
		}

		void topology(CpuHardwareInfo &cpu) {
			DWORD bytes = 0;
			GetLogicalProcessorInformationEx(RelationAll, nullptr, &bytes);
			if (!bytes)
				return;
			// Aligned backing storage for the variable-size native records.
			std::vector<ULONG_PTR> buffer((bytes + sizeof(ULONG_PTR) - 1) / sizeof(ULONG_PTR));
			if (!GetLogicalProcessorInformationEx(RelationAll,
				reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data()), &bytes))
				return;
			std::map<BYTE, unsigned> classes;
			unsigned physical = 0;
			std::vector<CpuCacheInfo> caches;
			const auto *raw = reinterpret_cast<const unsigned char *>(buffer.data());
			for (DWORD offset = 0; offset < bytes;) {
				const auto &entry = *reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *>(raw + offset);
				if (!entry.Size || entry.Size > bytes - offset)
					return;
				if (entry.Relationship == RelationProcessorCore) {
					++physical;
					++classes[entry.Processor.EfficiencyClass];
				} else if (entry.Relationship == RelationCache && entry.Cache.CacheSize) {
					const auto &cache = entry.Cache;
					std::optional<std::string> kind;
					switch (cache.Type) {
						case CacheUnified: kind = "Unified"; break;
						case CacheInstruction: kind = "Instruction"; break;
						case CacheData: kind = "Data"; break;
						case CacheTrace: kind = "Trace"; break;
						default: break;
					}
					const auto duplicate = std::find_if(caches.begin(), caches.end(), [&](const auto &other) {
						return other.level == cache.Level && other.kind == kind && other.bytes == cache.CacheSize;
					});
					if (duplicate == caches.end())
						caches.push_back({cache.Level, kind, cache.CacheSize, {}});
				}
				offset += entry.Size;
			}
			if (physical)
				cpu.physical_cores = physical;
			if (classes.size() == 2) {
				cpu.efficiency_cores = classes.begin()->second;
				cpu.performance_cores = classes.rbegin()->second;
			}
			if (!caches.empty())
				cpu.caches = std::move(caches);
		}

		std::optional<DXGI_QUERY_VIDEO_MEMORY_INFO> memory_segment(IDXGIAdapter3 &adapter, DXGI_MEMORY_SEGMENT_GROUP segment) {
			DXGI_QUERY_VIDEO_MEMORY_INFO info{};
			// Node zero is the adapter's primary node. Linked adapters can expose other nodes.
			if (FAILED(adapter.QueryVideoMemoryInfo(0, segment, &info)))
				return {};
			return info;
		}

		std::uint64_t headroom(const DXGI_QUERY_VIDEO_MEMORY_INFO &info) {
			return info.CurrentUsage >= info.Budget ? 0 : info.Budget - info.CurrentUsage;
		}

		void graphics(GpuHardwareInfo &gpu, std::optional<std::uint64_t> active_key) {
			IDXGIFactory1 *factory = nullptr;
			if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))
				return;
			std::vector<GpuAdapterInfo> adapters;
			for (UINT index = 0;; ++index) {
				IDXGIAdapter1 *adapter = nullptr;
				const auto result = factory->EnumAdapters1(index, &adapter);
				if (result == DXGI_ERROR_NOT_FOUND) {
					gpu.adapters = std::move(adapters);
					break;
				}
				if (FAILED(result))
					break;
				DXGI_ADAPTER_DESC description{};
				if (SUCCEEDED(adapter->GetDesc(&description))) {
					auto info = describe_adapter(description);
					IDXGIAdapter3 *adapter3 = nullptr;
					if (SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(&adapter3)))) {
						if (const auto local = memory_segment(*adapter3, DXGI_MEMORY_SEGMENT_GROUP_LOCAL)) {
							info.available_local_budget_bytes = headroom(*local);
							info.local_usage_bytes = local->CurrentUsage;
							info.local_budget_bytes = local->Budget;
						}
						if (const auto nonlocal = memory_segment(*adapter3, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL)) {
							info.available_nonlocal_budget_bytes = headroom(*nonlocal);
							info.nonlocal_usage_bytes = nonlocal->CurrentUsage;
						}
						adapter3->Release();
					}
					if (active_key == adapter_key(description.AdapterLuid))
						gpu.active_adapter = info;
					adapters.push_back(std::move(info));
				}
				adapter->Release();
			}
			factory->Release();
		}

		void job_limits(ResourceLimitInfo &limits) {
			JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
			if (QueryInformationJobObject(nullptr, JobObjectCpuRateControlInformation, &rate, sizeof(rate), nullptr) &&
				(rate.ControlFlags & JOB_OBJECT_CPU_RATE_CONTROL_ENABLE)) {
				if (rate.ControlFlags & JOB_OBJECT_CPU_RATE_CONTROL_HARD_CAP)
					limits.job_cpu_rate_percent = rate.CpuRate / 100.0;
				else if (rate.ControlFlags & JOB_OBJECT_CPU_RATE_CONTROL_MIN_MAX_RATE)
					limits.job_cpu_rate_percent = rate.MaxRate / 100.0;
			}
			JOBOBJECT_EXTENDED_LIMIT_INFORMATION memory{};
			if (QueryInformationJobObject(nullptr, JobObjectExtendedLimitInformation, &memory, sizeof(memory), nullptr)) {
				const auto flags = memory.BasicLimitInformation.LimitFlags;
				if (flags & JOB_OBJECT_LIMIT_PROCESS_MEMORY)
					limits.process_memory_bytes = memory.ProcessMemoryLimit;
				if (flags & JOB_OBJECT_LIMIT_JOB_MEMORY)
					limits.container_memory_bytes = memory.JobMemoryLimit;
				if (flags & JOB_OBJECT_LIMIT_ACTIVE_PROCESS)
					limits.job_active_processes = memory.BasicLimitInformation.ActiveProcessLimit;
				if (flags & JOB_OBJECT_LIMIT_PROCESS_TIME)
					limits.cpu_time_seconds = memory.BasicLimitInformation.PerProcessUserTimeLimit.QuadPart / 10000000;
			}
		}
	}

	std::uint64_t adapter_key(LUID luid) {
		return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(luid.HighPart)) << 32) | luid.LowPart;
	}

	GpuAdapterInfo describe_adapter(const DXGI_ADAPTER_DESC &description) {
		GpuAdapterInfo info;
		auto name = utf8(description.Description);
		if (!name.empty())
			info.name = std::move(name);
		if (description.VendorId)
			info.vendor_id = description.VendorId;
		info.dedicated_bytes = description.DedicatedVideoMemory;
		info.shared_bytes = static_cast<std::uint64_t>(description.SharedSystemMemory);
		return info;
	}

	void detect_static(HardwareSnapshot &snapshot) {
		snapshot.system.os_name = "Windows";
		using VersionFunction = LONG (WINAPI *)(PRTL_OSVERSIONINFOW);
		const auto ntdll = GetModuleHandleW(L"ntdll.dll");
		const auto version = ntdll ? reinterpret_cast<VersionFunction>(GetProcAddress(ntdll, "RtlGetVersion")) : nullptr;
		RTL_OSVERSIONINFOW os{};
		os.dwOSVersionInfoSize = sizeof(os);
		if (version && version(&os) == 0)
			snapshot.system.os_version = std::to_string(os.dwMajorVersion) + "." +
				std::to_string(os.dwMinorVersion) + "." + std::to_string(os.dwBuildNumber);
		SYSTEM_INFO system{};
		GetNativeSystemInfo(&system);
		snapshot.system.architecture = architecture(system.wProcessorArchitecture);
		using MachineFunction = BOOL (WINAPI *)(HANDLE, USHORT *, USHORT *);
		const auto machine = reinterpret_cast<MachineFunction>(
			GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2"));
		USHORT process_machine{}, native_machine{};
		if (machine && machine(GetCurrentProcess(), &process_machine, &native_machine)) {
			switch (native_machine) {
				case IMAGE_FILE_MACHINE_AMD64: snapshot.system.architecture = "x86_64"; break;
				case IMAGE_FILE_MACHINE_I386: snapshot.system.architecture = "x86"; break;
				case IMAGE_FILE_MACHINE_ARM64: snapshot.system.architecture = "arm64"; break;
				case IMAGE_FILE_MACHINE_ARMNT: snapshot.system.architecture = "arm"; break;
				default: break;
			}
		}
		if (system.dwPageSize)
			snapshot.memory.page_size_bytes = system.dwPageSize;
		const auto logical = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
		if (logical)
			snapshot.cpu.logical_cores = logical;
		ULONGLONG installed{};
		if (GetPhysicallyInstalledSystemMemory(&installed))
			snapshot.memory.total_bytes = installed * 1024;
		cpu_registry(snapshot.cpu);
		topology(snapshot.cpu);
	}

	void detect_dynamic(HardwareSnapshot &snapshot, std::optional<std::uint64_t> active_key) {
		MEMORYSTATUSEX memory{};
		memory.dwLength = sizeof(memory);
		if (GlobalMemoryStatusEx(&memory))
			snapshot.memory.available_bytes = memory.ullAvailPhys;
		if (GetActiveProcessorGroupCount() == 1) {
			DWORD_PTR process{}, system{};
			if (GetProcessAffinityMask(GetCurrentProcess(), &process, &system) && process) {
				GROUP_AFFINITY thread{};
				if (GetThreadGroupAffinity(GetCurrentThread(), &thread))
					snapshot.limits.affinity_logical_cores = bit_count(process & thread.Mask);
			}
		}
		job_limits(snapshot.limits);
		graphics(snapshot.gpu, active_key);
		SYSTEM_POWER_STATUS power{};
		if (GetSystemPowerStatus(&power) && power.SystemStatusFlag <= 1)
			snapshot.power.power_saving = power.SystemStatusFlag != 0;
	}
}
