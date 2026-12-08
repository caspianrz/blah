#include "internal/blah_internal.h"
#include "scene2d/polygon.h"
#include <blah_app.h>
#include <blah_batch.h>
#include <blah_geometry.h>
#include <blah_scene2d_render.h>

#include <stdexcept>

#ifdef BLAH_TEXTURE_ATLASES
#include <blah_sprite_asset.h>
#endif

using namespace Blah;

namespace {
	bool finite(Vec2 value) {
		return std::isfinite(value.x) && std::isfinite(value.y);
	}

	Rectf rect(Math::AABB box) {
		return {box.min.x, box.min.y, box.max.x - box.min.x,
				box.max.y - box.min.y};
	}

	std::optional<Rectf> image_bounds(const TextureRegion &image) {
		if (!image.texture)
			return {};
		return image.drawn_bounds();
	}
} // namespace

TextureRegion TextureRegion::rotated_clockwise(const TextureRef &texture,
											   Rectf source, Rectf frame) {
	TextureRegion result(texture, source, frame);
	result.m_rotated		= true;
	result.draw_coords[1].x = result.draw_coords[2].x = -frame.x + source.h;
	result.draw_coords[2].y = result.draw_coords[3].y = -frame.y + source.w;
	if (texture)
		std::rotate(std::begin(result.tex_coords),
					std::begin(result.tex_coords) + 1,
					std::end(result.tex_coords));
	return result;
}

Rectf TextureRegion::drawn_bounds() const {
	return {-frame.x, -frame.y, m_rotated ? source.h : source.w,
			m_rotated ? source.w : source.h};
}

TextureRegion TextureRegion::crop(const Rectf &clip) const {
	TextureRegion result;
	if (m_rotated) {
		const auto	clipped = drawn_bounds().overlap_rect(clip);
		const float x = clipped.x + frame.x, y = clipped.y + frame.y;
		const Rectf pixels(source.x + source.w - y - clipped.h, source.y + x,
						   clipped.h, clipped.w);
		const Rectf trimmed(clip.x - clipped.x, clip.y - clipped.y, clip.w,
							clip.h);
		result = rotated_clockwise(texture, pixels, trimmed);
	} else {
		result = Subtexture::crop(clip);
	}
	result.pivot = pivot - Vec2(clip.x, clip.y);
	return result;
}

void Camera2D::set_logical_size(Vec2 size) {
	if (finite(size) && size.x > 0 && size.y > 0)
		m_size = size;
}

void Camera2D::set_zoom(float zoom) {
	if (std::isfinite(zoom) && zoom > 0)
		m_zoom = zoom;
}

void Camera2D::set_anchor(Vec2 anchor) {
	if (finite(anchor))
		m_anchor = anchor;
}

void Camera2D::set_camera_bounds(std::optional<Rectf> bounds) {
	if (!bounds) {
		m_camera_bounds.reset();
		return;
	}
	const Vec2 min(bounds->x, bounds->y);
	const Vec2 max = min + Vec2(bounds->w, bounds->h);
	if (finite(min) && finite(max) && bounds->w >= 0 && bounds->h >= 0)
		m_camera_bounds = bounds;
}

std::optional<Vec2> Camera2D::screen_to_world(Vec2 screen) const {
	const auto buffer = App::is_running() ? App::backbuffer() : TargetRef{};
	return screen_to_world(
		screen, buffer ? Vec2(buffer->width(), buffer->height()) : m_size);
}

std::optional<Vec2> Camera2D::world_to_screen(Vec2 world) const {
	const auto buffer = App::is_running() ? App::backbuffer() : TargetRef{};
	return world_to_screen(
		world, buffer ? Vec2(buffer->width(), buffer->height()) : m_size);
}

