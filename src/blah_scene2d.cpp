#include <blah_scene2d.h>

#include <exception>
#include <atomic>
#include <stdexcept>

using namespace Blah;

namespace {
	std::atomic<u64> next_scene{1};

	bool finite(Vec2 value) {
		return std::isfinite(value.x) && std::isfinite(value.y);
	}

	bool finite(const Transform2D &value) {
		return finite(value.position) && finite(value.pivot) &&
			   finite(value.scale) && std::isfinite(value.rotation);
	}

	std::optional<Transform2D> decompose(const Mat3 &matrix, Vec2 pivot) {
		const glm::dvec2 x{Vec2(matrix[0])}, y{Vec2(matrix[1])};
		const double	 width = glm::length(x), height = glm::length(y);
		constexpr double tolerance = 32 * std::numeric_limits<float>::epsilon();
		if (!std::isfinite(width) || !std::isfinite(height) ||
			std::abs(glm::dot(x, y)) > tolerance * width * height)
			return {};

		Transform2D result;
		result.pivot	= pivot;
		result.position = Math::transform_point(matrix, pivot);
		if (width != 0) {
			result.rotation	  = float(std::atan2(x.y, x.x));
			const double sign = x.x * y.y - x.y * y.x < 0 ? -1 : 1;
			result.scale	  = Vec2(float(width), float(sign * height));
		} else {
			result.rotation = height == 0 ? 0.f : float(std::atan2(-y.x, y.y));
			result.scale	= Vec2(0, float(height));
		}
		return finite(result) ? std::optional<Transform2D>(result)
							  : std::nullopt;
	}
} // namespace

Scene2D::Scene2D() : m_id(next_scene.fetch_add(1, std::memory_order_relaxed)) {
	if (m_id == 0)
		std::terminate();
}

std::size_t Scene2D::next_capacity(std::size_t capacity, std::size_t required) {
	return required > capacity ? std::max(required, capacity + capacity / 2)
							   : capacity;
}

void Scene2D::reserve(std::size_t count) {
	if (count > none)
		throw std::length_error("Scene2D node capacity");
	m_slots.reserve(count);
	m_data.reserve(count);
	m_names.reserve(count);
	m_pending.reserve(count);
	m_path.reserve(count);
}

bool Scene2D::reserve_create(std::size_t count) {
	const auto reusable = std::min(count, m_free_count);
	if (count > none - m_data.size() ||
		count - reusable > none - m_slots.size())
		return false;
	const auto total = m_data.size() + count;
	m_slots.reserve(
		next_capacity(m_slots.capacity(), m_slots.size() + count - reusable));
	m_data.reserve(next_capacity(m_data.capacity(), total));
	m_names.reserve(next_capacity(m_names.capacity(), total));
	m_pending.reserve(next_capacity(m_pending.capacity(), total));
	return true;
}

Node2D Scene2D::create_node(std::string name, Node2D parent) {
	if ((parent != Node2D{} && !contains(parent)) || !reserve_create(1))
		return {};
	return create(std::move(name), parent ? parent.slot : none);
}

bool Scene2D::create_nodes(std::size_t count, std::vector<Node2D> &out,
						   Node2D parent) {
	if ((parent != Node2D{} && !contains(parent)) ||
		count > out.max_size() - out.size() || !reserve_create(count))
		return false;
	out.reserve(next_capacity(out.capacity(), out.size() + count));
	for (std::size_t i = 0; i < count; ++i)
		out.push_back(create({}, parent ? parent.slot : none));
	return true;
}

Node2D Scene2D::create(std::string name, u32 parent) {
	u32 slot = m_free;
	if (slot == none) {
		slot = static_cast<u32>(m_slots.size());
		m_slots.emplace_back();
	} else {
		m_free = m_slots[slot].next;
		--m_free_count;
	}
	m_slots[slot].index = static_cast<u32>(m_data.size());
	m_data.emplace_back();
	m_names.push_back(std::move(name));
	auto &node	= m_data.back();
	node.slot	= slot;
	node.serial = ++m_serial;
	link(slot, parent);
	enqueue(node, world_dirty | state_dirty);
	return handle(slot);
}

