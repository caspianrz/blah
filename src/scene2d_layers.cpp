#include <noon/scene2d_render.h>

#include <algorithm>
#include <cmath>

using namespace Noon;

Layers2D::Layers2D() {
	ensure(0);
}

bool Layers2D::mutable_layers() const {
	return !scene() || scene()->can_edit();
}

bool Layers2D::defer_layer(std::function<void(Layers2D &)> operation) {
	auto *owner = scene();
	if (!owner || owner->m_shutdown)
		return false;
	const auto container = handle();
	owner->defer([container, operation = std::move(operation)](Scene2D &) {
		if (auto *layers = static_cast<Layers2D *>(container.get()))
			operation(*layers);
	});
	return true;
}

Layer2D &Layers2D::ensure(LayerIndex index) {
	auto &layer = m_layers.try_emplace(index).first->second;
	layer.index = index;
	return layer;
}

void Layers2D::attach(Object2D &object, LayerIndex index) {
	auto &layer = ensure(index);
	layer.members.push_back(&object);
	layer.dirty	   = true;
	object.m_layer = index;
}

void Layers2D::detach(Object2D &object) {
	auto &layer = m_layers.at(object.m_layer);
	if (!layer.members.empty() && layer.members.back() == &object) {
		layer.members.pop_back();
	} else {
		auto found =
			std::find(layer.members.begin(), layer.members.end(), &object);
		if (found != layer.members.end())
			layer.members.erase(found);
	}
	layer.dirty	   = true;
	object.m_layer = 0;
}

bool Layers2D::create_layer(LayerIndex index) {
	if (!mutable_layers())
		return defer_layer(
			[=](Layers2D &layers) { layers.create_layer(index); });
	if (has_layer(index))
		return false;
	ensure(index);
	return true;
}

bool Layers2D::remove_layer(LayerIndex index) {
	if (!mutable_layers())
		return defer_layer(
			[=](Layers2D &layers) { layers.remove_layer(index); });
	auto found = m_layers.find(index);
	if (index == 0 || found == m_layers.end() || !found->second.members.empty())
		return false;
	m_layers.erase(found);
	return true;
}

bool Layers2D::clear_layer(LayerIndex index) {
	if (!mutable_layers())
		return defer_layer(
			[=](Layers2D &layers) { layers.clear_layer(index); });
	const auto *value = layer(index);
	if (!value)
		return false;
	bool cleared = true;
	for (const auto &handle: layer_objects(index))
		if (auto *object = handle.get())
			cleared = object->destroy() && cleared;
	return cleared;
}

bool Layers2D::has_layer(LayerIndex index) const {
	return layer(index) != nullptr;
}

const Layer2D *Layers2D::layer(LayerIndex index) const {
	auto found = m_layers.find(index);
	return found == m_layers.end() ? nullptr : &found->second;
}

std::optional<LayerIndex> Layers2D::get_layer(const Object2D &object) const {
	return object.parent() == this && (!scene() || &object != scene()->m_camera)
			   ? std::optional<LayerIndex>(object.m_layer)
			   : std::nullopt;
}

bool Layers2D::set_layer(Object2D &object, LayerIndex index) {
	if (!get_layer(object))
		return false;
	if (!mutable_layers()) {
		const auto target = object.handle();
		return defer_layer([target, index](Layers2D &layers) {
			if (auto *entry = target.get())
				layers.set_layer(*entry, index);
		});
	}
	if (object.m_layer == index)
		return true;
	auto &members = ensure(index).members;
	if (members.size() == members.capacity())
		members.reserve(std::max<std::size_t>(4, members.size() * 2));
	detach(object);
	attach(object, index);
	return true;
}

