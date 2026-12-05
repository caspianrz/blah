#include <blah_geometry.h>
#include <blah_scene2d_drawables.h>

#include "scene2d/polygon.h"

using namespace Blah;

namespace {
	constexpr float tau = 6.28318530718f;

	bool finite_point(Vec2 value) {
		return std::isfinite(value.x) && std::isfinite(value.y);
	}

	float positive(float value) {
		return std::isfinite(value) ? std::max(0.f, value) : 0.f;
	}

	void expand(std::optional<Rectf> &bounds, Math::AABB box) {
		if (bounds) {
			auto existing = Math::bounds(*bounds);
			box.min		  = glm::min(box.min, existing.min);
			box.max		  = glm::max(box.max, existing.max);
		}
		bounds = Rectf(box.min.x, box.min.y, box.max.x - box.min.x,
					   box.max.y - box.min.y);
	}

	std::vector<Vec2> arc(Vec2 center, Vec2 radii, float from, float to,
						  int steps, bool closed) {
		steps = std::clamp(steps, 1, 4096);
		std::vector<Vec2> points;
		const int		  count = steps + !closed;
		points.reserve(count);
		for (int index = 0; index < count; ++index) {
			const auto angle = from + (to - from) * index / steps;
			points.push_back(center +
							 Vec2(std::cos(angle), std::sin(angle)) * radii);
		}
		return points;
	}
} // namespace

void Graphics2D::clear() {
	m_triangles.clear();
	m_bounds.reset();
	invalidate_bounds();
}

void Graphics2D::line_style(float width, Color color) {
	m_line_width = positive(width);
	m_line_color = color;
}

void Graphics2D::add_triangle(Vec2 a, Vec2 b, Vec2 c, Color color) {
	m_triangles.push_back({a, b, c, color});
	invalidate_bounds();
	expand(m_bounds,
		   {glm::min(a, glm::min(b, c)), glm::max(a, glm::max(b, c))});
}

void Graphics2D::draw_line(Vec2 from, Vec2 to) {
	const auto line	  = to - from;
	const auto length = glm::length(line);
	if (m_line_width <= 0 || !std::isfinite(length) || length == 0)
		return;
	const auto half = Vec2(-line.y, line.x) * (m_line_width / (length * 2));
	add_triangle(from - half, to - half, to + half, m_line_color);
	add_triangle(from - half, to + half, from + half, m_line_color);
}

void Graphics2D::draw_polyline(const std::vector<Vec2> &points) {
	for (std::size_t index = 1; index < points.size(); ++index)
		draw_line(points[index - 1], points[index]);
}

void Graphics2D::draw_rect(float x, float y, float width, float height) {
	draw_polygon(
		{{x, y}, {x + width, y}, {x + width, y + height}, {x, y + height}});
}

void Graphics2D::draw_rounded_rect(Rectf rect, float radius, int steps) {
	if (rect.w <= 0 || rect.h <= 0)
		return;
	radius = std::min({positive(radius), rect.w * .5f, rect.h * .5f});
	if (radius <= 0) {
		draw_rect(rect.x, rect.y, rect.w, rect.h);
		return;
	}
	const Vec2 centers[] = {
		{rect.x + rect.w - radius, rect.y + radius},
		{rect.x + rect.w - radius, rect.y + rect.h - radius},
		{rect.x + radius, rect.y + rect.h - radius},
		{rect.x + radius, rect.y + radius}};
	std::vector<Vec2> points;
	for (int corner = 0; corner < 4; ++corner) {
		auto segment =
			arc(centers[corner], Vec2(radius), (corner - 1) * tau / 4,
				corner * tau / 4, steps, false);
		for (auto point: segment)
			if (points.empty() ||
				glm::length(points.back() - point) > radius * 1e-6f)
				points.push_back(point);
	}
	if (glm::length(points.back() - points.front()) <= radius * 1e-6f)
		points.pop_back();
	draw_polygon(points);
}

void Graphics2D::draw_circle(float x, float y, float radius, int steps) {
	draw_ellipse({x, y}, Vec2(radius), steps);
}

void Graphics2D::draw_ellipse(Vec2 center, Vec2 radii, int steps) {
	if (radii.x > 0 && radii.y > 0 && steps >= 3)
		draw_polygon(arc(center, radii, 0, tau, steps, true));
}

void Graphics2D::draw_arc(Vec2 center, Vec2 radii, float start, float end,
						  int steps) {
	if (radii.x > 0 && radii.y > 0)
		draw_polyline(arc(center, radii, start, end, steps, false));
}

void Graphics2D::draw_triangle(Vec2 a, Vec2 b, Vec2 c) {
	draw_polygon({a, b, c});
}