std::optional<View2D> Camera2D::view(Vec2 target_size) const {
	if (!finite(target_size) || target_size.x <= 0 || target_size.y <= 0 ||
		!visible() || !enabled())
		return {};
	const Rectf target(0, 0, target_size.x, target_size.y);
	const auto	viewport = m_viewport.value_or(target);
	const Vec2	size(viewport.w, viewport.h);
	const Vec2	top_left(viewport.x, viewport.y);
	if (!finite(size) || !finite(top_left) || !finite(size + top_left) ||
		size.x <= 0 || size.y <= 0)
		return {};
	auto camera = world_matrix();
	if (m_camera_bounds) {
		const auto bounds = Math::bounds(*m_camera_bounds);
		const auto anchor = glm::clamp(Vec2(camera[2]), bounds.min, bounds.max);
		camera[2]		  = {anchor.x, anchor.y, 1};
	}
	const auto inverse = Math::try_inverse(camera);
	if (!inverse)
		return {};
	Vec2 scale = size / m_size;
	if (m_policy != ViewportPolicy2D::stretch) {
		float uniform = m_policy == ViewportPolicy2D::fill
							? std::max(scale.x, scale.y)
							: std::min(scale.x, scale.y);
		if (m_policy == ViewportPolicy2D::integer_scale && uniform >= 1)
			uniform = std::floor(uniform);
		scale = Vec2(uniform);
	}
	const Vec2	content = m_size * scale;
	const Vec2	offset	= top_left + (size - content) * .5f;
	const Rectf clip	= Rectf(offset.x, offset.y, content.x, content.y)
							  .overlap_rect(viewport)
							  .overlap_rect(target);
	if (clip.w <= 0 || clip.h <= 0)
		return {};
	const Mat3 transform = Math::translation(offset + content * m_anchor) *
						   Math::scaling(m_zoom * scale) * *inverse;
	return View2D{transform, clip,
				  m_snap || m_policy == ViewportPolicy2D::integer_scale};
}

std::optional<Vec2> Camera2D::screen_to_world(Vec2 screen,
											  Vec2 target_size) const {
	if (const auto camera_view = view(target_size))
		if (Math::contains(camera_view->viewport, screen))
			if (const auto inverse =
					Math::try_inverse(camera_view->world_to_pixels))
				return Math::transform_point(*inverse, screen);
	return {};
}

std::optional<Vec2> Camera2D::world_to_screen(Vec2 world,
											  Vec2 target_size) const {
	if (const auto camera_view = view(target_size))
		return Math::transform_point(camera_view->world_to_pixels, world);
	return {};
}

std::optional<Rectf> Camera2D::visible_world_bounds(Vec2 target_size) const {
	if (const auto camera_view = view(target_size))
		if (const auto inverse =
				Math::try_inverse(camera_view->world_to_pixels))
			return rect(
				Math::transformed_bounds(camera_view->viewport, *inverse));
	return {};
}

Color RenderContext2D::tint(Color color) const {
	const float alpha = color.a * m_tint.a * m_opacity / 255;
	const float rgb	  = m_premultiply ? alpha / (255 * 255) : 1.f / 255;
	return Color(color.r * m_tint.r * rgb, color.g * m_tint.g * rgb,
				 color.b * m_tint.b * rgb, alpha);
}

void RenderContext2D::texture(const TextureRegion &image, Vec2 position,
							  Color color) {
	if (image.texture && image.source.w > 0 && image.source.h > 0)
		m_batch.tex(image, position, tint(color));
}

void RenderContext2D::texture(const TextureRef &image, Vec2 position,
							  Color color) {
	if (image)
		m_batch.tex(image, position, tint(color));
}

void RenderContext2D::texture(const TextureRegion &image, const Mat3 &local,
							  Color color) {
	if (!image.texture)
		return;
	m_batch.push_matrix(local);
	texture(image, Vec2(0), color);
	m_batch.pop_matrix();
}

void RenderContext2D::rect(Rectf bounds, Color color) {
	m_batch.rect(bounds, tint(color));
}
void RenderContext2D::circle(Vec2 center, float radius, Color color,
							 int steps) {
	if (radius > 0 && steps >= 3)
		m_batch.circle(center, radius, steps, tint(color));
}

void RenderContext2D::ellipse(Vec2 center, Vec2 radii, Color color, int steps) {
	if (radii.x <= 0 || radii.y <= 0 || steps < 3)
		return;
	m_batch.push_matrix(Math::translation(center) * Math::scaling(radii));
	circle(Vec2(0), 1, color, steps);
	m_batch.pop_matrix();
}

void RenderContext2D::line(Vec2 from, Vec2 to, Color color, float thickness) {
	if (thickness > 0 && from != to)
		m_batch.line(from, to, thickness, tint(color));
}

void RenderContext2D::polyline(const std::vector<Vec2> &points, Color color,
							   float thickness) {
	for (std::size_t index = 1; index < points.size(); ++index)
		line(points[index - 1], points[index], color, thickness);
}

void RenderContext2D::triangle(Vec2 a, Vec2 b, Vec2 c, Color color) {
	m_batch.tri(a, b, c, tint(color));
}
void RenderContext2D::quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, Color color) {
	m_batch.quad(a, b, c, d, tint(color));
}

bool RenderContext2D::polygon(const std::vector<Vec2> &points, Color color) {
	std::vector<Internal::Triangle2D> triangles;
	if (!Internal::triangulate_polygon(points, triangles))
		return false;
	const auto tinted = tint(color);
	for (const auto &entry: triangles)
		m_batch.tri(entry[0], entry[1], entry[2], tinted);
	return true;
}

