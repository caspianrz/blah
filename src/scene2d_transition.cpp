#include <noon/batch.h>
#include <noon/common.h>
#include <noon/scene_manager.h>

using namespace Noon;

namespace {
	enum class Effect {
		instant,
		fade,
		crossfade,
		slide,
		wipe,
		zoom,
		pixelate,
		dissolve,
		shader
	};

	Vec2 direction_vector(TransitionDirection2D direction) {
		switch (direction) {
			case TransitionDirection2D::left:
				return {-1, 0};
			case TransitionDirection2D::right:
				return {1, 0};
			case TransitionDirection2D::up:
				return {0, -1};
			case TransitionDirection2D::down:
				return {0, 1};
		}
		return {};
	}

	Color weight(float alpha) {
		const auto value =
			static_cast<u8>(std::round(255 * std::clamp(alpha, 0.f, 1.f)));
		return Color(value, value, value, value);
	}

	TransitionOptions timing(float duration) {
		TransitionOptions result;
		result.duration = duration;
		return result;
	}

	class EffectTransition final : public Transition2D {
	  public:
		EffectTransition(Effect effect, TransitionOptions options,
						 TransitionDirection2D direction = {},
						 MaterialRef		   material	 = {}) :
			Transition2D(std::move(options)), m_effect(effect),
			m_direction(direction), m_material(std::move(material)) {
		}

		void render(TransitionContext2D &ctx) override {
			const auto progress = ctx.eased;
			auto	  &batch	= ctx.batch;
			switch (m_effect) {
				case Effect::instant:
					batch.tex(ctx.incoming);
					break;
				case Effect::fade: {
					batch.tex(progress < .5f ? ctx.outgoing : ctx.incoming);
					auto color = options().color;
					color.a = float(color.a) * (1 - std::abs(progress * 2 - 1));
					color.premultiply();
					batch.rect(ctx.viewport, color);
					break;
				}
				case Effect::crossfade:
					batch.push_blend(BlendMode(BlendOp::Add, BlendFactor::One,
											   BlendFactor::One));
					batch.tex(ctx.outgoing, Vec2(0), weight(1 - progress));
					batch.tex(ctx.incoming, Vec2(0), weight(progress));
					batch.pop_blend();
					break;
				case Effect::slide: {
					const Vec2 delta =
						direction_vector(m_direction) * ctx.resolution;
					batch.tex(ctx.outgoing, delta * progress);
					batch.tex(ctx.incoming, delta * (progress - 1));
					break;
				}
				case Effect::wipe: {
					batch.tex(ctx.outgoing);
					Rectf	   clip		 = ctx.viewport;
					const auto direction = direction_vector(m_direction);
					if (direction.x != 0) {
						clip.w *= progress;
						if (direction.x < 0)
							clip.x += ctx.viewport.w - clip.w;
					} else {
						clip.h *= progress;
						if (direction.y < 0)
							clip.y += ctx.viewport.h - clip.h;
					}
					if (clip.w > 0 && clip.h > 0) {
						batch.push_scissor(clip);
						batch.tex(ctx.incoming);
						batch.pop_scissor();
					}
					break;
				}
				case Effect::zoom: {
					batch.tex(ctx.outgoing);
					const Vec2 center = ctx.resolution * .5f;
					batch.tex(ctx.incoming, center, center, Vec2(progress), 0,
							  weight(progress));
					break;
				}
				case Effect::pixelate:
				case Effect::dissolve:
					grid(ctx);
					break;
				case Effect::shader:
					shader_pass(ctx);
					break;
			}
		}

	  private:
		Effect				  m_effect;
		TransitionDirection2D m_direction;
		MaterialRef			  m_material;

		void grid(TransitionContext2D &ctx) {
			const bool pixelate = m_effect == Effect::pixelate;
			if (ctx.eased <= 0 || ctx.eased >= 1) {
				ctx.batch.tex(ctx.eased <= 0 ? ctx.outgoing : ctx.incoming);
				return;
			}
			const int width	 = int(ctx.resolution.x),
					  height = int(ctx.resolution.y);
			const int minimum =
				std::max(1, (std::max(width, height) + 127) / 128);
			const int cell =
				pixelate ? std::max(minimum,
									int(64 * (1 - std::abs(ctx.eased * 2 - 1))))
						 : std::max(minimum, 8);
			for (int pass = 0; pass < 2; ++pass) {
				const auto &source = pass ? ctx.incoming : ctx.outgoing;
				for (int y = 0; y < height; y += cell) {
					for (int x = 0; x < width; x += cell) {
						u32 hash = u32(x) * 0x9e3779b1u + u32(y) * 0x85ebca77u;
						hash ^= hash >> 16;
						hash *= 0x7feb352du;
						hash ^= hash >> 15;
						const bool incoming =
							pixelate ? ctx.eased >= .5f
									 : (hash & 65535u) / 65536.f < ctx.eased;
						if (incoming != bool(pass))
							continue;
						const float w = std::min(cell, width - x),
									h = std::min(cell, height - y);
						const Rectf region =
							pixelate
								? Rectf(x + int(w / 2), y + int(h / 2), 1, 1)
								: Rectf(x, y, w, h);
						ctx.batch.tex(source, region, Vec2(x, y), Vec2(0),
									  pixelate ? Vec2(w, h) : Vec2(1), 0,
									  Color::white);
					}
				}
			}
		}

