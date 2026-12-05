#include <blah_scene2d_render.h>

#include <blah_batch.h>

#include <stdexcept>
#include <tuple>

using namespace Blah;

namespace {
	bool finite(const Mat3 &matrix) {
		for (int col = 0; col < 3; ++col)
			for (int row = 0; row < 3; ++row)
				if (!std::isfinite(matrix[col][row]))
					return false;
		return true;
	}

	bool valid_viewport(Rectf viewport) {
		return viewport.w > 0 && viewport.h > 0 && std::isfinite(viewport.x) &&
			   std::isfinite(viewport.y) &&
			   std::isfinite(viewport.x + viewport.w) &&
			   std::isfinite(viewport.y + viewport.h);
	}

	Rectf sprite_bounds(const Subtexture &image) {
		return Rectf(-image.frame.x, -image.frame.y, image.source.w,
					 image.source.h);
	}
} // namespace

std::optional<View2D> Blah::scene_view(Scene2D &scene, Node2D node,
									   Rectf viewport, bool pixel_snap) {
	const auto *camera = scene.component<Camera2D>(node);
	if (!camera || !valid_viewport(viewport) || !scene.enabled(node) ||
		!scene.visible(node) || !(camera->size.x > 0 && camera->size.y > 0) ||
		!std::isfinite(camera->size.x) || !std::isfinite(camera->size.y))
		return {};
	const auto inverse = scene.inverse_world_matrix(node);
	if (!inverse)
		return {};

	const Vec2 size(viewport.w, viewport.h);
	const Vec2 center	 = Vec2(viewport.x, viewport.y) + size * .5f;
	const Mat3 transform = Math::translation(center) *
						   Math::scaling(size / camera->size) * *inverse;
	if (!finite(transform))
		return {};
	return View2D{transform, viewport, pixel_snap};
}

SpriteClip2D::SpriteClip2D(std::vector<SpriteFrame2D> frames) :
	m_frames(std::move(frames)) {
	m_ends.reserve(m_frames.size());
	double end = 0;
	for (const auto &frame: m_frames) {
		const double next = end + frame.seconds;
		if (!(next > end) || !std::isfinite(next))
			throw std::invalid_argument(
				"SpriteClip2D needs positive finite frame durations");
		m_ends.push_back(next);
		end = next;
	}
}

double SpriteClip2D::duration() const {
	return m_ends.empty() ? 0 : m_ends.back();
}

const Subtexture *SpriteClip2D::sample(double seconds, bool loop) const {
	if (m_frames.empty() || !std::isfinite(seconds))
		return nullptr;
	seconds = std::max(0., seconds);
	if (loop)
		seconds = std::fmod(seconds, duration());
	const auto end = std::upper_bound(m_ends.begin(), m_ends.end(), seconds);
	const auto index =
		std::min<std::size_t>(end - m_ends.begin(), m_frames.size() - 1);
	return &m_frames[index].image;
}

void Blah::advance_animations(Scene2D &scene, double seconds) {
	if (!(seconds > 0) || !std::isfinite(seconds))
		return;
	for (const auto &entry: scene.components<AnimatedSprite2D>()) {
		const auto &animation = entry.value;
		if (!animation.clip || !scene.enabled(entry.node))
			continue;
		const double duration = animation.clip->duration();
		if (duration == 0)
			continue;
		const double time =
			std::isfinite(animation.time) ? std::max(0., animation.time) : 0.;
		auto *state = scene.component<AnimatedSprite2D>(entry.node);
		if (animation.loop) {
			const double start	   = std::fmod(time, duration);
			const double step	   = std::fmod(seconds, duration);
			const double remaining = duration - start;
			state->time = step >= remaining ? step - remaining : start + step;
		} else {
			state->time = std::min(time + seconds, duration);
		}
	}
}

void RenderQueue2D::reserve(std::size_t count) {
	m_items.reserve(count);
	m_keys.reserve(count);
}

