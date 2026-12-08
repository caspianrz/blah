#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace Noon {
	struct CpuCacheInfo {
		std::optional<unsigned> level;
		std::optional<std::string> kind;
		std::uint64_t bytes = 0;
		std::optional<unsigned> shared_logical_cores;
	};

	struct CpuHardwareInfo {
		std::optional<std::string> vendor, model, architecture;
		std::optional<unsigned> physical_cores, logical_cores;
		std::optional<unsigned> performance_cores, efficiency_cores;
		std::optional<std::uint64_t> nominal_frequency_hz;
		// Cache descriptors may differ across core types.
		std::optional<std::vector<CpuCacheInfo>> caches;
		// Instruction sets reported usable by the process. This list is not exhaustive.
		std::optional<std::vector<std::string>> instruction_sets;
	};

	struct MemoryHardwareInfo {
		std::optional<std::uint64_t> total_bytes, available_bytes;
		// Web builds report the linear memory page size.
		std::optional<std::uint64_t> page_size_bytes;
		// Physical availability constrained by any observable container headroom.
		std::optional<std::uint64_t> effective_available_bytes;
	};

	struct GpuAdapterInfo {
		std::optional<std::string> name, vendor;
		std::optional<unsigned> vendor_id;
		std::optional<bool> unified_memory;
		std::optional<std::uint64_t> dedicated_bytes, shared_bytes;
		std::optional<std::uint64_t> device_local_bytes;
		// Process headroom under the graphics driver's current budget.
		std::optional<std::uint64_t> available_local_budget_bytes, available_nonlocal_budget_bytes;
		// Native process usage and budget for the active adapter's memory segments.
		std::optional<std::uint64_t> local_usage_bytes, nonlocal_usage_bytes, local_budget_bytes;
		std::optional<std::uint64_t> recommended_working_set_bytes;
	};

	struct GpuHardwareInfo {
		// Native inventory and the renderer's selected adapter are reported independently.
		std::optional<std::vector<GpuAdapterInfo>> adapters;
		std::optional<GpuAdapterInfo> active_adapter;
		std::optional<std::string> graphics_api, api_version, driver_version;
		// Renderer limit. Some backends expose a guaranteed minimum instead of a device maximum.
		std::optional<unsigned> max_texture_size, max_color_attachments, max_samples;
		std::optional<bool> instancing;
	};

	struct StorageHardwareInfo {
		std::optional<std::uint64_t> total_bytes, used_bytes, available_bytes;
	};

	struct SystemHardwareInfo {
		std::optional<std::string> os_name, os_version, architecture, process_architecture;
		std::optional<bool> native_threads, shared_memory_threads;
		// May be reduced by the browser for privacy.
		std::optional<unsigned> browser_concurrency_hint;
	};

	struct ResourceLimitInfo {
		// Empty means no finite limit was reported. Affinity is sampled on the calling thread.
		std::optional<unsigned> affinity_logical_cores, available_cores;
		// CPU-time allowance measured in logical cores, including fractional quotas.
		std::optional<double> cpu_quota_cores;
		// Windows job cap as a percentage of the parent job's CPU allocation.
		std::optional<double> job_cpu_rate_percent;
		std::optional<std::uint64_t> container_memory_bytes, container_memory_headroom_bytes;
		std::optional<std::uint64_t> process_address_space_bytes, process_data_bytes;
		std::optional<std::uint64_t> process_resident_bytes, process_memory_bytes;
		std::optional<std::uint64_t> open_files, user_processes, cpu_time_seconds;
		std::optional<std::uint64_t> job_active_processes, container_tasks;
		std::optional<std::uint64_t> wasm_linear_memory_max_bytes;
	};

	enum class BatteryStatus { NoBattery, OnBattery, Charging, Charged };
	enum class ThermalState { Nominal, Fair, Serious, Critical };

	struct PowerHardwareInfo {
		std::optional<BatteryStatus> battery;
		std::optional<unsigned> battery_percent;
		std::optional<bool> power_saving;
		std::optional<ThermalState> thermal;
	};

	struct HardwareSnapshot {
		CpuHardwareInfo cpu;
		MemoryHardwareInfo memory;
		GpuHardwareInfo gpu;
		SystemHardwareInfo system;
		ResourceLimitInfo limits;
		PowerHardwareInfo power;
		StorageHardwareInfo game_storage, save_storage;
	};

	class HardwareInfo {
	  public:
		// Cached reads are safe on any thread. Host fields are empty until the first refresh.
		static HardwareSnapshot query();
		static CpuHardwareInfo cpu();
		static MemoryHardwareInfo memory();
		static GpuHardwareInfo gpu();
		static SystemHardwareInfo system();
		static ResourceLimitInfo limits();
		static PowerHardwareInfo power();

		// Performs filesystem I/O. Pass an existing path, or its parent if it does not exist.
		static StorageHardwareInfo storage(const std::filesystem::path &path);

		// Run at startup or on a worker. A call returns immediately if a refresh is already running.
		// Pass App::path() and App::user_path() for game and save volume snapshots.
		// Supplied paths are reused by later refreshes. Use absolute UTF-8 paths via u8path().
		static void refresh(const std::filesystem::path &game_path = {},
							const std::filesystem::path &save_path = {});

		// Emits key=value diagnostics through the application's log hook. Call on the app thread.
		static void log_diagnostics();
	};
}
