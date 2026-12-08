#include <noon/scene2d_drawables.h>
#include <noon/scene2d_input.h>
#include <noon/scene2d_layout.h>

#include "scene2d/storage.h"
#include <noon/app.h>
#include <noon/batch.h>
#include <noon/geometry.h>
#include <noon/post_process.h>
#include <noon/scene2d_render.h>
#include <noon/time.h>
#include <chrono>

#include <stdexcept>

using namespace Noon;

namespace {
	template<class F>
	struct ScopeExit {
		F cleanup;
		~ScopeExit() {
			cleanup();
		}
	};
	template<class F>
	ScopeExit(F) -> ScopeExit<F>;

	using Clock = std::chrono::steady_clock;
	double elapsed_ms(Clock::time_point start) {
		return std::chrono::duration<double, std::milli>(Clock::now() - start)
			.count();
	}
} // namespace

class Scene2D::Pass {
  public:
	explicit Pass(Scene2D &scene) : m_scene(scene) {
		++m_scene.m_pass_depth;
	}
	~Pass() {
		--m_scene.m_pass_depth;
	}

  private:
	Scene2D &m_scene;
};

struct Scene2D::DrawFrame {
	Object2D							   *object;
	float									opacity;
	Rectf									previous;
	bool									clipped;
	Layers2D							   *layers;
	std::map<LayerIndex, Layer2D>::iterator layer;
	const std::vector<Object2D *>		   *ordered		  = nullptr;
	std::size_t								index		  = 0;
	Object2D							   *child		  = nullptr;
	float									layer_opacity = 1;
};

struct Object2D::Detached {
	Transform2D transform;
	std::string name;
	bool		visible = true;
	bool		enabled = true;
};

Object2D::Object2D()  = default;
Object2D::~Object2D() = default;

Object2D::Detached &Object2D::initial() {
	if (!m_initial)
		m_initial = std::make_unique<Detached>();
	return *m_initial;
}

Object2D *ObjectHandle2D::get() const {
	auto owner = m_owner.lock();
	return owner && *owner ? (*owner)->resolve(m_slot, m_generation) : nullptr;
}

Scene2D::Scene2D(int width, int height) :
	m_storage(std::make_unique<SceneStorage2D>()),
	m_lifetime(std::make_shared<Scene2D *>(this)),
	m_resolution(std::max(width, 1), std::max(height, 1)) {
	const auto root = m_storage->create_node();
	m_scene			= this;
	m_slot			= root.slot;
	m_generation	= root.generation;
	m_camera		= &create<Camera2D>();
	detach(*m_camera);
	m_camera->set_logical_size(m_resolution);
}

Scene2D::~Scene2D() {
	m_shutdown	= true;
	*m_lifetime = nullptr;
	while (const auto child =
			   m_storage->last_child(m_storage->key(m_slot, m_generation)))
		remove(*resolve(child.slot, child.generation));
}

Object2D *Scene2D::resolve(u32 slot, u32 generation) const {
	if (slot == m_slot && generation == m_generation)
		return const_cast<Scene2D *>(this);
	return m_storage->object(m_storage->key(slot, generation));
}

ObjectHandle2D Object2D::handle() const {
	ObjectHandle2D result;
	if (m_scene) {
		result.m_owner		= m_scene->m_lifetime;
		result.m_slot		= m_slot;
		result.m_generation = m_generation;
	}
	return result;
}

Object2D *Object2D::parent() const {
	if (!m_scene)
		return nullptr;
	auto	  &storage = *m_scene->m_storage;
	const auto node	   = storage.parent(storage.key(m_slot, m_generation));
	return node ? m_scene->resolve(node.slot, node.generation) : nullptr;
}

Object2D *Scene2D::resolve_child(Object2D &object, bool sibling) const {
	const auto key = m_storage->key(object.m_slot, object.m_generation);
	const auto node =
		sibling ? m_storage->next_sibling(key) : m_storage->first_child(key);
	return node ? resolve(node.slot, node.generation) : nullptr;
}

Object2D *Object2D::first_child() const {
	return m_scene
			   ? m_scene->resolve_child(const_cast<Object2D &>(*this), false)
			   : nullptr;
}

Object2D *Object2D::next_sibling() const {
	return m_scene ? m_scene->resolve_child(const_cast<Object2D &>(*this), true)
				   : nullptr;
}

Object2D *Object2D::find_child(std::string_view value) const {
	for (auto *child = first_child(); child; child = child->next_sibling())
		if (child->name() == value)
			return child;
	return nullptr;
}

Object2D *Object2D::next_descendant(const Object2D &within) const {
	if (this == &within)
		return first_child();
	auto *ancestor = parent();
	while (ancestor && ancestor != &within)
		ancestor = ancestor->parent();
	if (!ancestor)
		return nullptr;
	if (auto *child = first_child())
		return child;
	for (auto *current = this; current != &within; current = current->parent())
		if (auto *sibling = current->next_sibling())
			return sibling;
	return nullptr;
}