bool Graphics2D::draw_polygon(const std::vector<Vec2> &points) {
	if (points.size() < 3 ||
		!std::all_of(points.begin(), points.end(), finite_point))
		return false;
	if (m_fill) {
		std::vector<Internal::Triangle2D> triangles;
		if (!Internal::triangulate_polygon(points, triangles))
			return false;
		for (const auto &triangle: triangles)
			add_triangle(triangle[0], triangle[1], triangle[2], *m_fill);
	}
	draw_polyline(points);
	draw_line(points.back(), points.front());
	return true;
}

void Graphics2D::on_draw(RenderContext2D &context) {
	for (const auto &triangle: m_triangles)
		context.triangle(triangle.a, triangle.b, triangle.c, triangle.color);
}

Text2D::Text2D(Font font, std::string text) : m_font(std::move(font)) {
	set_text(std::move(text));
}

void Text2D::set_text(std::string text) {
	set_runs({{std::move(text), {}, Color::white, 1, {}}});
}
void Text2D::set_runs(std::vector<Run> runs) {
	m_runs	= std::move(runs);
	m_dirty = true;
	invalidate_bounds();
}
void Text2D::set_font(Font font) {
	m_font	= std::move(font);
	m_dirty = true;
	invalidate_bounds();
}
void Text2D::set_wrap_width(float width) {
	m_wrap	= positive(width);
	m_dirty = true;
	invalidate_bounds();
}
void Text2D::set_alignment(TextAlign2D align) {
	m_alignment = align;
	m_dirty		= true;
	invalidate_bounds();
}

void Text2D::set_spacing(float character, float line) {
	m_character_spacing = positive(character);
	m_line_spacing		= positive(line);
	invalidate_bounds();
	m_dirty = true;
}

void Text2D::layout() const {
	if (!m_dirty)
		return;
	m_ink.reset();
	m_glyphs.clear();
	struct Line {
		std::size_t end;
		float		width, ascent, height;
	};
	std::vector<Line> lines;
	float			  x = 0, height = 0, ascent = 0;
	auto			  newline = [&] {
		const float fallback = m_font ? m_font->line_height() : 0;
		lines.push_back(
			{m_glyphs.size(), x, ascent, height > 0 ? height : fallback});
		x = height = ascent = 0;
	};
	for (const auto &run: m_runs) {
		const auto	font  = run.font ? run.font : m_font;
		const float scale = positive(run.scale);
		if (scale == 0)
			continue;
		if (run.image.texture) {
			const float width = run.image.width() * scale;
			const float rise  = run.image.height() * scale;
			if (m_wrap > 0 && x > 0 && x + width > m_wrap)
				newline();
			m_glyphs.push_back({run.image, {x, -rise}, scale, run.color});
			ascent = std::max(ascent, rise);
			height = std::max(height, rise);
			x += width + m_character_spacing;
		}
		if (!font)
			continue;
		u32 last = 0;
		for (Utf8 codepoint(run.text.c_str()); codepoint.character;
			 codepoint.next()) {
			if (codepoint.character == '\n') {
				newline();
				last = 0;
				continue;
			}
			const auto &glyph = (*font)[codepoint.character];
			float		kern =
				last ? font->get_kerning(last, codepoint.character) * scale : 0;
			const float advance = glyph.advance * scale + m_character_spacing;
			if (m_wrap > 0 && x > 0 && x + advance + kern > m_wrap) {
				newline();
				kern = 0;
			}
			x += kern;
			if (glyph.subtexture.texture)
				m_glyphs.push_back({glyph.subtexture,
									Vec2(x, 0) + Vec2(glyph.offset) * scale,
									scale, run.color});
			height = std::max(height, font->line_height() * scale);
			ascent = std::max(ascent, (font->ascent + font->descent) * scale);
			x += advance;
			last = codepoint.character;
		}
	}
	newline();
	float max_width = 0;
	for (const auto &line: lines)
		max_width = std::max(max_width, line.width);
	const float layout_width = std::max(max_width, m_wrap);
	std::size_t first		 = 0;
	float		y			 = 0;
	for (const auto &line: lines) {
		const float remaining = layout_width - line.width;
		const float align =
			m_alignment == TextAlign2D::center
				? remaining * .5f
				: (m_alignment == TextAlign2D::right ? remaining : 0);
		for (; first < line.end; ++first) {
			auto &glyph = m_glyphs[first];
			glyph.position += Vec2(align, y + line.ascent);
			const auto bounds = glyph.image.drawn_bounds();
			const Vec2 origin =
				glyph.position + Vec2(bounds.x, bounds.y) * glyph.scale;
			expand(m_ink,
				   {origin, origin + Vec2(bounds.w, bounds.h) * glyph.scale});
		}
		y += line.height + m_line_spacing;
	}
	m_measured = Vec2(max_width, std::max(0.f, y - m_line_spacing));
	m_dirty	   = false;
}

