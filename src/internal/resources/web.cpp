#include "../blah_resource_platform.h"
#include <emscripten/heap.h>

namespace Blah::ResourcePlatform {
	void sample(const Due &flags, Raw &raw) {
		if (due(flags, ResourceCategory::Memory))
			raw.set(ResourceMetric::Virtual, emscripten_get_heap_size());
	}
} // namespace Blah::ResourcePlatform
