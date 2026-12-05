#include "blah_hardware_platform.h"

#include <emscripten.h>
#include <emscripten/heap.h>
#include <emscripten/threading.h>

namespace Blah::HardwarePlatform {
	namespace {
		EM_JS(int, browser_concurrency, (), {
			const hint = typeof navigator === 'object' && navigator.hardwareConcurrency;
			return Number.isInteger(hint) && hint > 0 && hint <= 2147483647 ? hint : 0;
		});

		// Browser battery access is asynchronous. A later refresh can consume the result.
		EM_JS(int, browser_battery, (), {
			if (typeof navigator !== 'object' || typeof navigator.getBattery !== 'function')
				return -1;
			if (Module.blahBattery === undefined) {
				Module.blahBattery = null;
				Promise.resolve().then(() => navigator.getBattery())
				.then(battery => { Module.blahBattery = battery; }).catch(() => {});
			}
			const battery = Module.blahBattery;
			if (!battery || !Number.isFinite(battery.level) || battery.level < 0 || battery.level > 1)
				return -1;
			// A browser can return a full, charging battery as a privacy-preserving default.
			if (battery.charging && battery.level === 1 && battery.chargingTime === 0)
				return -1;
			return Math.round(battery.level * 100) + (battery.charging ? 1000 : 0);
		});
	}

	void detect_static(HardwareSnapshot &snapshot) {
		if (const int hint = browser_concurrency(); hint > 0)
			snapshot.system.browser_concurrency_hint = static_cast<unsigned>(hint);
		snapshot.system.native_threads = false;
#if defined(__EMSCRIPTEN_PTHREADS__) && !defined(BLAH_NO_THREADING)
		snapshot.system.shared_memory_threads = emscripten_has_threading_support();
#else
		snapshot.system.shared_memory_threads = false;
#endif
		snapshot.memory.page_size_bytes = WASM_PAGE_SIZE;
#ifdef __wasm_simd128__
		snapshot.cpu.instruction_sets = std::vector<std::string>{"WebAssembly SIMD128"};
#endif
	}

	void detect_dynamic(HardwareSnapshot &snapshot, std::optional<std::uint64_t>) {
		if (const auto maximum = emscripten_get_heap_max())
			snapshot.limits.wasm_linear_memory_max_bytes = maximum;
		const int status = browser_battery();
		if (status >= 0) {
			snapshot.power.battery_percent = static_cast<unsigned>(status % 1000);
			snapshot.power.battery = status < 1000 ? BatteryStatus::OnBattery : BatteryStatus::Charging;
		}
	}
}
