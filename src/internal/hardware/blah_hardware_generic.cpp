#include "blah_hardware_platform.h"

namespace Blah::HardwarePlatform {
	void detect_static(HardwareSnapshot &) {}
	void detect_dynamic(HardwareSnapshot &, std::optional<std::uint64_t>) {}
}