Object2D *Object2D::find_descendant(std::string_view value) const {
	for (auto *object = first_child(); object;) {
		if (object->name() == value)
			return object;
		if (auto *child = object->first_child()) {
			object = child;
			continue;
		}
		while (object != this && !object->next_sibling())
			object = object->parent();
		object = object == this ? nullptr : object->next_sibling();
	}
	return nullptr;
}

void Object2D::adopt(std::unique_ptr<Object2D> object, LayerIndex layer) {
	if (!m_scene)
		throw std::logic_error("Scene objects require an attached parent");
	m_scene->adopt_child(*this, std::move(object), layer);
}

void Scene2D::adopt_child(Object2D &parent, std::unique_ptr<Object2D> object,
						  LayerIndex layer) {
	if (m_shutdown || m_pass_depth != m_adding_depth || parent.m_destroying ||
		dynamic_cast<Scene2D *>(object.get()))
		throw std::logic_error("Cannot attach object to this scene during "
							   "traversal or attach a scene as a child");
	auto *layers = dynamic_cast<Layers2D *>(&parent);
	if (layers) {
		auto &members = layers->ensure(layer).members;
		if (members.size() == members.capacity())
			members.reserve(std::max<std::size_t>(4, members.size() * 2));
	}
	const auto key = m_storage->create_node(
		{}, m_storage->key(parent.m_slot, parent.m_generation));
	if (!key)
		throw std::length_error("Scene object capacity exceeded");
	auto *child = object.get();
	if (child->m_initial) {
		auto &initial = *child->m_initial;
		m_storage->set_name(key, std::move(initial.name));
		m_storage->set_transform(key, initial.transform);
		m_storage->set_visible(key, initial.visible);
		m_storage->set_enabled(key, initial.enabled);
		child->m_initial.reset();
	}
	child->m_scene		= this;
	child->m_slot		= key.slot;
	child->m_generation = key.generation;
	m_storage->own(key, std::move(object));
	if (layers)
		layers->attach(*child, layer);
	++m_statistics.objects;
	if (dynamic_cast<Flow2D *>(child))
		++m_flow_count;
	parent.invalidate_bounds();
	if (auto *flow = dynamic_cast<Flow2D *>(&parent))
		flow->invalidate_layout();
	try {
		Pass pass(*this);
		++m_adding_depth;
		child->on_added();
		--m_adding_depth;
	} catch (...) {
		--m_adding_depth;
		remove(*child);
		throw;
	}
}

bool Object2D::destroy() {
	if (!m_scene || this == m_scene || this == m_scene->m_camera ||
		m_scene->m_shutdown || m_destroying)
		return false;
	if (m_scene->m_pass_depth) {
		m_scene->m_pending.push_back(handle());
		++m_scene->m_statistics.deferred_destructions;
	} else {
		auto &owner = *m_scene;
		owner.remove(*this);
		owner.drain();
	}
	return true;
}

void Scene2D::remove(Object2D &object) {
	Pass  pass(*this);
	auto *current = &object;
	while (current) {
		current->m_destroying = true;
		if (const auto child = m_storage->last_child(
				m_storage->key(current->m_slot, current->m_generation))) {
			current = resolve(child.slot, child.generation);
			continue;
		}
		auto	  *parent = current->parent();
		const bool done	  = current == &object;
		if (parent) {
			parent->invalidate_bounds();
			if (auto *flow = dynamic_cast<Flow2D *>(parent))
				flow->invalidate_layout();
		}
		current->on_removed();
		current->on_destroy();
		if (dynamic_cast<Flow2D *>(current))
			--m_flow_count;
		if (auto *layers = dynamic_cast<Layers2D *>(parent))
			layers->detach(*current);
		const auto key = m_storage->key(current->m_slot, current->m_generation);
		--m_statistics.objects;
		m_storage->destroy_node(key);
		current = done ? nullptr : parent;
	}
}

void Scene2D::drain() {
	if (m_pass_depth || m_draining)
		return;
	m_draining = true;
	try {
		for (std::size_t index = 0; index < m_pending.size(); ++index) {
			const auto handle = m_pending[index];
			if (auto *object = handle.get())
				remove(*object);
		}
		m_pending.clear();
		const auto count = std::min<std::size_t>(m_deferred.size(), 256);
		for (std::size_t index = 0; index < count; ++index) {
			auto operation = std::move(m_deferred.front());
			m_deferred.pop_front();
			operation(*this);
		}
	} catch (...) {
		m_draining = false;
		throw;
	}
	m_draining = false;
}

void Scene2D::defer(std::function<void(Scene2D &)> operation) {
	if (!m_shutdown && operation)
		m_deferred.push_back(std::move(operation));
}

void Object2D::invalidate_ancestor_bounds() {
	for (auto *object = parent(); object; object = object->parent()) {
		if (object->m_bounds_dirty)
			break;
		object->m_bounds_dirty = true;
	}
}

