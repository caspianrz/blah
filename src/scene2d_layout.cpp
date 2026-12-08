#include <noon/geometry.h>
#include <noon/scene2d_layout.h>

using namespace Noon;

namespace {
	float non_negative(float value) {
		return std::isfinite(value) ? std::max(value, 0.f) : 0.f;
	}
} // namespace

void Flow2D::set_layout(Options options) {
	for (int axis = 0; axis < 2; ++axis) {
		options.minimum[axis] = non_negative(options.minimum[axis]);
		options.maximum[axis] = non_negative(options.maximum[axis]);
		if (options.maximum[axis] > 0)
			options.maximum[axis] =
				std::max(options.minimum[axis], options.maximum[axis]);
		options.spacing[axis] = non_negative(options.spacing[axis]);
	}
	for (int side = 0; side < 4; ++side)
		options.padding[side] = non_negative(options.padding[side]);
	m_options = options;
	invalidate_layout();
	invalidate_bounds();
}

void Flow2D::on_update(float) {
	layout();
}

void Flow2D::layout() {
	if (!m_dirty)
		return;
	m_dirty			 = false;
	const int  main	 = m_options.axis == Axis::horizontal ? 0 : 1;
	const int  cross = 1 - main;
	const Vec2 padding(m_options.padding.x, m_options.padding.y);
	const Vec2 all_padding =
		padding + Vec2(m_options.padding.z, m_options.padding.w);
	const float maximum = m_options.maximum[main];
	const float available =
		maximum > 0 ? std::max(0.f, maximum - all_padding[main]) : 0.f;
	struct Item {
		Object2D *object;
		Vec2	  offset;
		Vec2	  size;
		float	  main_at;
	};
	std::vector<Item> items;
	std::size_t		  first = 0;
	float main_used = 0, cross_used = 0, line_width = 0, line_height = 0;
	auto  finish_line = [&] {
		for (; first < items.size(); ++first) {
			const auto &item = items[first];
			const float room = line_height - item.size[cross];
			float alignment = m_options.align == Align::center ? room * .5f : 0;
			if (m_options.align == Align::end)
				alignment = room;
			Vec2 position = padding - item.offset;
			position[main] += item.main_at;
			position[cross] += cross_used + alignment;
			item.object->set_position(position);
		}
		main_used = std::max(main_used, line_width);
		cross_used += line_height + m_options.spacing[cross];
		line_width = line_height = 0;
	};
	for (auto *child = first_child(); child; child = child->next_sibling()) {
		if (auto *flow = dynamic_cast<Flow2D *>(child))
			flow->layout();
		const auto bounds = child->local_bounds();
		if (!bounds)
			continue;
		const auto at_zero =
			Math::translation(-child->position()) * child->local_matrix();
		const auto box	= Math::transformed_bounds(*bounds, at_zero);
		const auto size = box.max - box.min;
		float	   at =
			first < items.size() ? line_width + m_options.spacing[main] : 0;
		if (m_options.wrap && maximum > 0 && first < items.size() &&
			at + size[main] > available) {
			finish_line();
			at = 0;
		}
		items.push_back({child, box.min, size, at});
		line_width	= at + size[main];
		line_height = std::max(line_height, size[cross]);
	}
	if (first < items.size())
		finish_line();
	Vec2 size = all_padding;
	size[main] += main_used;
	size[cross] += std::max(0.f, cross_used - m_options.spacing[cross]);
	size = glm::max(size, m_options.minimum);
	for (int axis = 0; axis < 2; ++axis)
		if (m_options.maximum[axis] > 0)
			size[axis] = std::min(size[axis], m_options.maximum[axis]);
	if (m_size != size) {
		m_size = size;
		invalidate_bounds();
	}
	m_dirty = false;
	if (scene())
		++scene()->m_statistics.layout_updates;
}