bool RenderContext2D::mesh(const std::vector<Vec2> &vertices,
						   const std::vector<u32> &indices, Color color) {
	if (indices.size() % 3 ||
		std::any_of(indices.begin(), indices.end(),
					[&](u32 index) { return index >= vertices.size(); }))
		return false;
	for (std::size_t index = 0; index < indices.size(); index += 3)
		triangle(vertices[indices[index]], vertices[indices[index + 1]],
				 vertices[indices[index + 2]], color);
	return true;
}

void RenderContext2D::text(const SpriteFont &font, const String &value,
						   Vec2 position, Color color) {
	m_batch.str(font, value, position, tint(color));
}

std::optional<Rectf> Sprite2D::local_bounds() const {
	auto bounds = image_bounds(m_image);
	if (bounds && m_flip_x)
		bounds->x = m_image.width() - bounds->x - bounds->w;
	if (bounds && m_flip_y)
		bounds->y = m_image.height() - bounds->y - bounds->h;
	return bounds;
}

void Sprite2D::on_draw(RenderContext2D &context) {
	if (!m_image.texture)
		return;
	Internal::record_sprite();
	if (!m_flip_x && !m_flip_y) {
		context.texture(m_image);
		return;
	}
	const Vec2 offset(m_flip_x ? m_image.width() : 0,
					  m_flip_y ? m_image.height() : 0);
	const Vec2 scale(m_flip_x ? -1 : 1, m_flip_y ? -1 : 1);
	context.texture(m_image, Math::translation(offset) * Math::scaling(scale),
					Color::white);
}

AnimationClip2D::AnimationClip2D(std::vector<SpriteFrame2D> frames) :
	m_frames(std::move(frames)) {
	m_ends.reserve(m_frames.size());
	double end = 0;
	for (const auto &frame: m_frames) {
		const double next = end + frame.seconds;
		if (!(next > end) || !std::isfinite(next))
			throw std::invalid_argument(
				"AnimationClip2D needs positive finite frame durations");
		m_ends.push_back(next);
		end = next;
	}
}

double AnimationClip2D::duration() const {
	return m_ends.empty() ? 0 : m_ends.back();
}

const TextureRegion *AnimationClip2D::sample(double seconds, bool loop) const {
	if (m_frames.empty() || !std::isfinite(seconds))
		return nullptr;
	seconds = std::max(0., seconds);
	if (loop) {
		seconds = std::fmod(seconds, duration());
		if (seconds < 0)
			seconds += duration();
	}
	return &m_frames[frame_at(seconds)].image;
}

std::size_t AnimationClip2D::frame_at(double time) const {
	if (m_frames.empty())
		return 0;
	const auto end = std::upper_bound(m_ends.begin(), m_ends.end(), time);
	return std::min<std::size_t>(end - m_ends.begin(), m_frames.size() - 1);
}

#ifdef BLAH_TEXTURE_ATLASES
std::shared_ptr<const AnimationClip2D>
AnimationClip2D::from_aseprite(SpriteAsset &asset, std::string_view name) {
	const auto &asset_data = asset.metadata();
	int			first = 0, last = asset_data.frames.size() - 1;
	auto		direction = Aseprite::LoopDirections::Forward;
	if (!name.empty()) {
		const auto found = std::find_if(
			asset_data.tags.begin(), asset_data.tags.end(),
			[&](const Aseprite::Tag &tag) { return name == tag.name.cstr(); });
		if (found == asset_data.tags.end())
			return {};
		first	  = found->from;
		last	  = found->to;
		direction = found->loops;
	}
	if (first < 0 || last < first || last >= asset_data.frames.size())
		return {};
	std::vector<SpriteFrame2D> frames;
	const auto				   append = [&](int index) {
		const auto &frame = asset_data.frames[index];
		frames.push_back(
			{asset.subtexture(index), std::max(frame.duration, 1) / 1000., {}});
	};
	const bool reverse = direction == Aseprite::LoopDirections::Reverse ||
						 direction == Aseprite::LoopDirections::PingPongReverse;
	const bool pingpong =
		direction == Aseprite::LoopDirections::PingPong ||
		direction == Aseprite::LoopDirections::PingPongReverse;
	if (reverse) {
		for (int index = last; index >= first; --index)
			append(index);
		if (pingpong)
			for (int index = first + 1; index < last; ++index)
				append(index);
	} else {
		for (int index = first; index <= last; ++index)
			append(index);
		if (pingpong)
			for (int index = last - 1; index > first; --index)
				append(index);
	}
	return std::make_shared<AnimationClip2D>(std::move(frames));
}
#endif

bool AnimatedSprite2D::add_animation(
	std::string name, std::shared_ptr<const AnimationClip2D> clip) {
	return clip && clip->duration() > 0 &&
		   m_clips.emplace(std::move(name), std::move(clip)).second;
}

