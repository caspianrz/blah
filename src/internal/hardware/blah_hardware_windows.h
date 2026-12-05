#pragma once
#include "blah_hardware_platform.h"
#include <dxgi1_4.h>

namespace Blah::HardwarePlatform {
	std::uint64_t adapter_key(LUID luid);
	GpuAdapterInfo describe_adapter(const DXGI_ADAPTER_DESC &description);
}
