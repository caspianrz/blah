#include <blah_hardware.h>
#include <blah_common.h>
#include "internal/hardware/blah_hardware_platform.h"

#include <SDL3/SDL_cpuinfo.h>
#include <SDL3/SDL_power.h>
#include <algorithm>
#include <cmath>
#include <mutex>

namespace Blah {
	namespace {
		std::mutex snapshot_mutex, refresh_mutex;
		HardwareSnapshot current;
		GpuHardwareInfo renderer;
		std::optional<std::uint64_t> renderer_adapter_key;
		HardwareSnapshot static_snapshot;
		bool initialized = false;
		std::filesystem::path game_volume_path, save_volume_path;

		GpuHardwareInfo combined_gpu() {
			auto result = renderer;
			result.adapters = current.gpu.adapters;
			if (result.active_adapter && current.gpu.active_adapter) {
				result.active_adapter->available_local_budget_bytes = current.gpu.active_adapter->available_local_budget_bytes;
				result.active_adapter->available_nonlocal_budget_bytes = current.gpu.active_adapter->available_nonlocal_budget_bytes;
				result.active_adapter->local_usage_bytes = current.gpu.active_adapter->local_usage_bytes;
				result.active_adapter->nonlocal_usage_bytes = current.gpu.active_adapter->nonlocal_usage_bytes;
				result.active_adapter->local_budget_bytes = current.gpu.active_adapter->local_budget_bytes;
			}
#ifdef __APPLE__
			if (result.active_adapter && result.active_adapter->name && result.adapters) {
				const GpuAdapterInfo *matching = nullptr;
				for (const auto &adapter : *result.adapters) {
					if (adapter.name != result.active_adapter->name)
						continue;
					if (matching) {
						matching = nullptr;
						break;
					}
					matching = &adapter;
				}
				if (matching) {
					result.active_adapter->unified_memory = matching->unified_memory;
					result.active_adapter->recommended_working_set_bytes = matching->recommended_working_set_bytes;
				}
			}
#endif
			return result;
		}

		void detect_static(HardwareSnapshot &snapshot) {
			auto &system = snapshot.system;
			system.process_architecture = HardwarePlatform::process_architecture();
			if (system.process_architecture->empty())
				system.process_architecture.reset();
#ifndef BLAH_NO_THREADING
			system.native_threads = true;
			system.shared_memory_threads = true;
#else
			system.native_threads = false;
			system.shared_memory_threads = false;
#endif
#ifndef __EMSCRIPTEN__
			const struct {
				const char *name;
				bool (*supported)();
			} features[] = {
				{"MMX", SDL_HasMMX}, {"SSE", SDL_HasSSE}, {"SSE2", SDL_HasSSE2},
				{"SSE3", SDL_HasSSE3}, {"SSE4.1", SDL_HasSSE41}, {"SSE4.2", SDL_HasSSE42},
				{"AVX", SDL_HasAVX}, {"AVX2", SDL_HasAVX2}, {"AVX512F", SDL_HasAVX512F},
				{"ARM SIMD", SDL_HasARMSIMD}, {"NEON", SDL_HasNEON}, {"AltiVec", SDL_HasAltiVec},
				{"LSX", SDL_HasLSX}, {"LASX", SDL_HasLASX},
			};
			auto &sets = snapshot.cpu.instruction_sets.emplace();
			for (const auto &feature : features)
				if (feature.supported())
					sets.emplace_back(feature.name);
#endif
			HardwarePlatform::detect_static(snapshot);
			snapshot.cpu.architecture = system.architecture;
		}

#ifndef __EMSCRIPTEN__
		void detect_power(PowerHardwareInfo &power) {
			int percentage = -1;
			switch (SDL_GetPowerInfo(nullptr, &percentage)) {
				case SDL_POWERSTATE_NO_BATTERY: power.battery = BatteryStatus::NoBattery; break;
				case SDL_POWERSTATE_ON_BATTERY: power.battery = BatteryStatus::OnBattery; break;
				case SDL_POWERSTATE_CHARGING: power.battery = BatteryStatus::Charging; break;
				case SDL_POWERSTATE_CHARGED: power.battery = BatteryStatus::Charged; break;
				default: break;
			}
			if (percentage >= 0 && percentage <= 100)
				power.battery_percent = static_cast<unsigned>(percentage);
		}
#endif
	}

	std::string HardwarePlatform::process_architecture() {
#if defined(__wasm64__)
		return "wasm64";
#elif defined(__wasm32__)
		return "wasm32";
#elif defined(__aarch64__) || defined(_M_ARM64)
		return "arm64";
#elif defined(__arm__) || defined(_M_ARM)
		return "arm";
#elif defined(__x86_64__) || defined(_M_X64)
		return "x86_64";
#elif defined(__i386__) || defined(_M_IX86)
		return "x86";
#elif defined(__riscv)
		return __riscv_xlen == 64 ? "riscv64" : "riscv32";
#elif defined(__loongarch64)
		return "loongarch64";
#elif defined(__powerpc64__)
		return "ppc64";
#else
		return {};
#endif
	}

	void HardwarePlatform::publish_renderer(GpuHardwareInfo info, std::optional<std::uint64_t> adapter_key) {
		std::lock_guard lock(snapshot_mutex);
		renderer = std::move(info);
		renderer_adapter_key = adapter_key;
		current.gpu.active_adapter.reset();
	}