void Object2D::invalidate_bounds() {
	m_bounds_dirty = true;
	invalidate_ancestor_bounds();
	if (!m_scene || !m_scene->m_flow_count)
		return;
	for (auto *object = parent(); object; object = object->parent())
		if (auto *flow = dynamic_cast<Flow2D *>(object))
			flow->invalidate_layout();
}

bool Object2D::reparent(Object2D &target, Reparent2D mode) {
	if (!m_scene || this == m_scene || this == m_scene->m_camera ||
		m_scene != target.m_scene || m_scene->m_shutdown || m_destroying ||
		target.m_destroying)
		return false;
	for (auto *ancestor = &target; ancestor; ancestor = ancestor->parent())
		if (ancestor == this)
			return false;
	if (m_scene->m_pass_depth) {
		const auto object = handle();
		const auto parent = target.handle();
		m_scene->defer([object, parent, mode](Scene2D &) {
			if (auto *child = object.get())
				if (auto *destination = parent.get())
					child->reparent(*destination, mode);
		});
		return true;
	}
	auto *previous = parent();
	if (previous == &target)
		return true;
	auto *layers = dynamic_cast<Layers2D *>(&target);
	if (layers) {
		auto &members = layers->ensure(0).members;
		if (members.size() == members.capacity())
			members.reserve(std::max<std::size_t>(4, members.size() * 2));
	}
	auto &storage = *m_scene->m_storage;
	invalidate_bounds();
	if (!storage.reparent(storage.key(m_slot, m_generation),
						  storage.key(target.m_slot, target.m_generation),
						  mode))
		return false;
	if (auto *old = dynamic_cast<Layers2D *>(previous))
		old->detach(*this);
	if (layers)
		layers->attach(*this, 0);
	if (previous)
		previous->invalidate_bounds();
	if (auto *flow = dynamic_cast<Flow2D *>(previous))
		flow->invalidate_layout();
	target.invalidate_bounds();
	if (auto *flow = dynamic_cast<Flow2D *>(&target))
		flow->invalidate_layout();
	return true;
}

void Object2D::set_name(std::string name) {
	if (m_scene)
		m_scene->m_storage->set_name(
			m_scene->m_storage->key(m_slot, m_generation), std::move(name));
	else
		initial().name = std::move(name);
}

std::string_view Object2D::name() const {
	return m_scene ? m_scene->m_storage->name(
						 m_scene->m_storage->key(m_slot, m_generation))
				   : (m_initial ? std::string_view(m_initial->name)
								: std::string_view{});
}