bool Layers2D::move_layer(LayerIndex source, LayerIndex destination) {
	if (!mutable_layers())
		return defer_layer(
			[=](Layers2D &layers) { layers.move_layer(source, destination); });
	if (!has_layer(source) || has_layer(destination))
		return false;
	auto handle			  = m_layers.extract(source);
	handle.key()		  = destination;
	handle.mapped().index = destination;
	for (auto *object: handle.mapped().members)
		object->m_layer = destination;
	m_layers.insert(std::move(handle));
	if (source == 0)
		ensure(0);
	return true;
}

bool Layers2D::swap_layers(LayerIndex first, LayerIndex second) {
	if (!mutable_layers())
		return defer_layer(
			[=](Layers2D &layers) { layers.swap_layers(first, second); });
	if (!has_layer(first) || !has_layer(second))
		return false;
	auto &a = m_layers.at(first);
	auto &b = m_layers.at(second);
	std::swap(a, b);
	a.index = first;
	b.index = second;
	for (auto *object: a.members)
		object->m_layer = first;
	for (auto *object: b.members)
		object->m_layer = second;
	return true;
}

bool Layers2D::merge_layers(LayerIndex source, LayerIndex destination) {
	if (!mutable_layers())
		return defer_layer([=](Layers2D &layers) {
			layers.merge_layers(source, destination);
		});
	if (source == destination || !has_layer(source))
		return false;
	auto &from = m_layers.at(source);
	auto &into = ensure(destination);
	into.members.insert(into.members.end(), from.members.begin(),
						from.members.end());
	for (auto *object: from.members)
		object->m_layer = destination;
	into.dirty = true;
	if (source != 0)
		m_layers.erase(source);
	else
		from = Layer2D{};
	return true;
}

std::vector<LayerIndex> Layers2D::layer_indices() const {
	std::vector<LayerIndex> result;
	result.reserve(m_layers.size());
	for (const auto &entry: m_layers)
		result.push_back(entry.first);
	return result;
}

std::vector<ObjectHandle2D> Layers2D::layer_objects(LayerIndex index) const {
	std::vector<ObjectHandle2D> result;
	if (const auto *value = layer(index)) {
		result.reserve(value->members.size());
		for (auto *object: value->members)
			result.push_back(object->handle());
	}
	return result;
}

#define NOON_LAYER_PROPERTY(method, field)                                     \
	bool Layers2D::set_layer_##method(LayerIndex index, bool value) {          \
		if (!mutable_layers())                                                 \
			return defer_layer([=](Layers2D &layers) {                         \
				layers.set_layer_##method(index, value);                       \
			});                                                                \
		auto found = m_layers.find(index);                                     \
		if (found == m_layers.end())                                           \
			return false;                                                      \
		found->second.field = value;                                           \
		return true;                                                           \
	}
NOON_LAYER_PROPERTY(visible, visible)
NOON_LAYER_PROPERTY(enabled, enabled)
NOON_LAYER_PROPERTY(interactive, interactive)
#undef NOON_LAYER_PROPERTY

bool Layers2D::set_layer_alpha(LayerIndex index, float value) {
	if (!mutable_layers())
		return defer_layer(
			[=](Layers2D &layers) { layers.set_layer_alpha(index, value); });
	auto found = m_layers.find(index);
	if (found == m_layers.end() || !std::isfinite(value))
		return false;
	found->second.alpha = std::clamp(value, 0.f, 1.f);
	return true;
}

bool Layers2D::set_layer_sort(LayerIndex index, LayerSort sort) {
	if (!mutable_layers())
		return defer_layer(
			[=](Layers2D &layers) { layers.set_layer_sort(index, sort); });
	auto found = m_layers.find(index);
	if (found == m_layers.end() ||
		(sort == LayerSort::custom && !found->second.compare))
		return false;
	found->second.sort	= sort;
	found->second.dirty = true;
	return true;
}

