#pragma once

#include <blah_app.h>
#include <scene2d_example_transition.hpp>

inline Blah::ShaderRef example_transition_shader() {
	using namespace Blah;
	using namespace Blah::CompiledShaders;
	const auto renderer = App::renderer().type;
	auto	   data =
		batch_shader_data(renderer, scene2d_example_transition(renderer));
	if (renderer == RendererType::Metal) {
		data.metal_fragment.textures.clear();
		data.metal_fragment.textures.push_back("u_outgoing");
		data.metal_fragment.textures.push_back("u_incoming");
		auto *uniforms = data.metal_fragment.uniform_buffers.expand();
		uniforms->push_back({"u_progress", UniformType::Float});
		uniforms->push_back({"u_elapsed", UniformType::Float});
		uniforms->push_back({"u_resolution", UniformType::Float2});
	}
	return Shader::create(data);
}
