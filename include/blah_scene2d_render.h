#pragma once

#include <blah_scene2d.h>
#include <blah_subtexture.h>

#include <unordered_map>

namespace Blah {
	class SpriteFont;
	class SpriteAsset;
	struct TextureRegion : Subtexture {
		Vec2 pivot{0};
		TextureRegion() = default;
		TextureRegion(const Subtexture &region) : Subtexture(region) {
		}
		explicit TextureRegion(const TextureRef &texture) :
			Subtexture(texture ? Subtexture(texture) : Subtexture()) {
		}
		using Subtexture::Subtexture;
		// The atlas rectangle contains the source rotated clockwise.
		static TextureRegion rotated_clockwise(const TextureRef &texture,
											   Rectf source, Rectf frame);
		TextureRegion		 crop(const Rectf &clip) const;
		Rectf				 drawn_bounds() const;

	  private:
		bool m_rotated = false;
	};

	enum class ViewportPolicy2D {
		stretch,
		fit,
		fill,
		letterbox,
		integer_scale
	};

	struct View2D {
		Mat3  world_to_pixels{1};
		Rectf viewport;
		bool  pixel_snap = false;
	};

	class Camera2D : public Object2D {
	  public:
		void set_logical_size(Vec2 size);
		void set_zoom(float zoom);
		void set_anchor(Vec2 anchor);
		// Bounds clamp the world point at the camera anchor.
		void				set_camera_bounds(std::optional<Rectf> bounds);
		std::optional<Vec2> screen_to_world(Vec2 screen) const;
		std::optional<Vec2> world_to_screen(Vec2 world) const;
		// Target-pixel viewport. An empty value selects the entire target.
		void set_viewport(std::optional<Rectf> viewport) {
			m_viewport = viewport;
		}
		void set_policy(ViewportPolicy2D policy) {
			m_policy = policy;
		}
		void set_pixel_snap(bool value) {
			m_snap = value;
		}
		void set_layer_range(LayerIndex first, LayerIndex last) {
			m_first = first;
			m_last	= last;
		}
		std::optional<View2D> view(Vec2 target_size) const;
		std::optional<Vec2>	  screen_to_world(Vec2 screen,
											  Vec2 target_size) const;
		std::optional<Vec2> world_to_screen(Vec2 world, Vec2 target_size) const;
		std::optional<Rectf> visible_world_bounds(Vec2 target_size) const;

	  private:
		friend class Scene2D;
		Vec2				 m_size{320, 180};
		Vec2				 m_anchor{0};
		float				 m_zoom = 1;
		std::optional<Rectf> m_viewport;
		std::optional<Rectf> m_camera_bounds;
		ViewportPolicy2D	 m_policy = ViewportPolicy2D::fit;
		bool				 m_snap	  = false;
		LayerIndex			 m_first  = INT32_MIN;
		LayerIndex			 m_last	  = INT32_MAX;
	};

	class RenderContext2D {
	  public:
		void texture(const TextureRegion &image, Vec2 position = {},
					 Color color = Color::white);
		void texture(const TextureRef &image, Vec2 position = {},
					 Color color = Color::white);
		void texture(const TextureRegion &image, const Mat3 &local,
					 Color color);
		void rect(Rectf bounds, Color color);
		bool overlaps_clip(Rectf local_bounds) const;
		void world_texture(const TextureRegion &image, const Mat3 &world,
						   Color color);
		void circle(Vec2 center, float radius, Color color, int steps = 32);
		void ellipse(Vec2 center, Vec2 radii, Color color, int steps = 32);
		void line(Vec2 from, Vec2 to, Color color, float thickness = 1);
		void polyline(const std::vector<Vec2> &points, Color color,
					  float thickness = 1);
		void triangle(Vec2 a, Vec2 b, Vec2 c, Color color);
		// Filled simple polygon. Holes and self-intersections are unsupported.
		bool polygon(const std::vector<Vec2> &points, Color color);
		void quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, Color color);
		// Solid indexed triangles. A malformed index buffer is rejected.
		bool mesh(const std::vector<Vec2> &vertices,
				  const std::vector<u32> &indices, Color color);
		void text(const SpriteFont &font, const String &text, Vec2 position,
				  Color color = Color::white);