bool Layers2D::set_layer_comparator(
	LayerIndex												index,
	std::function<bool(const Object2D &, const Object2D &)> compare) {
	if (!mutable_layers())
		return defer_layer(
			[index, compare = std::move(compare)](Layers2D &layers) mutable {
				layers.set_layer_comparator(index, std::move(compare));
			});
	auto found = m_layers.find(index);
	if (found == m_layers.end() || !compare)
		return false;
	found->second.compare = std::move(compare);
	return set_layer_sort(index, LayerSort::custom);
}

bool Layers2D::invalidate_layer_sort(LayerIndex index) {
	auto found = m_layers.find(index);
	if (found == m_layers.end())
		return false;
	found->second.dirty = true;
	return true;
}

bool Layers2D::reorder(Object2D &object, const Object2D *reference,
					   bool above) {
	if (!get_layer(object) ||
		(reference && (reference == &object || !get_layer(*reference) ||
					   reference->m_layer != object.m_layer)))
		return false;
	if (!mutable_layers()) {
		const auto target = object.handle();
		const auto anchor = reference ? reference->handle() : ObjectHandle2D{};
		return defer_layer([target, anchor,
							with_reference = reference != nullptr,
							above](Layers2D &layers) {
			if (auto *entry = target.get()) {
				auto *relative = anchor.get();
				if (!with_reference || relative)
					layers.reorder(*entry, relative, above);
			}
		});
	}
	auto &layer	  = m_layers.at(object.m_layer);
	auto &members = layer.members;
	auto  from	  = std::find(members.begin(), members.end(), &object);
	auto  to	  = above ? members.end() : members.begin();
	if (reference) {
		to = std::find(members.begin(), members.end(), reference);
		if (above)
			++to;
	}
	if (from < to)
		std::rotate(from, from + 1, to);
	else if (from > to)
		std::rotate(to, from, from + 1);
	layer.dirty = true;
	return true;
}

bool Layers2D::move_above(Object2D &object, const Object2D &reference) {
	return reorder(object, &reference, true);
}

bool Layers2D::move_below(Object2D &object, const Object2D &reference) {
	return reorder(object, &reference, false);
}

bool Layers2D::move_to_front(Object2D &object) {
	return reorder(object, nullptr, true);
}
bool Layers2D::move_to_back(Object2D &object) {
	return reorder(object, nullptr, false);
}

const std::vector<Object2D *> &Layers2D::ordered(Layer2D &layer) {
	if (layer.sort == LayerSort::insertion)
		return layer.members;
	if (!layer.dirty)
		return layer.ordered;
	if (layer.sort == LayerSort::custom) {
		layer.ordered = layer.members;
		try {
			std::stable_sort(layer.ordered.begin(), layer.ordered.end(),
							 [&](const Object2D *a, const Object2D *b) {
								 return layer.compare(*a, *b);
							 });
		} catch (...) {
			layer.dirty = true;
			throw;
		}
	} else {
		const bool x_axis	  = layer.sort == LayerSort::x_ascending ||
								layer.sort == LayerSort::x_descending;
		const bool descending = layer.sort == LayerSort::x_descending ||
								layer.sort == LayerSort::y_descending;
		auto	  &keys		  = layer.sort_entries;
		keys.clear();
		keys.reserve(layer.members.size());
		for (std::size_t index = 0; index < layer.members.size(); ++index) {
			auto	  *object	= layer.members[index];
			const auto position = object->position();
			keys.push_back({object, x_axis ? position.x : position.y, index});
		}
		std::sort(keys.begin(), keys.end(),
				  [descending](const Layer2D::SortEntry &a,
							   const Layer2D::SortEntry &b) {
					  if (a.coordinate == b.coordinate)
						  return a.insertion_order < b.insertion_order;
					  return descending ? a.coordinate > b.coordinate
										: a.coordinate < b.coordinate;
				  });
		layer.ordered.resize(keys.size());
		for (std::size_t index = 0; index < keys.size(); ++index)
			layer.ordered[index] = keys[index].object;
	}
	layer.dirty = false;
	if (scene())
		++scene()->m_statistics.layer_sorts;
	return layer.ordered;
}
