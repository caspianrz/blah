#pragma once
#include "hardware_platform.h"
#include <dxgi1_4.h>

namespace Noon::HardwarePlatform {
	std::uint64_t adapter_key(LUID luid);
	GpuAdapterInfo describe_adapter(const DXGI_ADAPTER_DESC &description);
}
