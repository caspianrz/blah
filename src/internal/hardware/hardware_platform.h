#pragma once

#include <noon/hardware.h>

namespace Noon::HardwarePlatform {
	void detect_static(HardwareSnapshot &snapshot);
	void detect_dynamic(HardwareSnapshot &snapshot, std::optional<std::uint64_t> adapter_key);
	std::string process_architecture();
	void detect_posix_limits(ResourceLimitInfo &limits);
	void publish_renderer(GpuHardwareInfo info, std::optional<std::uint64_t> adapter_key = {});
}
