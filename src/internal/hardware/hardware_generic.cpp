#include "hardware_platform.h"

namespace Noon::HardwarePlatform {
	void detect_static(HardwareSnapshot &) {}
	void detect_dynamic(HardwareSnapshot &, std::optional<std::uint64_t>) {}
}