Vec2 Text2D::measure() const {
	layout();
	return m_measured;
}
std::optional<Rectf> Text2D::local_bounds() const {
	layout();
	return m_ink;
}

void Text2D::on_draw(RenderContext2D &context) {
	layout();
	for (const auto &glyph: m_glyphs)
		context.texture(glyph.image,
						Math::translation(glyph.position) *
							Math::scaling(Vec2(glyph.scale)),
						glyph.color);
}

TileMap2D::TileMap2D(Vec2 size) {
	set_tile_size(size);
}

void TileMap2D::set_tile_size(Vec2 size) {
	if (!finite_point(size) || size.x <= 0 || size.y <= 0 ||
		m_tile_size == size)
		return;
	m_tile_size = size;
	for (auto &entry: m_chunks)
		entry.second.dirty = true;
}

std::pair<TileMap2D::Key, int> TileMap2D::address(int32_t layer, int32_t x,
												  int32_t y) {
	const auto divide = [](int32_t value) {
		return value / chunk_size - (value % chunk_size < 0);
	};
	const int32_t column = divide(x), row = divide(y);
	return {{layer, row, column},
			(y - row * chunk_size) * chunk_size + (x - column * chunk_size)};
}

void TileMap2D::set_tile(int32_t layer, int32_t x, int32_t y, Tile tile) {
	if (!tile.image.texture) {
		remove_tile(layer, x, y);
		return;
	}
	const auto [key, index] = address(layer, x, y);
	auto &chunk				= m_chunks[key];
	chunk.tiles.insert_or_assign(index, std::move(tile));
	chunk.dirty = true;
}

bool TileMap2D::remove_tile(int32_t layer, int32_t x, int32_t y) {
	const auto [key, index] = address(layer, x, y);
	auto found				= m_chunks.find(key);
	if (found == m_chunks.end() || !found->second.tiles.erase(index))
		return false;
	if (found->second.tiles.empty())
		m_chunks.erase(found);
	else
		found->second.dirty = true;
	return true;
}

void TileMap2D::clear() {
	m_chunks.clear();
}

void TileMap2D::rebuild(const Key &key, Chunk &chunk) {
	chunk.entries.clear();
	chunk.bounds.reset();
	const auto [layer, row, column] = key;
	for (const auto &entry: chunk.tiles) {
		const auto &tile   = entry.second;
		const auto	offset = entry.first;
		const Vec2	cell(column * chunk_size + offset % chunk_size,
						 row * chunk_size + offset / chunk_size);
		const Vec2	size(tile.image.width(), tile.image.height());
		if (size.x <= 0 || size.y <= 0 || !std::isfinite(tile.rotation))
			continue;
		const Vec2 scale(tile.flip_x ? -1 : 1, tile.flip_y ? -1 : 1);
		const auto matrix =
			Math::affine((cell + .5f) * m_tile_size, size * .5f,
						 scale * m_tile_size / size, tile.rotation);
		chunk.entries.push_back({tile.image, matrix});
		const auto region = tile.image.drawn_bounds();
		expand(chunk.bounds, Math::transformed_bounds(region, matrix));
	}
	chunk.dirty = false;
}

void TileMap2D::on_draw(RenderContext2D &context) {
	for (auto &entry: m_chunks) {
		auto &chunk = entry.second;
		if (chunk.dirty)
			rebuild(entry.first, chunk);
		if (chunk.bounds && context.overlaps_clip(*chunk.bounds))
			for (const auto &tile: chunk.entries)
				context.texture(tile.image, tile.matrix, Color::white);
	}
}

void Particles2D::set_options(Options options) {
	options.rate	 = positive(options.rate);
	options.lifetime = positive(options.lifetime);
	options.scale	 = positive(options.scale);
	m_particles.reserve(options.capacity);
	if (m_particles.size() > options.capacity)
		m_particles.resize(options.capacity);
	m_options = std::move(options);
}

