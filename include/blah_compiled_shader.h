#pragma once

#include <blah_graphics.h>
#include <cstring>

namespace Blah::CompiledShaders {
	struct Stage {
		const char *source = nullptr;
		const unsigned char *binary = nullptr;
		std::size_t size = 0;
	};

	// Use Blah's batch vertex layout with the default or a custom fragment stage.
	ShaderData batch_shader_data(RendererType renderer, Stage fragment = {});

	inline ShaderData shader_data(RendererType renderer, Stage vertex, Stage fragment) {
		ShaderData data;
		switch (renderer) {
			case RendererType::OpenGL:
			case RendererType::Metal:
				data.vertex = vertex.source;
				data.fragment = fragment.source;
				break;
			case RendererType::Vulkan:
				std::memcpy(data.spirv_vertex.expand(vertex.size / sizeof(u32)), vertex.binary,
							vertex.size);
				std::memcpy(data.spirv_fragment.expand(fragment.size / sizeof(u32)), fragment.binary,
							fragment.size);
				break;
			case RendererType::D3D11:
			case RendererType::D3D12:
				std::memcpy(data.dxbc_vertex.expand(vertex.size), vertex.binary, vertex.size);
				std::memcpy(data.dxbc_fragment.expand(fragment.size), fragment.binary, fragment.size);
				break;
			default:
				break;
		}
		return data;
	}
}