Node2D Scene2D::handle(u32 slot) const {
	return slot == none ? Node2D{}
						: Node2D{m_id, slot, m_slots[slot].generation};
}

bool Scene2D::contains(Node2D node) const {
	return node.scene == m_id && node.slot < m_slots.size() &&
		   m_slots[node.slot].index != none &&
		   m_slots[node.slot].generation == node.generation;
}

void Scene2D::link(u32 slot, u32 parent) {
	auto &node	  = m_slots[slot];
	auto &first	  = parent == none ? m_root : m_slots[parent].first;
	auto &last	  = parent == none ? m_last_root : m_slots[parent].last;
	node.parent	  = parent;
	node.next	  = none;
	node.previous = last;
	if (last == none)
		first = slot;
	else
		m_slots[last].next = slot;
	last = slot;
}

void Scene2D::unlink(u32 slot) {
	const auto &node = m_slots[slot];
	if (node.previous != none)
		m_slots[node.previous].next = node.next;
	else if (node.parent == none)
		m_root = node.next;
	else
		m_slots[node.parent].first = node.next;
	if (node.next != none)
		m_slots[node.next].previous = node.previous;
	else if (node.parent == none)
		m_last_root = node.previous;
	else
		m_slots[node.parent].last = node.previous;
}

void Scene2D::erase_leaf(u32 slot) {
	unlink(slot);
	auto &entry = m_slots[slot];
	for (auto &pool: m_components)
		pool.second->erase(slot);
	auto &node = data(slot);
	if (node.dirty)
		dequeue(node);
	if (entry.index != m_data.size() - 1) {
		node					 = m_data.back();
		m_names[entry.index]	 = std::move(m_names.back());
		m_slots[node.slot].index = entry.index;
	}
	m_data.pop_back();
	m_names.pop_back();
	entry.index = none;
	if (entry.generation != std::numeric_limits<u32>::max()) {
		++entry.generation;
		entry.next = m_free;
		m_free	   = slot;
		++m_free_count;
	}
}

bool Scene2D::destroy_node(Node2D node, Destroy2D policy) {
	if (!contains(node))
		return false;
	const u32 root = node.slot;
	if (policy != Destroy2D::subtree) {
		const u32 parent =
			policy == Destroy2D::promote_children ? m_slots[root].parent : none;
		while (m_slots[root].first != none) {
			const u32 child = m_slots[root].first;
			unlink(child);
			link(child, parent);
			mark(child, world_dirty | state_dirty);
		}
		erase_leaf(root);
		return true;
	}

	// Remove leaves bottom-up. The parent links double as the traversal stack.
	u32 current = root;
	while (current != root || m_slots[root].first != none) {
		if (m_slots[current].first != none) {
			current = m_slots[current].first;
		} else {
			const u32 parent = m_slots[current].parent;
			erase_leaf(current);
			current = parent;
		}
	}
	erase_leaf(root);
	return true;
}

std::size_t Scene2D::destroy_nodes(const std::vector<Node2D> &nodes,
								   Destroy2D				  policy) {
	std::size_t destroyed = 0;
	for (Node2D node: nodes) {
		const auto before = m_data.size();
		destroy_node(node, policy);
		destroyed += before - m_data.size();
	}
	return destroyed;
}

std::string_view Scene2D::name(Node2D node) const {
	return contains(node) ? std::string_view(m_names[m_slots[node.slot].index])
						  : std::string_view{};
}

bool Scene2D::set_name(Node2D node, std::string name) {
	if (!contains(node))
		return false;
	m_names[m_slots[node.slot].index] = std::move(name);
	return true;
}

Node2D Scene2D::find(std::string_view value) const {
	for (auto node = first_root(); node; node = next_node(node))
		if (name(node) == value)
			return node;
	return {};
}