		void shader_pass(TransitionContext2D &ctx) {
			if (!m_material) {
				ctx.batch.tex(ctx.incoming);
				return;
			}
			auto &batch = ctx.batch;
			// Bind outgoing as Batch's primary texture so both framebuffer
			// inputs share the UV orientation selected by the backend.
			m_material->set_texture("u_incoming", ctx.incoming);
			if (m_material->has_value("u_incoming_sampler"))
				m_material->set_sampler("u_incoming_sampler",
										batch.default_sampler);
			m_material->set_value("u_progress", ctx.eased);
			m_material->set_value("u_elapsed", ctx.elapsed);
			m_material->set_value("u_resolution", Vec2f(ctx.resolution));
			const String previous_texture = batch.texture_uniform;
			const String previous_sampler = batch.sampler_uniform;
			batch.texture_uniform		  = "u_outgoing";
			batch.sampler_uniform		  = "u_outgoing_sampler";
			batch.push_material(m_material);
			batch.tex(ctx.outgoing);
			batch.pop_material();
			batch.render(ctx.target);
			batch.clear();
			batch.texture_uniform = previous_texture;
			batch.sampler_uniform = previous_sampler;
		}
	};
} // namespace

std::unique_ptr<Transition2D> Transition2D::instant() {
	return std::make_unique<EffectTransition>(Effect::instant, timing(0));
}
std::unique_ptr<Transition2D> Transition2D::fade(float duration) {
	return fade(timing(duration));
}
std::unique_ptr<Transition2D> Transition2D::fade(TransitionOptions options) {
	return std::make_unique<EffectTransition>(Effect::fade, std::move(options));
}
std::unique_ptr<Transition2D> Transition2D::crossfade(float duration) {
	return crossfade(timing(duration));
}
std::unique_ptr<Transition2D>
Transition2D::crossfade(TransitionOptions options) {
	return std::make_unique<EffectTransition>(Effect::crossfade,
											  std::move(options));
}
std::unique_ptr<Transition2D>
Transition2D::slide(TransitionDirection2D direction, float duration) {
	return slide(direction, timing(duration));
}
std::unique_ptr<Transition2D>
Transition2D::slide(TransitionDirection2D direction,
					TransitionOptions	  options) {
	return std::make_unique<EffectTransition>(Effect::slide, std::move(options),
											  direction);
}
std::unique_ptr<Transition2D>
Transition2D::wipe(TransitionDirection2D direction, TransitionOptions options) {
	return std::make_unique<EffectTransition>(Effect::wipe, std::move(options),
											  direction);
}
std::unique_ptr<Transition2D> Transition2D::zoom(TransitionOptions options) {
	return std::make_unique<EffectTransition>(Effect::zoom, std::move(options));
}
std::unique_ptr<Transition2D>
Transition2D::pixelate(TransitionOptions options) {
	return std::make_unique<EffectTransition>(Effect::pixelate,
											  std::move(options));
}
std::unique_ptr<Transition2D>
Transition2D::dissolve(TransitionOptions options) {
	return std::make_unique<EffectTransition>(Effect::dissolve,
											  std::move(options));
}
std::unique_ptr<Transition2D> Transition2D::shader(const ShaderRef &shader,
												   float			duration) {
	return Transition2D::shader(shader, timing(duration));
}
std::unique_ptr<Transition2D> Transition2D::shader(const ShaderRef	&shader,
												   TransitionOptions options) {
	if (!shader) {
		Log::warn("Invalid Scene2D transition shader");
		return {};
	}
	auto material = Material::create(shader);
	if (!material)
		return {};
	for (const auto *name: {"u_outgoing", "u_incoming", "u_progress",
							"u_elapsed", "u_resolution", "u_matrix"})
		if (!material->has_value(name)) {
			Log::warn("Invalid Scene2D transition shader: missing %s", name);
			return {};
		}
	return std::make_unique<EffectTransition>(
		Effect::shader, std::move(options), TransitionDirection2D::left,
		std::move(material));
}