	HardwareSnapshot HardwareInfo::query() {
		std::lock_guard lock(snapshot_mutex);
		auto result = current;
		result.gpu = combined_gpu();
		return result;
	}

	GpuHardwareInfo HardwareInfo::gpu() {
		std::lock_guard lock(snapshot_mutex);
		return combined_gpu();
	}

#define BLAH_HARDWARE_ACCESSOR(type, field) \
	type HardwareInfo::field() { \
		std::lock_guard lock(snapshot_mutex); \
		return current.field; \
	}
	BLAH_HARDWARE_ACCESSOR(CpuHardwareInfo, cpu)
	BLAH_HARDWARE_ACCESSOR(MemoryHardwareInfo, memory)
	BLAH_HARDWARE_ACCESSOR(SystemHardwareInfo, system)
	BLAH_HARDWARE_ACCESSOR(ResourceLimitInfo, limits)
	BLAH_HARDWARE_ACCESSOR(PowerHardwareInfo, power)
#undef BLAH_HARDWARE_ACCESSOR

	StorageHardwareInfo HardwareInfo::storage(const std::filesystem::path &path) {
		if (path.empty())
			return {};
#ifdef __EMSCRIPTEN__
		// Emscripten's virtual statvfs supplies placeholder capacities.
		return {};
#else
		std::error_code error;
		const auto space = std::filesystem::space(path, error);
		if (error)
			return {};
		StorageHardwareInfo result;
		constexpr auto unknown = static_cast<std::uintmax_t>(-1);
		if (space.capacity != unknown)
			result.total_bytes = space.capacity;
		if (space.available != unknown)
			result.available_bytes = space.available;
		if (result.total_bytes && space.free != unknown && space.free <= *result.total_bytes)
			result.used_bytes = *result.total_bytes - space.free;
		return result;
#endif
	}

	void HardwareInfo::refresh(const std::filesystem::path &game_path,
							   const std::filesystem::path &save_path) {
		std::unique_lock refresh_lock(refresh_mutex, std::try_to_lock);
		if (!refresh_lock)
			return;
		if (!initialized) {
			HardwareSnapshot snapshot;
			detect_static(snapshot);
			static_snapshot = std::move(snapshot);
			initialized = true;
		}
		auto next = static_snapshot;
#ifndef __EMSCRIPTEN__
		detect_power(next.power);
#endif
		std::optional<std::uint64_t> active_key;
		{
			std::lock_guard lock(snapshot_mutex);
			active_key = renderer_adapter_key;
		}
		HardwarePlatform::detect_dynamic(next, active_key);
		auto &limits = next.limits;
		if (!limits.available_cores)
			limits.available_cores = limits.affinity_logical_cores;
		if (limits.cpu_quota_cores && limits.available_cores)
			limits.available_cores = static_cast<unsigned>(std::min<double>(
				*limits.available_cores, std::ceil(*limits.cpu_quota_cores)));
		next.memory.effective_available_bytes = next.memory.available_bytes;
		if (next.memory.effective_available_bytes && limits.container_memory_headroom_bytes)
			next.memory.effective_available_bytes = std::min(*next.memory.effective_available_bytes,
														  *limits.container_memory_headroom_bytes);
		if (!game_path.empty())
			game_volume_path = game_path;
		if (!save_path.empty())
			save_volume_path = save_path;
		next.game_storage = storage(game_volume_path);
		next.save_storage = storage(save_volume_path);
		std::lock_guard lock(snapshot_mutex);
		if (active_key != renderer_adapter_key)
			next.gpu.active_adapter.reset();
		std::swap(current, next);
	}

	void HardwareInfo::log_diagnostics() {
		const auto value = query();
		const auto number = [](const auto &field) {
			return field ? std::to_string(*field) : std::string("unknown");
		};
		Log::info("hardware.system os=\"%s\" version=\"%s\" architecture=%s process=%s",
				  value.system.os_name.value_or("unknown").c_str(),
				  value.system.os_version.value_or("unknown").c_str(),
				  value.system.architecture.value_or("unknown").c_str(),
				  value.system.process_architecture.value_or("unknown").c_str());
		Log::info("hardware.cpu physical=%s logical=%s available=%s quota_cores=%s",
				  number(value.cpu.physical_cores).c_str(), number(value.cpu.logical_cores).c_str(),
				  number(value.limits.available_cores).c_str(), number(value.limits.cpu_quota_cores).c_str());
		Log::info("hardware.memory total_bytes=%s available_bytes=%s effective_bytes=%s container_limit_bytes=%s",
				  number(value.memory.total_bytes).c_str(), number(value.memory.available_bytes).c_str(),
				  number(value.memory.effective_available_bytes).c_str(),
				  number(value.limits.container_memory_bytes).c_str());
		Log::info("hardware.gpu api=%s adapters=%s max_texture_size=%s",
				  value.gpu.graphics_api.value_or("unknown").c_str(),
				  number(value.gpu.adapters ? std::optional(value.gpu.adapters->size()) : std::nullopt).c_str(),
				  number(value.gpu.max_texture_size).c_str());
		Log::info("hardware.storage game_available_bytes=%s save_available_bytes=%s",
				  number(value.game_storage.available_bytes).c_str(),
				  number(value.save_storage.available_bytes).c_str());
		Log::info("hardware.power battery_percent=%s power_saving=%s",
				  number(value.power.battery_percent).c_str(), number(value.power.power_saving).c_str());
	}
}