Node2D Scene2D::parent(Node2D node) const {
	return contains(node) ? handle(m_slots[node.slot].parent) : Node2D{};
}

Node2D Scene2D::first_root() const {
	return handle(m_root);
}

Node2D Scene2D::first_child(Node2D node) const {
	return contains(node) ? handle(m_slots[node.slot].first) : Node2D{};
}

Node2D Scene2D::next_sibling(Node2D node) const {
	return contains(node) ? handle(m_slots[node.slot].next) : Node2D{};
}

Node2D Scene2D::next_node(Node2D node) const {
	if (!contains(node))
		return {};
	if (m_slots[node.slot].first != none)
		return handle(m_slots[node.slot].first);
	u32 slot = node.slot;
	while (slot != none && m_slots[slot].next == none)
		slot = m_slots[slot].parent;
	return slot == none ? Node2D{} : handle(m_slots[slot].next);
}

bool Scene2D::reparent(Node2D node, Node2D parent, Reparent2D mode) {
	if (!contains(node) || (parent != Node2D{} && !contains(parent)))
		return false;
	const u32 target = parent ? parent.slot : none;
	if (m_slots[node.slot].parent == target)
		return true;
	for (u32 ancestor = target; ancestor != none;
		 ancestor	  = m_slots[ancestor].parent)
		if (ancestor == node.slot)
			return false;

	std::optional<Transform2D> replacement;
	if (mode == Reparent2D::keep_world) {
		Mat3 local = *world_matrix(node);
		if (parent) {
			const auto inverse = inverse_world_matrix(parent);
			if (!inverse)
				return false;
			local = *inverse * local;
		}
		replacement = decompose(local, data(node.slot).transform.pivot);
		if (!replacement)
			return false;
	}
	unlink(node.slot);
	link(node.slot, target);
	mark(node.slot, world_dirty | state_dirty);
	if (replacement) {
		auto &entry		= data(node.slot);
		entry.transform = *replacement;
		entry.dirty |= local_dirty;
	}
	return true;
}

bool Scene2D::set_transform(Node2D node, const Transform2D &value) {
	if (!contains(node) || !finite(value))
		return false;
	auto	   &entry = data(node.slot);
	const auto &old	  = entry.transform;
	if (old.position == value.position && old.rotation == value.rotation &&
		old.scale == value.scale && old.pivot == value.pivot)
		return true;
	entry.transform = value;
	mark(node.slot, world_dirty);
	entry.dirty |= local_dirty;
	return true;
}

std::optional<Transform2D> Scene2D::transform(Node2D node) const {
	if (!contains(node))
		return {};
	return data(node.slot).transform;
}

std::optional<Mat3> Scene2D::local_matrix(Node2D node) {
	if (!contains(node))
		return {};
	resolve(node.slot);
	return data(node.slot).local;
}

std::optional<Mat3> Scene2D::world_matrix(Node2D node) {
	if (!contains(node))
		return {};
	resolve(node.slot);
	return data(node.slot).world;
}

std::optional<Mat3> Scene2D::inverse_world_matrix(Node2D node) {
	const auto matrix = world_matrix(node);
	if (!matrix || data(node.slot).world_singular)
		return {};
	return Math::try_inverse(*matrix);
}

std::optional<Vec2> Scene2D::local_to_world(Node2D node, Vec2 point) {
	const auto matrix = world_matrix(node);
	if (!matrix)
		return {};
	return Math::transform_point(*matrix, point);
}

std::optional<Vec2> Scene2D::world_to_local(Node2D node, Vec2 point) {
	const auto inverse = inverse_world_matrix(node);
	if (!inverse)
		return {};
	return Math::transform_point(*inverse, point);
}

bool Scene2D::set_visible(Node2D node, bool visible) {
	if (!contains(node))
		return false;
	auto &entry = data(node.slot);
	if (entry.visible != visible) {
		entry.visible = visible;
		mark(node.slot, state_dirty);
	}
	return true;
}