void RenderQueue2D::extract(Scene2D &scene, const View2D &view) {
	m_items.clear();
	m_keys.clear();
	m_stats	   = {};
	m_viewport = view.viewport;
	if (!valid_viewport(view.viewport) || !finite(view.world_to_pixels))
		return;

	scene.update();
	const auto viewport = Math::bounds(view.viewport);
	auto	   enqueue	= [&](Node2D node, std::optional<Rectf> bounds,
							  auto &&drawable) {
		++m_stats.candidates;
		if (!scene.visible(node) || !scene.enabled(node))
			return;
		Mat3 matrix = view.world_to_pixels * *scene.world_matrix(node);
		if (view.pixel_snap) {
			matrix[2].x = std::round(matrix[2].x);
			matrix[2].y = std::round(matrix[2].y);
		}
		if (!finite(matrix) ||
			(bounds && !Math::overlaps(viewport, Math::transformed_bounds(
													 *bounds, matrix)))) {
			++m_stats.culled;
			return;
		}
		const auto order = *scene.order(node);
		m_keys.push_back({order, scene.creation_order(node), m_items.size()});
		m_items.push_back({node, order, matrix, drawable()});
	};

	for (const auto &entry: scene.components<Sprite2D>()) {
		if (entry.value.image.texture)
			enqueue(entry.node, sprite_bounds(entry.value.image),
					[&] { return entry.value; });
	}
	for (const auto &entry: scene.components<AnimatedSprite2D>()) {
		const auto &animation = entry.value;
		const auto *image =
			animation.clip
				? animation.clip->sample(animation.time, animation.loop)
				: nullptr;
		if (image && image->texture)
			enqueue(entry.node, sprite_bounds(*image),
					[&] { return Sprite2D{*image, animation.style}; });
	}
	for (const auto &entry: scene.components<Drawable2D>())
		enqueue(entry.node, entry.value.local_bounds,
				[&] { return entry.value; });

	std::sort(
		m_keys.begin(), m_keys.end(), [](const SortKey &a, const SortKey &b) {
			return std::tie(a.order.layer, a.order.order, a.serial, a.index) <
				   std::tie(b.order.layer, b.order.order, b.serial, b.index);
		});
	// Apply cycles of the sorted index permutation without moving drawables
	// during comparisons or allocating a second array of render items.
	for (std::size_t index = 0; index < m_keys.size(); ++index) {
		if (m_keys[index].index == index)
			continue;
		auto saved	 = std::move(m_items[index]);
		auto current = index;
		while (m_keys[current].index != index) {
			const auto source	  = m_keys[current].index;
			m_items[current]	  = std::move(m_items[source]);
			m_keys[current].index = current;
			current				  = source;
		}
		m_items[current]	  = std::move(saved);
		m_keys[current].index = current;
	}
	m_stats.queued = m_items.size();
}

const std::vector<RenderItem2D> &RenderQueue2D::items() const {
	return m_items;
}

RenderStats2D RenderQueue2D::stats() const {
	return m_stats;
}

Rectf RenderQueue2D::viewport() const {
	return m_viewport;
}

void RenderQueue2D::submit(Batch &batch) const {
	if (m_items.empty())
		return;
	const Rectf previous = batch.peek_scissor();
	const Rectf scissor	 = previous.w >= 0 && previous.h >= 0
							   ? previous.overlap_rect(m_viewport)
							   : m_viewport;
	if (scissor.w <= 0 || scissor.h <= 0)
		return;

	batch.push_scissor(scissor);
	const bool integerize	   = batch.integerize;
	batch.integerize		   = false;
	const auto inherited	   = batch.peek_material();
	auto	   active_material = inherited;
	for (const auto &item: m_items) {
		const auto *sprite	 = std::get_if<Sprite2D>(&item.drawable);
		const auto &material = sprite && sprite->style.material
								   ? sprite->style.material
								   : inherited;
		if (material != active_material) {
			if (active_material != inherited)
				batch.pop_material();
			if (material != inherited)
				batch.push_material(material);
			active_material = material;
		}

		batch.push_matrix(item.local_to_pixels, true);
		if (sprite) {
			batch.tex(sprite->image, Vec2f::zero, sprite->style.tint);
		} else {
			const auto &drawable = std::get<Drawable2D>(item.drawable);
			if (drawable.emit)
				drawable.emit(batch, drawable.payload.get());
		}
		batch.pop_matrix();
	}
	if (active_material != inherited)
		batch.pop_material();
	batch.integerize = integerize;
	batch.pop_scissor();
}