void Particles2D::burst(std::size_t count) {
	if (m_options.lifetime <= 0 || !m_options.image.texture)
		return;
	const bool world	 = m_options.space == Space::world;
	const Mat3 transform = world ? world_matrix() : Mat3(1);
	std::uniform_real_distribution<float> unit(-1, 1);
	count = std::min(count, m_options.capacity - m_particles.size());
	for (std::size_t index = 0; index < count; ++index) {
		Vec2 point(0);
		if (m_options.shape == Shape::rectangle)
			point = Vec2(unit(m_random), unit(m_random)) * m_options.extent;
		if (m_options.shape == Shape::ellipse) {
			const float angle  = tau * unit(m_random);
			const float radius = std::sqrt((unit(m_random) + 1) * .5f);
			point = Vec2(std::cos(angle), std::sin(angle)) * radius *
					m_options.extent;
		}
		const auto velocity =
			m_options.velocity +
			Vec2(unit(m_random), unit(m_random)) * m_options.velocity_spread;
		m_particles.push_back(
			{Math::transform_point(transform, point),
			 Math::transform_direction(transform, velocity),
			 Math::transform_direction(transform, m_options.acceleration), 0,
			 m_options.lifetime, m_options.scale, m_options.rotation,
			 m_options.angular_velocity, world});
	}
}

void Particles2D::clear() {
	m_particles.clear();
	m_emission = 0;
}

void Particles2D::on_update(float delta) {
	m_particles.erase(
		std::remove_if(m_particles.begin(), m_particles.end(),
					   [&](Particle &particle) {
						   particle.age += delta;
						   if (particle.age >= particle.lifetime)
							   return true;
						   particle.position +=
							   (particle.velocity +
								particle.acceleration * (.5f * delta)) *
							   delta;
						   particle.velocity += particle.acceleration * delta;
						   particle.rotation += particle.spin * delta;
						   return false;
					   }),
		m_particles.end());
	m_emission += double(delta) * m_options.rate;
	const double whole = std::floor(m_emission);
	m_emission -= whole;
	burst(
		static_cast<std::size_t>(std::min(whole, double(m_options.capacity))));
}

void Particles2D::on_draw(RenderContext2D &context) {
	const auto &image = m_options.image;
	for (const auto &particle: m_particles) {
		auto transform = Math::affine(particle.position,
									  Vec2(image.width(), image.height()) * .5f,
									  Vec2(particle.scale), particle.rotation);
		if (particle.world)
			context.world_texture(image, transform, m_options.color);
		else
			context.texture(image, transform, m_options.color);
	}
}

NineSlice2D::NineSlice2D(TextureRegion image) :
	m_image(std::move(image)), m_size(m_image.width(), m_image.height()) {
}

void NineSlice2D::set_size(Vec2 size) {
	m_size = Vec2(positive(size.x), positive(size.y));
	invalidate_bounds();
}
void NineSlice2D::set_borders(float left, float top, float right,
							  float bottom) {
	m_borders =
		Vec4(positive(left), positive(top), positive(right), positive(bottom));
}
std::optional<Rectf> NineSlice2D::local_bounds() const {
	return Rectf(0, 0, m_size.x, m_size.y);
}

void NineSlice2D::on_draw(RenderContext2D &context) {
	if (!m_image.texture || m_image.width() <= 0 || m_image.height() <= 0)
		return;
	const auto edges = [](float size, float start, float end) {
		const float sum	   = start + end;
		const float factor = sum > size ? size / sum : 1;
		return std::array<float, 4>{0, start * factor, size - end * factor,
									size};
	};
	const auto sx = edges(m_image.width(), m_borders.x, m_borders.z);
	const auto sy = edges(m_image.height(), m_borders.y, m_borders.w);
	const auto dx = edges(m_size.x, sx[1], sx[3] - sx[2]);
	const auto dy = edges(m_size.y, sy[1], sy[3] - sy[2]);
	for (int row = 0; row < 3; ++row) {
		for (int column = 0; column < 3; ++column) {
			const float w		 = sx[column + 1] - sx[column],
						h		 = sy[row + 1] - sy[row];
			const float target_w = dx[column + 1] - dx[column],
						target_h = dy[row + 1] - dy[row];
			if (w <= 0 || h <= 0 || target_w <= 0 || target_h <= 0)
				continue;
			const bool	tile_x	 = m_mode == Mode::tile && column == 1;
			const bool	tile_y	 = m_mode == Mode::tile && row == 1;
			const float stride_x = tile_x ? std::max(w, 1.f) : target_w;
			const float stride_y = tile_y ? std::max(h, 1.f) : target_h;
			for (float y = 0; y < target_h; y += stride_y) {
				for (float x = 0; x < target_w; x += stride_x) {
					const Rectf area(sx[column], sy[row],
									 tile_x ? std::min(w, target_w - x) : w,
									 tile_y ? std::min(h, target_h - y) : h);
					auto		image = m_image.crop(area);
					const Vec2	scale(tile_x ? stride_x / w : target_w / w,
									  tile_y ? stride_y / h : target_h / h);
					const auto	matrix =
						Math::translation(Vec2(dx[column] + x, dy[row] + y)) *
						Math::scaling(scale);
					context.texture(image, matrix, Color::white);
				}
			}
		}
	}
}
