#pragma once

#include <blah_geometry.h>
#include <blah_scene2d.h>
#include <blah_subtexture.h>

#include <variant>

namespace Blah {
	class Batch;

	struct Camera2D {
		// Camera-local extent centered on its local origin.
		Vec2 size{320, 180};
	};

	struct View2D {
		Mat3  world_to_pixels{1};
		Rectf viewport;
		bool  pixel_snap = false;
	};

	// Builds a view in target pixels. A hidden, disabled or singular camera
	// cannot produce a view. An identity View2D also works for pixel-space
	// scenes.
	std::optional<View2D> scene_view(Scene2D &scene, Node2D camera,
									 Rectf viewport, bool pixel_snap = false);

	struct SpriteStyle2D {
		Color		tint = Color::white;
		MaterialRef material;
	};

	struct Sprite2D {
		Subtexture	  image;
		SpriteStyle2D style;
	};

	struct SpriteFrame2D {
		Subtexture image;
		double	   seconds = 0;
	};

	// Immutable frame timing and atlas references, shareable across nodes.
	class SpriteClip2D {
	  public:
		explicit SpriteClip2D(std::vector<SpriteFrame2D> frames);
		const Subtexture *sample(double seconds, bool loop) const;
		double			  duration() const;

	  private:
		std::vector<SpriteFrame2D> m_frames;
		std::vector<double>		   m_ends;
	};

	struct AnimatedSprite2D {
		std::shared_ptr<const SpriteClip2D> clip;
		double								time = 0;
		bool								loop = true;
		SpriteStyle2D						style;
	};

	// Explicit playback step. Hidden nodes continue to animate, disabled nodes
	// pause.
	void advance_animations(Scene2D &scene, double seconds);

	// Adapter for particles, shapes, text, and caller-supplied 2D passes.
	struct Drawable2D {
		std::optional<Rectf>		local_bounds;
		std::shared_ptr<const void> payload;
		void (*emit)(Batch &batch, const void *payload) = nullptr;
	};

	struct RenderItem2D {
		Node2D							   node;
		NodeOrder2D						   order;
		Mat3							   local_to_pixels{1};
		std::variant<Sprite2D, Drawable2D> drawable;
	};

	struct RenderStats2D {
		std::size_t candidates = 0;
		std::size_t culled	   = 0;
		std::size_t queued	   = 0;
	};

	// Owns the extracted sprite references and drawable payloads until the
	// next extraction, even if the source nodes are removed in the meantime.
	class RenderQueue2D {
	  public:
		void reserve(std::size_t count);
		void extract(Scene2D &scene, const View2D &view);
		const std::vector<RenderItem2D> &items() const;
		RenderStats2D					 stats() const;
		Rectf							 viewport() const;

		// Emits into the current Batch layer in queue order. The caller owns
		// target selection, Batch::render, and post-processing.
		void submit(Batch &batch) const;

	  private:
		struct SortKey {
			NodeOrder2D order;
			u64			serial;
			std::size_t index;
		};

		std::vector<RenderItem2D> m_items;
		std::vector<SortKey>	  m_keys;
		Rectf					  m_viewport;
		RenderStats2D			  m_stats;
	};
} // namespace Blah
