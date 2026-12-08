#include <batch_vertex.hpp>
#include <batch_fragment.hpp>

namespace Noon::CompiledShaders {
	ShaderData batch_shader_data(RendererType renderer, Stage fragment) {
		if (!fragment.source && !fragment.binary)
			fragment = batch_fragment(renderer);

		auto data = shader_data(renderer, batch_vertex(renderer), fragment);
		if (renderer == RendererType::D3D11 || renderer == RendererType::D3D12)
			data.hlsl_attributes = {{"TEXCOORD", 0}, {"TEXCOORD", 1}, {"TEXCOORD", 2}, {"TEXCOORD", 3}};
		if (renderer == RendererType::Metal) {
			data.metal_vertex.entrypoint = "vs_main";
			data.metal_vertex.uniform_buffers.expand()->push_back({"u_matrix", UniformType::Mat4x4});
			data.metal_fragment.entrypoint = "ps_main";
			data.metal_fragment.textures.push_back("u_texture");
		}
		return data;
	}
}