bool AnimatedSprite2D::play(std::string_view name) {
	auto found = m_clips.find(std::string(name));
	if (found == m_clips.end())
		return false;
	++m_playback_serial;
	m_clip	  = found->second;
	m_time	  = m_speed < 0 ? m_clip->duration() : 0;
	m_playing = true;
	invalidate_bounds();
	m_paused = false;
	return true;
}

void AnimatedSprite2D::set_speed(double speed) {
	if (std::isfinite(speed))
		m_speed = speed;
}

void AnimatedSprite2D::stop() {
	++m_playback_serial;
	invalidate_bounds();
	m_playing = false;
	m_time	  = m_clip && m_speed < 0 ? m_clip->duration() : 0;
}

void AnimatedSprite2D::seek(double seconds) {
	if (m_clip && std::isfinite(seconds)) {
		++m_playback_serial;
		m_time = std::clamp(seconds, 0., m_clip->duration());
		invalidate_bounds();
	}
}

void AnimatedSprite2D::advance_events(double step) {
	auto callback = m_frame;
	if (!callback)
		return;
	const auto	  serial	= m_playback_serial;
	const auto	  clip		= m_clip;
	double		  remaining = std::abs(step), position = m_time;
	std::size_t	  index = clip->frame_at(position);
	constexpr int limit = 256;
	for (int count = 0; count < limit && remaining > 0; ++count) {
		const double edge = step > 0 ? clip->frame_end(index)
									 : (index ? clip->frame_end(index - 1) : 0);
		const double distance = std::abs(edge - position);
		if (step > 0 ? distance > remaining : distance >= remaining)
			break;
		remaining -= distance;
		position = edge;
		if (step > 0 && index + 1 < clip->frame_count()) {
			++index;
		} else if (step < 0 && index > 0) {
			--index;
		} else if (m_loop) {
			index	 = step > 0 ? 0 : clip->frame_count() - 1;
			position = step > 0 ? 0 : clip->duration();
		} else {
			break;
		}
		callback(index, clip->frame(index).event);
		if (serial != m_playback_serial)
			return;
	}
}

void AnimatedSprite2D::advance(double seconds) {
	const double step = seconds * m_speed;
	if (!m_playing || m_paused || !std::isfinite(step) || step == 0)
		return;
	const auto	 serial	  = m_playback_serial;
	const double duration = m_clip->duration();
	const auto	 frame	  = m_clip->frame_at(m_time);
	advance_events(step);
	if (serial != m_playback_serial)
		return;
	if (m_loop) {
		const double start	  = std::fmod(m_time, duration);
		const double movement = std::fmod(step, duration);
		if (movement > 0 && movement >= duration - start)
			m_time = movement - (duration - start);
		else
			m_time = start + movement;
		if (m_time < 0)
			m_time += duration;
	} else {
		m_time = std::clamp(m_time + step, 0., duration);
	}
	if (frame != m_clip->frame_at(m_time))
		invalidate_bounds();
	if (!m_loop &&
		((step > 0 && m_time >= duration) || (step < 0 && m_time <= 0))) {
		m_playing	  = false;
		auto callback = m_complete;
		if (callback)
			callback();
	}
}

std::optional<Rectf> AnimatedSprite2D::local_bounds() const {
	if (m_clip)
		if (auto *frame = m_clip->sample(m_time, false))
			return image_bounds(*frame);
	return {};
}

void AnimatedSprite2D::on_draw(RenderContext2D &context) {
	if (m_clip)
		if (auto *frame = m_clip->sample(m_time, false);
			frame && frame->texture) {
			Internal::record_sprite();
			context.texture(*frame);
		}
}

void SpriteBatch2D::on_draw(RenderContext2D &context) {
	for (const auto &element: m_elements)
		if (element.visible && element.image.texture) {
			Internal::record_sprite();
			context.texture(element.image,
							Math::affine(element.position, Vec2(0),
										 element.scale, element.rotation),
							element.color);
		}
}

bool RenderContext2D::overlaps_clip(Rectf bounds) const {
	return Math::overlaps(
		Math::bounds(m_clip),
		Math::transformed_bounds(bounds, m_batch.peek_matrix()));
}

void RenderContext2D::world_texture(const TextureRegion &image,
									const Mat3 &world, Color color) {
	auto matrix = m_view * world;
	if (m_snap) {
		matrix[2].x = std::round(matrix[2].x);
		matrix[2].y = std::round(matrix[2].y);
	}
	m_batch.push_matrix(matrix, true);
	texture(image, Vec2(0), color);
	m_batch.pop_matrix();
}