#define NOON_OBJECT_TRANSFORM(type, field, fallback)                           \
	type Object2D::field() const {                                             \
		if (!m_scene)                                                          \
			return m_initial ? m_initial->transform.field : fallback;          \
		auto &storage = *m_scene->m_storage;                                   \
		return storage.transform(storage.key(m_slot, m_generation))->field;    \
	}                                                                          \
	void Object2D::set_##field(type value) {                                   \
		if (!m_scene) {                                                        \
			initial().transform.field = value;                                 \
			return;                                                            \
		}                                                                      \
		auto	  &storage	 = *m_scene->m_storage;                            \
		const auto key		 = storage.key(m_slot, m_generation);              \
		auto	   transform = *storage.transform(key);                        \
		if (transform.field == value)                                          \
			return;                                                            \
		transform.field = value;                                               \
		if (storage.set_transform(key, transform)) {                           \
			if (this != m_scene->m_camera)                                     \
				if (auto *layers = dynamic_cast<Layers2D *>(parent()))         \
					layers->m_layers.at(m_layer).dirty = true;                 \
			if (std::string_view(#field) == "position")                        \
				invalidate_ancestor_bounds();                                  \
			else                                                               \
				invalidate_bounds();                                           \
		}                                                                      \
	}

NOON_OBJECT_TRANSFORM(Vec2, position, Vec2(0))
NOON_OBJECT_TRANSFORM(float, rotation, 0)
NOON_OBJECT_TRANSFORM(Vec2, scale, Vec2(1))
NOON_OBJECT_TRANSFORM(Vec2, pivot, Vec2(0))
NOON_OBJECT_TRANSFORM(Vec2, origin, Vec2(0))
#undef NOON_OBJECT_TRANSFORM

Mat3 Object2D::local_matrix() const {
	return m_scene ? *m_scene->m_storage->local_matrix(
						 m_scene->m_storage->key(m_slot, m_generation))
				   : Math::affine(position(), pivot() + origin(), scale(),
								  rotation());
}

Mat3 Object2D::world_matrix() const {
	return m_scene ? *m_scene->m_storage->world_matrix(
						 m_scene->m_storage->key(m_slot, m_generation))
				   : local_matrix();
}

Vec2 Object2D::local_to_world(Vec2 value) const {
	return Math::transform_point(world_matrix(), value);
}

std::optional<Vec2> Object2D::world_to_local(Vec2 value) const {
	return m_scene ? m_scene->m_storage->world_to_local(
						 m_scene->m_storage->key(m_slot, m_generation), value)
				   : Math::world_to_local(value, world_matrix());
}

void Object2D::set_visible(bool value) {
	if (m_scene)
		m_scene->m_storage->set_visible(
			m_scene->m_storage->key(m_slot, m_generation), value);
	else
		initial().visible = value;
}

void Object2D::set_enabled(bool value) {
	if (m_scene)
		m_scene->m_storage->set_enabled(
			m_scene->m_storage->key(m_slot, m_generation), value);
	else
		initial().enabled = value;
}

void Object2D::set_opacity(float value) {
	if (std::isfinite(value))
		m_opacity = std::clamp(value, 0.f, 1.f);
}

bool Object2D::visible(bool inherited) const {
	if (!m_scene)
		return !m_initial || m_initial->visible;
	auto &storage = *m_scene->m_storage;
	if (!storage.visible(storage.key(m_slot, m_generation), inherited))
		return false;
	if (inherited && this != m_scene->m_camera)
		for (auto *object = this; auto *parent = object->parent();
			 object							   = parent)
			if (auto *layers = dynamic_cast<Layers2D *>(parent))
				if (!layers->layer(object->m_layer)->visible)
					return false;
	return true;
}

bool Object2D::enabled(bool inherited) const {
	if (!m_scene)
		return !m_initial || m_initial->enabled;
	auto &storage = *m_scene->m_storage;
	if (!storage.enabled(storage.key(m_slot, m_generation), inherited))
		return false;
	if (inherited && this != m_scene->m_camera)
		for (auto *object = this; auto *parent = object->parent();
			 object							   = parent)
			if (auto *layers = dynamic_cast<Layers2D *>(parent))
				if (!layers->layer(object->m_layer)->enabled)
					return false;
	return true;
}

float Object2D::opacity(bool inherited) const {
	float result = m_opacity;
	if (inherited && m_scene && this != m_scene->m_camera)
		for (auto *object = this; auto *parent = object->parent();
			 object							   = parent) {
			result *= parent->m_opacity;
			if (auto *layers = dynamic_cast<Layers2D *>(parent))
				result *= layers->layer(object->m_layer)->alpha;
		}
	return result;
}

std::optional<Rectf> Object2D::world_bounds() const {
	if (const auto bounds = local_bounds()) {
		const auto box = Math::transformed_bounds(*bounds, world_matrix());
		return Rectf(box.min.x, box.min.y, box.max.x - box.min.x,
					 box.max.y - box.min.y);
	}
	return {};
}

void Object2D::refresh_subtree_bounds() const {
	if (!m_bounds_dirty)
		return;
	auto *object = this;
	auto *scan	 = object->first_child();
	for (;;) {
		while (scan) {
			if (scan->m_bounds_dirty) {
				object = scan;
				scan   = scan->first_child();
			} else {
				scan = scan->next_sibling();
			}
		}
		auto local = object->local_bounds();
		bool complete =
			bool(local) || !dynamic_cast<const Drawable2D *>(object);
		auto merged = local ? std::optional<Math::AABB>(Math::bounds(*local))
							: std::nullopt;
		for (auto *child = object->first_child(); child;
			 child		 = child->next_sibling()) {
			complete = complete && child->m_bounds_complete;
			if (child->m_subtree_cache) {
				const auto box = Math::transformed_bounds(
					*child->m_subtree_cache, child->local_matrix());
				if (merged) {
					merged->min = glm::min(merged->min, box.min);
					merged->max = glm::max(merged->max, box.max);
				} else {
					merged = box;
				}
			}
		}
		object->m_subtree_cache.reset();
		if (merged)
			object->m_subtree_cache = Rectf(merged->min.x, merged->min.y,
											merged->max.x - merged->min.x,
											merged->max.y - merged->min.y);
		object->m_bounds_complete = complete;
		object->m_bounds_dirty	  = false;
		if (object == this)
			return;
		scan   = object->next_sibling();
		object = object->parent();
	}
}

std::optional<Rectf> Object2D::subtree_bounds() const {
	refresh_subtree_bounds();
	if (!m_subtree_cache)
		return {};
	const auto box = Math::transformed_bounds(*m_subtree_cache, world_matrix());
	return Rectf(box.min.x, box.min.y, box.max.x - box.min.x,
				 box.max.y - box.min.y);
}

void Scene2D::update(float delta) {
	if (m_pass_depth || !std::isfinite(delta) || delta < 0)
		return;
	drain();
	const auto start = m_profile ? Clock::now() : Clock::time_point{};
	m_statistics.updated_objects   = 0;
	m_statistics.active_animations = 0;
	{
		Pass  pass(*this);
		auto *object = static_cast<Object2D *>(this);
		while (object) {
			const auto *layers = dynamic_cast<Layers2D *>(object->parent());
			const bool	active = object->enabled(false) &&
								 (!layers || object == m_camera ||
								  layers->layer(object->m_layer)->enabled);
			if (active) {
				object->on_update(delta);
				if (auto *animation = dynamic_cast<Animatable2D *>(object)) {
					animation->advance(delta);
					++m_statistics.active_animations;
				}
				++m_statistics.updated_objects;
				if (auto *child = object->first_child()) {
					object = child;
					continue;
				}
			}
			while (object && !object->next_sibling())
				object = object->parent();
			object = object ? object->next_sibling() : nullptr;
		}
	}
	drain();
	m_storage->update();
	m_statistics.transform_updates = m_storage->stats().transform_updates;
	m_statistics.update_ms		   = m_profile ? elapsed_ms(start) : 0;
}

void Scene2D::resize(int width, int height) {
	if (width <= 0 || height <= 0 || m_resolution == Vec2(width, height))
		return;
	m_resolution = Vec2(width, height);
	m_camera->set_logical_size(m_resolution);
	on_resize(width, height);
}

void Scene2D::render(const TargetRef &target, Camera2D *selected) {
	render_to(target, selected, true);
}

void Scene2D::render_to(const TargetRef &target, Camera2D *selected,
						bool default_clear) {
	auto destination =
		target ? target : (App::is_running() ? App::backbuffer() : TargetRef{});
	if (!destination || m_pass_depth || (selected && selected->scene() != this))
		return;
	const auto start	 = m_profile ? Clock::now() : Clock::time_point{};
	const auto selection = selected ? selected->handle() : m_camera->handle();
	drain();
	auto *resolved = static_cast<Camera2D *>(selection.get());
	if (!resolved)
		return;
	auto	  &camera = *resolved;
	const auto view =
		camera.view(Vec2(destination->width(), destination->height()));
	if (!view)
		return;
	const bool clear = m_clear.value_or(default_clear);
#ifdef NOON_HAS_POST_PROCESS
	const auto output = destination;
	if (m_passes.size() && clear) {
		if (!m_effect_target || m_effect_target->width() != output->width() ||
			m_effect_target->height() != output->height())
			m_effect_target = Target::create(output->width(), output->height());
		if (m_effect_target)
			destination = m_effect_target;
	}
#endif
	if (clear)
		destination->clear(m_background, 1, 0, ClearMask::Color);
	if (!m_batch)
		m_batch = std::make_unique<Batch>();
	m_batch->clear();
	submit_view(*m_batch, view->world_to_pixels, view->viewport, &camera,
				view->pixel_snap);
	m_batch->render(destination);
	const auto batch_stats	   = m_batch->statistics();
	m_statistics.draw_calls	   = batch_stats.batches;
	m_statistics.batch_flushes = batch_stats.batches;
	m_statistics.vertices	   = batch_stats.vertices;
	m_statistics.indices	   = batch_stats.indices;
#ifdef NOON_HAS_POST_PROCESS
	if (destination != output) {
		if (!m_effects)
			m_effects = std::make_unique<PostProcess>();
		m_effects->sampler = TextureSampler(
			TextureFilter::Nearest, TextureWrap::Clamp, TextureWrap::Clamp);
		if (!m_effects->render(destination->texture(0), m_passes, output))
			m_effects->render(destination->texture(0), {}, output);
	}
#endif
	drain();
	m_statistics.render_ms = m_profile ? elapsed_ms(start) : 0;
}

void Scene2D::set_post_process(Vector<MaterialRef> passes) {
	if (m_pass_depth)
		return;
	m_passes = std::move(passes);
	if (!m_passes.size()) {
		m_effect_target.reset();
		m_effects.reset();
	}
}

void Scene2D::submit(Batch &batch, const Mat3 &matrix, Rectf viewport) {
	drain();
	submit_view(batch, matrix, viewport, nullptr, false);
	drain();
}

void Scene2D::submit_view(Batch &batch, const Mat3 &matrix, Rectf viewport,
						  const Camera2D *selected, bool snap) {
	if (m_pass_depth || m_shutdown)
		return;
	const auto previous = batch.peek_scissor();
	if (previous.w >= 0 && previous.h >= 0)
		viewport = viewport.overlap_rect(previous);
	if (viewport.w <= 0 || viewport.h <= 0)
		return;
	m_statistics.drawables		  = 0;
	m_statistics.culled_objects	  = 0;
	m_statistics.culled_subtrees  = 0;
	m_statistics.active_layers	  = 0;
	m_statistics.tilemap_chunks	  = 0;
	m_statistics.active_particles = 0;
	m_statistics.render_commands  = 0;
	const bool integerize		  = batch.integerize;
	batch.integerize			  = false;
	const auto sampler			  = batch.requested_sampler();
	batch.push_scissor(viewport);
	{
		ScopeExit		restore{[&] {
			batch.pop_scissor();
			batch.set_sampler(sampler);
			batch.integerize = integerize;
		}};
		Pass			pass(*this);
		RenderContext2D context(batch, matrix, viewport);
		context.m_snap			= snap || m_pixel_snap;
		context.m_base_material = batch.peek_material();
		context.m_base_blend	= batch.peek_blend();
		ScopeExit restore_draw_state{[&] {
			if (context.m_custom_material)
				batch.pop_material();
			if (context.m_custom_blend)
				batch.pop_blend();
		}};
		if (selected) {
			context.m_first = selected->m_first;
			context.m_last	= selected->m_last;
		}
		draw_graph(context);
	}
	m_statistics.transform_updates = m_storage->stats().transform_updates;
}

void Scene2D::draw_graph(RenderContext2D &context) {
	auto	 &frames = m_draw_frames;
	auto	 &batch	 = context.m_batch;
	ScopeExit restore_frames{[&] {
		while (!frames.empty()) {
			if (frames.back().clipped)
				batch.pop_scissor();
			frames.pop_back();
		}
	}};
	auto	  enter = [&](Object2D &object, float inherited) {
		const float opacity = inherited * object.opacity(false);
		if (opacity <= 0 || !object.visible(false))
			return;
		const Mat3 matrix = context.m_view * object.world_matrix();
		auto	  *child  = object.first_child();
		if (&object != this && child) {
			object.refresh_subtree_bounds();
			const Rectf expanded(context.m_clip.x - 1, context.m_clip.y - 1,
								 context.m_clip.w + 2, context.m_clip.h + 2);
			if (object.m_bounds_complete && object.m_subtree_cache &&
				!Math::overlaps(Math::bounds(expanded),
								Math::transformed_bounds(
									*object.m_subtree_cache, matrix))) {
				++m_statistics.culled_subtrees;
				return;
			}
		}
		draw_content(object, context, opacity, matrix);
		if (!child)
			return;
		DrawFrame frame{};
		frame.object  = &object;
		frame.opacity = opacity;
		frame.child	  = child;
		frame.layers  = dynamic_cast<Layers2D *>(&object);
		if (frame.layers)
			frame.layer = frame.layers->m_layers.begin();
		if (auto *mask = dynamic_cast<Mask2D *>(&object)) {
			const auto box =
				Math::transformed_bounds(*mask->local_bounds(), matrix);
			const Rectf bounds(box.min.x, box.min.y, box.max.x - box.min.x,
							   box.max.y - box.min.y);
			const auto	clipped = context.m_clip.overlap_rect(bounds);
			if (clipped.w <= 0 || clipped.h <= 0)
				return;
			frame.previous = context.m_clip;
			batch.push_scissor(clipped);
			context.m_clip = clipped;
			frame.clipped  = true;
		}
		try {
			frames.push_back(frame);
		} catch (...) {
			if (frame.clipped)
				batch.pop_scissor();
			throw;
		}
	};

	enter(*this, 1);
	while (!frames.empty()) {
		auto	 &frame	  = frames.back();
		Object2D *child	  = nullptr;
		float	  opacity = frame.opacity;
		if (frame.layers) {
			while (!frame.ordered || frame.index >= frame.ordered->size()) {
				frame.ordered = nullptr;
				if (frame.layer == frame.layers->m_layers.end())
					break;
				auto &layer = (frame.layer++)->second;
				if (!layer.visible || layer.alpha <= 0 ||
					(frame.layers == this && (layer.index < context.m_first ||
											  layer.index > context.m_last)))
					continue;
				++m_statistics.active_layers;
				frame.ordered		= &frame.layers->ordered(layer);
				frame.index			= 0;
				frame.layer_opacity = layer.alpha;
			}
			if (frame.ordered) {
				child = (*frame.ordered)[frame.index++];
				opacity *= frame.layer_opacity;
			}
		} else if (frame.child) {
			child		= frame.child;
			frame.child = child->next_sibling();
		}
		if (child) {
			enter(*child, opacity);
		} else {
			if (frame.clipped) {
				batch.pop_scissor();
				context.m_clip = frame.previous;
			}
			frames.pop_back();
		}
	}
}

void Scene2D::draw_content(Object2D &object, RenderContext2D &context,
						   float opacity, Mat3 matrix) {
	auto &batch = context.m_batch;
	if (auto *drawable = dynamic_cast<Drawable2D *>(&object)) {
		++m_statistics.drawables;
		if (context.m_snap || drawable->m_pixel_snap) {
			matrix[2].x = std::round(matrix[2].x);
			matrix[2].y = std::round(matrix[2].y);
		}
		const auto bounds = object.local_bounds();
		if (bounds &&
			!Math::overlaps(Math::bounds(context.m_clip),
							Math::transformed_bounds(*bounds, matrix))) {
			++m_statistics.culled_objects;
		} else {
			context.m_opacity = opacity;
			context.m_tint	  = drawable->m_color;
			++m_statistics.render_commands;
			if (auto *tilemap = dynamic_cast<TileMap2D *>(drawable))
				m_statistics.tilemap_chunks += tilemap->chunk_count();
			if (auto *particles = dynamic_cast<Particles2D *>(drawable))
				m_statistics.active_particles += particles->active_particles();
			batch.push_matrix(matrix, true);
			ScopeExit restore_matrix{[&] { batch.pop_matrix(); }};
			if (drawable->m_blend != batch.peek_blend()) {
				if (context.m_custom_blend)
					batch.pop_blend();
				context.m_custom_blend =
					drawable->m_blend != context.m_base_blend;
				if (context.m_custom_blend)
					batch.push_blend(drawable->m_blend);
			}
			const auto &material = drawable->m_material
									   ? drawable->m_material
									   : context.m_base_material;
			if (material != batch.peek_material()) {
				if (context.m_custom_material)
					batch.pop_material();
				context.m_custom_material = material != context.m_base_material;
				if (context.m_custom_material)
					batch.push_material(material);
			}
			context.m_premultiply =
				drawable->m_blend != BlendMode::NonPremultiplied;
			batch.set_sampler(
				drawable->m_sampler.value_or(batch.default_sampler));
			drawable->on_draw(context);
		}
	}
}

bool Scene2D::input_eligible(const Interactive2D *target) const {
	if (!target || !target->m_input || !target->visible() ||
		!target->enabled() || target->opacity() <= 0)
		return false;
	for (auto *object = static_cast<const Object2D *>(target);
		 auto *parent = object->parent(); object = parent)
		if (auto *layers = dynamic_cast<Layers2D *>(parent))
			if (!layers->layer(object->m_layer)->interactive)
				return false;
	return true;
}

Interactive2D *Scene2D::hit_object(Object2D &object, Vec2 screen, Vec2 world,
								   const Mat3 &matrix, const Camera2D &camera) {
	if (!object.visible(false) || !object.enabled(false) ||
		object.opacity(false) <= 0)
		return nullptr;
	if (auto *mask = dynamic_cast<Mask2D *>(&object))
		if (!Math::contains(
				Math::transformed_bounds(*mask->local_bounds(),
										 matrix * mask->world_matrix()),
				screen))
			return nullptr;
	if (auto *layers = dynamic_cast<Layers2D *>(&object)) {
		for (auto it = layers->m_layers.rbegin(); it != layers->m_layers.rend();
			 ++it) {
			auto &layer = it->second;
			if (!layer.visible || !layer.enabled || !layer.interactive ||
				layer.alpha <= 0 ||
				(layers == this &&
				 (layer.index < camera.m_first || layer.index > camera.m_last)))
				continue;
			const auto &ordered = layers->ordered(layer);
			for (auto child = ordered.rbegin(); child != ordered.rend();
				 ++child)
				if (auto *hit =
						hit_object(**child, screen, world, matrix, camera))
					return hit;
		}
	} else {
		auto &storage = *m_storage;
		auto  child =
			storage.last_child(storage.key(object.m_slot, object.m_generation));
		while (child) {
			if (auto *hit = hit_object(*resolve(child.slot, child.generation),
									   screen, world, matrix, camera))
				return hit;
			child = storage.previous_sibling(child);
		}
	}
	if (auto *target = dynamic_cast<Interactive2D *>(&object))
		if (target->m_input)
			if (auto local = target->world_to_local(world))
				if (target->hit_test(*local))
					return target;
	return nullptr;
}

void Scene2D::route(Interactive2D &target, Event2D &event, bool propagate) {
	event.target = target.handle();
	auto send	 = [&](Interactive2D &receiver, EventPhase2D phase) {
		event.phase = phase;
		event.local = receiver.world_to_local(event.world).value_or(Vec2(0));
		receiver.on_event(event);
	};
	std::vector<Interactive2D *> path;
	if (propagate)
		for (auto *parent = target.parent(); parent; parent = parent->parent())
			if (auto *receiver = dynamic_cast<Interactive2D *>(parent))
				if (receiver->m_input)
					path.push_back(receiver);
	for (auto it = path.rbegin(); it != path.rend() && !event.handled; ++it)
		send(**it, EventPhase2D::capture);
	if (!event.handled)
		send(target, EventPhase2D::target);
	for (auto *receiver: path) {
		if (event.handled)
			break;
		send(*receiver, EventPhase2D::bubble);
	}
}

void Scene2D::change_focus(Interactive2D *target) {
	auto *before = static_cast<Interactive2D *>(m_focus.get());
	if (before == target)
		return;
	m_focus = target ? target->handle() : ObjectHandle2D{};
	if (before) {
		Event2D event{EventType2D::blur};
		route(*before, event, false);
	}
	if (target) {
		Event2D event{EventType2D::focus};
		route(*target, event, false);
	}
}

void Scene2D::cancel_pointer(PointerState &pointer, Event2D event) {
	if (auto *captured = static_cast<Interactive2D *>(
			pointer.capture.get() ? pointer.capture.get()
								  : pointer.pressed.get())) {
		event.type = EventType2D::cancel;
		route(*captured, event, false);
	}
	if (auto *hovered = static_cast<Interactive2D *>(pointer.hover.get())) {
		event.type	  = EventType2D::leave;
		event.handled = false;
		route(*hovered, event, false);
	}
	pointer = {};
}

void Scene2D::cancel_input() {
	if (m_pass_depth)
		return;
	{
		Pass pass(*this);
		cancel_pointer(m_mouse, Event2D{EventType2D::cancel});
		for (auto &entry: m_touches) {
			Event2D event{EventType2D::cancel};
			event.touch			= true;
			event.touch_device	= entry.first.first;
			event.touch_contact = entry.first.second;
			cancel_pointer(entry.second, event);
		}
		m_touches.clear();
		change_focus(nullptr);
	}
	drain();
}

bool Scene2D::wants_text_input() const {
	auto *target = dynamic_cast<TextInput2D *>(m_focus.get());
	return input_eligible(target);
}

bool Scene2D::dispatch(Event2D event, Vec2 target_size, Camera2D *selected) {
	if (m_pass_depth || m_shutdown || (selected && selected->scene() != this))
		return false;
	{
		Pass  pass(*this);
		auto *focused = static_cast<Interactive2D *>(m_focus.get());
		if (focused && !input_eligible(focused))
			change_focus(nullptr);
		if (event.type == EventType2D::key_down ||
			event.type == EventType2D::key_up ||
			event.type == EventType2D::text ||
			event.type == EventType2D::composition) {
			if (auto *target = static_cast<Interactive2D *>(m_focus.get()))
				route(*target, event, true);
		} else {
			const auto touch_key =
				std::make_pair(event.touch_device, event.touch_contact);
			auto contact = m_touches.find(touch_key);
			if (event.touch && contact == m_touches.end()) {
				if (event.type != EventType2D::press)
					return false;
				contact = m_touches.try_emplace(touch_key).first;
			}
			auto &pointer = event.touch ? contact->second : m_mouse;
			if (event.type == EventType2D::cancel) {
				const bool owned =
					pointer.capture.valid() || pointer.pressed.valid();
				cancel_pointer(pointer, event);
				if (event.touch)
					m_touches.erase(contact);
				return owned;
			}
			const auto &camera = selected ? *selected : *m_camera;
			const auto	view   = camera.view(target_size);
			auto	   *captured =
				static_cast<Interactive2D *>(pointer.capture.get());
			if (captured && !input_eligible(captured)) {
				Event2D cancelled{EventType2D::cancel};
				route(*captured, cancelled, false);
				pointer.capture = pointer.pressed = {};
				captured						  = nullptr;
			}
			Interactive2D *hit = nullptr;
			if (view)
				if (auto inverse = Math::try_inverse(view->world_to_pixels)) {
					event.world = Math::transform_point(*inverse, event.screen);
					if (Math::contains(view->viewport, event.screen))
						hit = hit_object(*this, event.screen, event.world,
										 view->world_to_pixels, camera);
				}

			if (event.type == EventType2D::move && !event.touch) {
				auto *previous =
					static_cast<Interactive2D *>(pointer.hover.get());
				if (previous != hit) {
					if (previous) {
						auto leave = event;
						leave.type = EventType2D::leave;
						route(*previous, leave, false);
					}
					pointer.hover = hit ? hit->handle() : ObjectHandle2D{};
					if (hit) {
						auto enter = event;
						enter.type = EventType2D::enter;
						route(*hit, enter, false);
					}
				}
				if (captured)
					event.type = EventType2D::drag;
			}
			if (event.touch && captured && event.type == EventType2D::move)
				event.type = EventType2D::drag;
			if (event.type == EventType2D::press &&
				(event.touch || event.button == MouseButton::Left)) {
				change_focus(hit && hit->m_focusable ? hit : nullptr);
				pointer.pressed = hit ? hit->handle() : ObjectHandle2D{};
				pointer.capture =
					hit && hit->m_capture ? hit->handle() : ObjectHandle2D{};
			}
			if (auto *target = captured ? captured : hit)
				route(*target, event, true);
			if (event.type == EventType2D::release &&
				(event.touch || event.button == MouseButton::Left)) {
				if (hit && pointer.pressed.get() == hit) {
					auto click	  = event;
					click.type	  = EventType2D::click;
					click.handled = false;
					route(*hit, click, true);
					event.handled = event.handled || click.handled;
					if (pointer.last_click.get() == hit &&
						Time::seconds - pointer.last_click_time <= .35) {
						click.type	  = EventType2D::double_click;
						click.handled = false;
						route(*hit, click, true);
						pointer.last_click = {};
					} else {
						pointer.last_click		= hit->handle();
						pointer.last_click_time = Time::seconds;
					}
				}
				pointer.capture = pointer.pressed = {};
				if (event.touch)
					m_touches.erase(contact);
			}
			event.handled =
				event.handled || captured != nullptr ||
				(hit && hit->m_on_click && event.type == EventType2D::press);
		}
	}
	drain();
	return event.handled;
}