bool Scene2D::set_enabled(Node2D node, bool enabled) {
	if (!contains(node))
		return false;
	auto &entry = data(node.slot);
	if (entry.enabled != enabled) {
		entry.enabled = enabled;
		mark(node.slot, state_dirty);
	}
	return true;
}

bool Scene2D::visible(Node2D node, bool inherited) {
	if (!contains(node))
		return false;
	if (inherited)
		resolve(node.slot);
	return inherited ? data(node.slot).world_visible : data(node.slot).visible;
}

bool Scene2D::enabled(Node2D node, bool inherited) {
	if (!contains(node))
		return false;
	if (inherited)
		resolve(node.slot);
	return inherited ? data(node.slot).world_enabled : data(node.slot).enabled;
}

bool Scene2D::set_order(Node2D node, NodeOrder2D order) {
	if (!contains(node))
		return false;
	data(node.slot).order = order;
	return true;
}

std::optional<NodeOrder2D> Scene2D::order(Node2D node) const {
	if (!contains(node))
		return {};
	return data(node.slot).order;
}

u64 Scene2D::creation_order(Node2D node) const {
	return contains(node) ? data(node.slot).serial : 0;
}

void Scene2D::enqueue(Data &node, unsigned flags) {
	if (!node.dirty) {
		node.pending_index = static_cast<u32>(m_pending.size());
		m_pending.push_back(node.slot);
	}
	node.dirty |= flags;
}

void Scene2D::dequeue(Data &node) {
	const u32 index			 = node.pending_index;
	const u32 last			 = m_pending.back();
	m_pending[index]		 = last;
	data(last).pending_index = index;
	m_pending.pop_back();
	node.pending_index = none;
	node.dirty		   = 0;
}

void Scene2D::mark(u32 root, unsigned flags) {
	u32 slot = root;
	for (;;) {
		++m_stats.dirty_traversal_visits;
		auto &node = data(slot);
		// If these bits are already set here, every descendant has them too.
		if ((node.dirty & flags) != flags) {
			enqueue(node, flags);
			if (m_slots[slot].first != none) {
				slot = m_slots[slot].first;
				continue;
			}
		}
		while (slot != root && m_slots[slot].next == none)
			slot = m_slots[slot].parent;
		if (slot == root)
			return;
		slot = m_slots[slot].next;
	}
}

void Scene2D::resolve(u32 slot) {
	if (!data(slot).dirty)
		return;
	m_path.clear();
	for (; slot != none && data(slot).dirty; slot = m_slots[slot].parent)
		m_path.push_back(slot);
	while (!m_path.empty()) {
		recompute(m_path.back());
		m_path.pop_back();
	}
}

void Scene2D::recompute(u32 slot) {
	auto	   &node	  = data(slot);
	const auto	parent	  = m_slots[slot].parent;
	const auto *inherited = parent == none ? nullptr : &data(parent);
	if (node.dirty & local_dirty) {
		const auto &t = node.transform;
		node.local	  = Math::affine(t.position, t.pivot, t.scale, t.rotation);
	}
	if (node.dirty & world_dirty) {
		node.world = inherited ? inherited->world * node.local : node.local;
		node.world_singular = node.transform.scale.x == 0 ||
							  node.transform.scale.y == 0 ||
							  (inherited && inherited->world_singular);
		++m_stats.transform_updates;
	}
	if (node.dirty & state_dirty) {
		node.world_visible =
			node.visible && (!inherited || inherited->world_visible);
		node.world_enabled =
			node.enabled && (!inherited || inherited->world_enabled);
	}
	++m_stats.dirty_traversal_visits;
	dequeue(node);
}

void Scene2D::update() {
	while (!m_pending.empty())
		resolve(m_pending.back());
}

SceneStats2D Scene2D::stats() const {
	auto result		   = m_stats;
	result.node_count  = m_data.size();
	result.dirty_nodes = m_pending.size();
	return result;
}
