#include <noon/app.h>
#include <noon/post_process.h>
#include <post_grayscale.hpp>

#include <algorithm>

using namespace Noon;

namespace {
	bool resize_target(TargetRef &target, int width, int height) {
		if (!target || target->width() != width || target->height() != height)
			target = Target::create(width, height);
		return static_cast<bool>(target);
	}

	bool color_texture(const TextureRef &texture) {
		return texture && texture->format() != TextureFormat::None &&
			   texture->format() != TextureFormat::DepthStencil;
	}

	int input_slot(const MaterialRef &material) {
		for (const auto &uniform : material->shader()->uniforms())
			if (uniform.type == UniformType::Texture2D && uniform.name == "u_texture")
				return uniform.register_index;
		return -1;
	}
}

TargetRef PostProcess::capture() {
	if (!App::is_running())
		return {};
	const auto &backbuffer = App::backbuffer();
	const int width = backbuffer->width();
	const int height = backbuffer->height();
	if (width <= 0 || height <= 0 || !resize_target(m_capture, width, height))
		return {};
	return m_capture;
}

bool PostProcess::render(const TextureRef &source, const Vector<MaterialRef> &passes,
						 const TargetRef &output) {
	if (!App::is_running() || !color_texture(source))
		return false;

	const auto &backbuffer = App::backbuffer();
	const auto &destination = output ? output : backbuffer;
	if (destination->width() <= 0 || destination->height() <= 0)
		return false;

	for (const auto &material : passes)
		if (!material || input_slot(material) < 0 ||
			!material->has_value("u_texture_sampler") || !material->has_value("u_matrix"))
			return false;

	if (destination != backbuffer) {
		const auto &attachments = destination->textures();
		if (attachments.size() == 0 || !color_texture(attachments[0]))
			return false;
		for (const auto &attachment : attachments) {
			if (passes.size() <= 1 && attachment == source)
				return false;
			if (passes.size()) {
				const auto &material = passes.back();
				const auto &textures = material->textures();
				const int slot = input_slot(material);
				for (int i = 0; i < textures.size(); ++i)
					if (i != slot && textures[i] == attachment)
						return false;
			}
		}
	}

	const int width = source->width();
	const int height = source->height();
	if (width <= 0 || height <= 0)
		return false;
	for (int i = 0; i < passes.size() - 1 && i < 2; ++i)
		if (!resize_target(m_intermediate[i], width, height))
			return false;

	TextureRef input = source;
	const int count = passes.size() > 0 ? passes.size() : 1;
	for (int i = 0; i < count; ++i) {
		const auto &target = i + 1 == count ? destination : m_intermediate[i % 2];
		const MaterialRef material = passes.size() ? passes[i] : MaterialRef();
		TextureRef previous_texture;
		TextureSampler previous_sampler;
		float previous_matrix[16];
		bool restore_matrix = false;
		if (material) {
			previous_texture = material->get_texture("u_texture");
			previous_sampler = material->get_sampler("u_texture_sampler");
			i64 length = 0;
			const auto *value = material->get_value("u_matrix", &length);
			restore_matrix = value && length == 16;
			if (restore_matrix)
				std::copy_n(value, 16, previous_matrix);
			m_batch.push_material(material);
		}
		m_batch.set_sampler(sampler);
		m_batch.push_blend(BlendMode(BlendOp::Add, BlendFactor::One, BlendFactor::Zero));
		const Vec2f scale(static_cast<float>(target->width()) / width,
						  static_cast<float>(target->height()) / height);
		m_batch.tex(input, Vec2f::zero, Vec2f::zero, scale, 0, Color::white);
		m_batch.render(target);
		m_batch.clear();
		if (material) {
			material->set_texture("u_texture", previous_texture);
			material->set_sampler("u_texture_sampler", previous_sampler);
			if (restore_matrix)
				material->set_value("u_matrix", previous_matrix, 16);
		}
		if (i + 1 < count)
			input = target->texture(0);
	}
	return true;
}

MaterialRef PostProcess::grayscale(float amount) {
	if (!App::is_running())
		return {};
	using namespace CompiledShaders;
	const auto renderer = App::renderer().type;
	auto data = batch_shader_data(renderer, post_grayscale(renderer));
	if (renderer == RendererType::Metal)
		data.metal_fragment.uniform_buffers.expand()->push_back({"u_amount", UniformType::Float});

	const auto shader = Shader::create(data);
	if (!shader)
		return {};
	auto material = Material::create(shader);
	material->set_value("u_amount", amount);
	return material;
}