	  private:
		friend class Scene2D;
		RenderContext2D(Batch &batch, Mat3 transform, Rectf viewport) :
			m_batch(batch), m_view(transform), m_clip(viewport) {
		}
		Batch	   &m_batch;
		Mat3		m_view;
		Rectf		m_clip;
		Color		m_tint	  = Color::white;
		float		m_opacity = 1;
		MaterialRef m_base_material;
		BlendMode	m_base_blend	  = BlendMode::Normal;
		bool		m_custom_material = false;
		bool		m_custom_blend	  = false;
		bool		m_premultiply	  = true;
		bool		m_snap			  = false;
		LayerIndex	m_first			  = INT32_MIN;
		LayerIndex	m_last			  = INT32_MAX;
		Color		tint(Color color) const;
	};

	class Drawable2D : public Object2D {
	  public:
		void set_color(Color color) {
			m_color = color;
		}
		void set_blend_mode(BlendMode mode) {
			m_blend = mode;
		}
		void set_material(MaterialRef material) {
			m_material = std::move(material);
		}
		void set_sampler(TextureSampler sampler) {
			m_sampler = sampler;
		}
		void set_pixel_snap(bool value) {
			m_pixel_snap = value;
		}

	  protected:
		virtual void on_draw(RenderContext2D &context) = 0;

	  private:
		friend class Scene2D;
		Color						  m_color = Color::white;
		BlendMode					  m_blend = BlendMode::Normal;
		MaterialRef					  m_material;
		std::optional<TextureSampler> m_sampler;
		bool						  m_pixel_snap = false;
	};

	// Rectangular scissor in target pixels, computed from the transformed
	// local rectangle. A rotated mask clips to its axis-aligned enclosure.
	class Mask2D : public Object2D {
	  public:
		explicit Mask2D(Rectf bounds = {}) : m_bounds(bounds) {
		}
		void set_bounds(Rectf bounds) {
			m_bounds = bounds;
			invalidate_bounds();
		}
		std::optional<Rectf> local_bounds() const override {
			return m_bounds;
		}

	  private:
		Rectf m_bounds;
	};

	class Sprite2D : public Drawable2D {
	  public:
		Sprite2D() = default;
		explicit Sprite2D(TextureRegion image) : m_image(std::move(image)) {
			set_pivot(m_image.pivot);
		}
		explicit Sprite2D(const TextureRef &texture) : m_image(texture) {
		}
		void set_image(TextureRegion image) {
			m_image = std::move(image);
			invalidate_bounds();
		}
		const TextureRegion &image() const {
			return m_image;
		}
		void set_flip(bool horizontal, bool vertical) {
			m_flip_x = horizontal;
			m_flip_y = vertical;
			invalidate_bounds();
		}
		std::optional<Rectf> local_bounds() const override;

	  protected:
		void on_draw(RenderContext2D &context) override;

	  private:
		TextureRegion m_image;
		bool		  m_flip_x = false;
		bool		  m_flip_y = false;
	};

	struct SpriteFrame2D {
		TextureRegion image;
		double		  seconds = 0;
		std::string	  event;
	};

	class AnimationClip2D {
	  public:
		explicit AnimationClip2D(std::vector<SpriteFrame2D> frames);
#ifdef BLAH_TEXTURE_ATLASES
		static std::shared_ptr<const AnimationClip2D>
		from_aseprite(SpriteAsset &asset, std::string_view tag = {});
#endif
		std::size_t frame_at(double time) const;
		std::size_t frame_count() const {
			return m_frames.size();
		}
		const SpriteFrame2D &frame(std::size_t index) const {
			return m_frames.at(index);
		}
		double frame_end(std::size_t index) const {
			return m_ends.at(index);
		}
		const TextureRegion *sample(double seconds, bool loop) const;
		double				 duration() const;

	  private:
		std::vector<SpriteFrame2D> m_frames;
		std::vector<double>		   m_ends;
	};

	class Animatable2D {
	  public:
		virtual ~Animatable2D()				   = default;
		virtual void pause(bool paused = true) = 0;
		virtual void stop()					   = 0;
		virtual void seek(double seconds)	   = 0;
		virtual void advance(double seconds)   = 0;
	};

	class AnimatedSprite2D : public Drawable2D, public Animatable2D {
	  public:
		bool add_animation(std::string							  name,
						   std::shared_ptr<const AnimationClip2D> clip);
		bool play(std::string_view name);
		void set_speed(double speed);
		void set_loop(bool value) {
			m_loop = value;
			++m_playback_serial;
		}
		void pause(bool paused = true) override {
			m_paused = paused;
		}
		void stop() override;
		void seek(double seconds) override;
		void advance(double seconds) override;
		// Up to 256 crossed frame boundaries are dispatched per advance.
		void
		on_frame(std::function<void(std::size_t, std::string_view)> callback) {
			m_frame = std::move(callback);
		}
		void on_complete(std::function<void()> callback) {
			m_complete = std::move(callback);
		}
		std::optional<Rectf> local_bounds() const override;

	  protected:
		void on_draw(RenderContext2D &context) override;

	  private:
		std::unordered_map<std::string, std::shared_ptr<const AnimationClip2D>>
														   m_clips;
		std::shared_ptr<const AnimationClip2D>			   m_clip;
		std::function<void()>							   m_complete;
		std::function<void(std::size_t, std::string_view)> m_frame;
		u64	   m_playback_serial = 0;
		void   advance_events(double step);
		double m_time	 = 0;
		double m_speed	 = 1;
		bool   m_loop	 = true;
		bool   m_paused	 = false;
		bool   m_playing = false;
	};

	class SpriteBatch2D : public Drawable2D {
	  public:
		struct Element {
			TextureRegion image;
			Vec2		  position{0};
			Vec2		  scale{1};
			float		  rotation = 0;
			Color		  color	   = Color::white;
			bool		  visible  = true;
		};
		// Elements render in vector order. Erasure preserves relative order.
		std::vector<Element> &elements() {
			return m_elements;
		}
		const std::vector<Element> &elements() const {
			return m_elements;
		}

	  protected:
		void on_draw(RenderContext2D &context) override;

	  private:
		std::vector<Element> m_elements;
	};
} // namespace Blah
