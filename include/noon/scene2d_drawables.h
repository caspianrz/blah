#pragma once

#include <noon/scene2d_render.h>
#include <noon/spritefont.h>

#include <random>
#include <tuple>

namespace Noon {
	class Graphics2D : public Drawable2D {
	  public:
		void clear();
		void begin_fill(Color color) {
			m_fill = color;
		}
		void end_fill() {
			m_fill.reset();
		}
		void line_style(float width, Color color);
		void draw_line(Vec2 from, Vec2 to);
		void draw_polyline(const std::vector<Vec2> &points);
		void draw_rect(float x, float y, float width, float height);
		void draw_rounded_rect(Rectf rect, float radius, int steps = 8);
		void draw_circle(float x, float y, float radius, int steps = 32);
		void draw_ellipse(Vec2 center, Vec2 radii, int steps = 32);
		void draw_arc(Vec2 center, Vec2 radii, float start, float end,
					  int steps = 32);
		void draw_triangle(Vec2 a, Vec2 b, Vec2 c);
		// Closed simple polygon. Holes and self-intersections are unsupported.
		bool				 draw_polygon(const std::vector<Vec2> &points);
		std::optional<Rectf> local_bounds() const override {
			return m_bounds;
		}

	  protected:
		void on_draw(RenderContext2D &context) override;

	  private:
		struct Triangle {
			Vec2  a, b, c;
			Color color;
		};
		std::vector<Triangle> m_triangles;
		std::optional<Color>  m_fill;
		std::optional<Rectf>  m_bounds;
		float				  m_line_width = 0;
		Color				  m_line_color = Color::white;
		void				  add_triangle(Vec2 a, Vec2 b, Vec2 c, Color color);
	};

	enum class TextAlign2D { left, center, right };

	class Text2D : public Drawable2D {
	  public:
		using Font = std::shared_ptr<const SpriteFont>;
		explicit Text2D(Font font = {}, std::string text = {});
		void				 set_text(std::string text);
		void				 set_font(Font font);
		void				 set_wrap_width(float width);
		void				 set_alignment(TextAlign2D alignment);
		void				 set_spacing(float character, float line);
		Vec2				 measure() const;
		std::optional<Rectf> local_bounds() const override;

	  protected:
		struct Run {
			std::string	  text;
			Font		  font;
			Color		  color = Color::white;
			float		  scale = 1;
			TextureRegion image;
		};
		void set_runs(std::vector<Run> runs);
		void on_draw(RenderContext2D &context) override;

	  private:
		struct Glyph {
			TextureRegion image;
			Vec2		  position;
			float		  scale;
			Color		  color;
		};
		Font						 m_font;
		std::vector<Run>			 m_runs;
		mutable std::vector<Glyph>	 m_glyphs;
		mutable std::optional<Rectf> m_ink;
		mutable Vec2				 m_measured{0};
		mutable bool				 m_dirty			 = true;
		float						 m_wrap				 = 0;
		float						 m_character_spacing = 0;
		float						 m_line_spacing		 = 0;
		TextAlign2D					 m_alignment		 = TextAlign2D::left;
		void						 layout() const;
	};

	class RichText2D : public Text2D {
	  public:
		using Text2D::Text2D;
		using Span = Run;
		void set_spans(std::vector<Span> spans) {
			set_runs(std::move(spans));
		}
	};

	class TileMap2D : public Drawable2D {
	  public:
		struct Tile {
			TextureRegion image;
			float		  rotation = 0;
			bool		  flip_x   = false;
			bool		  flip_y   = false;
		};
		explicit TileMap2D(Vec2 tile_size = {16, 16});
		void		set_tile_size(Vec2 size);
		void		set_tile(int32_t layer, int32_t x, int32_t y, Tile tile);
		bool		remove_tile(int32_t layer, int32_t x, int32_t y);
		void		clear();
		std::size_t chunk_count() const {
			return m_chunks.size();
		}

	  protected:
		void on_draw(RenderContext2D &context) override;

	  private:
		static constexpr int chunk_size = 16;
		using Key						= std::tuple<int32_t, int32_t, int32_t>;
		struct Entry {
			TextureRegion image;
			Mat3		  matrix;
		};
		struct Chunk {
			std::map<int, Tile>	 tiles;
			std::vector<Entry>	 entries;
			std::optional<Rectf> bounds;
			bool				 dirty = true;
		};
		std::map<Key, Chunk>	   m_chunks;
		Vec2					   m_tile_size{16, 16};
		static std::pair<Key, int> address(int32_t layer, int32_t x, int32_t y);
		void					   rebuild(const Key &key, Chunk &chunk);
	};

	class Particles2D : public Drawable2D {
	  public:
		enum class Space { local, world };
		enum class Shape { point, rectangle, ellipse };
		struct Options {
			TextureRegion image;
			Vec2		  velocity{0};
			Vec2		  velocity_spread{0};
			Vec2		  acceleration{0};
			Vec2		  extent{0};
			Color		  color			   = Color::white;
			float		  lifetime		   = 1;
			float		  scale			   = 1;
			float		  rotation		   = 0;
			float		  angular_velocity = 0;
			float		  rate			   = 0;
			std::size_t	  capacity		   = 1024;
			Space		  space			   = Space::local;
			Shape		  shape			   = Shape::point;
		};
		void set_options(Options options);
		void set_seed(u32 seed) {
			m_random.seed(seed);
		}
		void		burst(std::size_t count);
		void		clear();
		std::size_t active_particles() const {
			return m_particles.size();
		}

	  protected:
		void on_update(float delta) override;
		void on_draw(RenderContext2D &context) override;

	  private:
		struct Particle {
			Vec2  position, velocity, acceleration;
			float age, lifetime, scale, rotation, spin;
			bool  world;
		};
		Options				  m_options;
		std::mt19937		  m_random{std::random_device{}()};
		std::vector<Particle> m_particles;
		double				  m_emission = 0;
	};

	class NineSlice2D : public Drawable2D {
	  public:
		enum class Mode { stretch, tile };
		explicit NineSlice2D(TextureRegion image = {});
		void set_image(TextureRegion image) {
			m_image = std::move(image);
		}
		void set_size(Vec2 size);
		void set_borders(float left, float top, float right, float bottom);
		void set_mode(Mode mode) {
			m_mode = mode;
		}
		std::optional<Rectf> local_bounds() const override;

	  protected:
		void on_draw(RenderContext2D &context) override;

	  private:
		TextureRegion m_image;
		Vec2		  m_size{0};
		Vec4		  m_borders{0};
		Mode		  m_mode = Mode::stretch;
	};
} // namespace Noon
