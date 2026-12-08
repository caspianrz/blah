#include <blah_app.h>
#include <blah_batch.h>
#include <blah_scene2d_input.h>
#include <blah_scene_manager.h>

#include <cmath>

using namespace Blah;

struct SceneManager::Active {
	std::unique_ptr<Transition2D>		transition;
	std::vector<Entry *>				outgoing;
	std::vector<Entry *>				incoming;
	std::vector<Entry *>				outgoing_stack;
	std::vector<std::unique_ptr<Entry>> retired;
	Scene2D							   *out				  = nullptr;
	Scene2D							   *in				  = nullptr;
	float								elapsed			  = 0;
	bool								outgoing_captured = false;
	bool								incoming_captured = false;
};

struct SceneManager::Busy {
	explicit Busy(SceneManager &manager) : manager(manager) {
		manager.m_busy = true;
	}
	~Busy() {
		manager.m_busy = false;
	}
	SceneManager &manager;
};

Scene2D *SceneHandle::get() const {
	return static_cast<Scene2D *>(m_root.get());
}
SceneManager::SceneManager() = default;
SceneManager::~SceneManager() {
	shutdown();
}

SceneHandle SceneManager::at(std::size_t index) const {
	return index < m_stack.size() ? SceneHandle(m_stack[index]->scene->handle())
								  : SceneHandle{};
}

SceneHandle SceneManager::current() const {
	return empty() ? SceneHandle{} : at(count() - 1);
}
SceneHandle SceneManager::previous() const {
	return count() < 2 ? SceneHandle{} : at(count() - 2);
}

void SceneManager::queue(Command command) {
	if (!m_shutdown)
		m_commands.push_back(std::move(command));
}

SceneHandle SceneManager::enqueue(Operation						operation,
								  std::unique_ptr<Scene2D>		scene,
								  SceneOptions					options,
								  std::unique_ptr<Transition2D> transition) {
	SceneHandle handle(scene->handle());
	queue({operation, std::move(scene), options, std::move(transition)});
	return handle;
}

void SceneManager::pop(std::unique_ptr<Transition2D> transition) {
	queue({Operation::pop, {}, {}, std::move(transition)});
}

void SceneManager::swap(std::size_t first, std::size_t second,
						std::unique_ptr<Transition2D> transition) {
	queue({Operation::swap, {}, {}, std::move(transition), first, second});
}

void SceneManager::clear() {
	queue({Operation::clear, {}, {}, {}});
}

void SceneManager::cancel_transition() {
	if (m_active)
		m_cancel = true;
}

void SceneManager::shutdown() {
	if (m_busy || m_shutdown)
		return;
	m_shutdown = true;
	{
		Busy busy(*this);
		m_commands.clear();
		if (m_active)
			finish(false);
		while (!m_stack.empty()) {
			auto entry = std::move(m_stack.back());
			m_stack.pop_back();
			entry->scene->cancel_input();
			entry->scene->on_exit();
			entry->scene->on_destroy();
		}
		m_visible.clear();
		m_batch.reset();
		m_outgoing.reset();
		m_incoming.reset();
		m_present_target.reset();
		m_present_batch.reset();
	}
	if (m_text_input && App::is_running())
		Input::set_text_input(false);
	m_text_input = false;
	m_width = m_height = 0;
	m_shutdown		   = false;
}

std::vector<SceneManager::Entry *> SceneManager::composition() const {
	auto result = stack_entries();
	auto first =
		std::find_if(result.rbegin(), result.rend(), [](const Entry *entry) {
			return !entry->options.transparent;
		});
	result.erase(result.begin(), first == result.rend()
									 ? result.begin()
									 : std::prev(first.base()));
	return result;
}

std::vector<SceneManager::Entry *> SceneManager::stack_entries() const {
	std::vector<Entry *> result;
	result.reserve(m_stack.size());
	for (const auto &entry: m_stack)
		result.push_back(entry.get());
	return result;
}

void SceneManager::refresh_update_policy() {
	m_visible	   = composition();
	bool receiving = !m_active || m_active->transition->options().input ==
									  TransitionInput2D::incoming;
	for (auto it = m_stack.rbegin(); it != m_stack.rend(); ++it) {
		auto &entry = **it;
		if (entry.receiving_input && !receiving)
			entry.scene->cancel_input();
		entry.receiving_input = receiving;
		receiving			  = receiving && entry.options.input_below;
	}
	const auto policy	= m_active ? m_active->transition->options().update
								   : TransitionUpdate2D::incoming;
	bool	   updating = policy != TransitionUpdate2D::frozen;
	for (auto it = m_stack.rbegin(); it != m_stack.rend(); ++it) {
		auto &entry	   = **it;
		bool  eligible = updating;
		if (m_active && policy == TransitionUpdate2D::both) {
			bool outgoing = true;
			for (auto old = m_active->outgoing_stack.rbegin();
				 old != m_active->outgoing_stack.rend(); ++old) {
				if (*old == &entry) {
					eligible = eligible || outgoing;
					break;
				}
				outgoing = outgoing && (*old)->options.update_below;
			}
		}
		if (entry.updating != eligible) {
			entry.updating = eligible;
			if (eligible)
				entry.scene->on_resume();
			else
				entry.scene->on_pause();
		}
		updating = updating && entry.options.update_below;
	}
}

void SceneManager::apply(Command command) {
	if ((command.operation == Operation::pop && empty()) ||
		(command.operation == Operation::clear && empty()) ||
		(command.operation == Operation::swap &&
		 (command.first >= count() || command.second >= count() ||
		  command.first == command.second)))
		return;

	auto state = std::make_unique<Active>();
	state->out = current().get();
	const bool animated =
		command.transition &&
		std::isfinite(command.transition->options().duration) &&
		command.transition->options().duration > 0;
	if (animated) {
		state->outgoing		  = composition();
		state->outgoing_stack = stack_entries();
	}
	auto retire = [&] {
		auto entry = std::move(m_stack.back());
		m_stack.pop_back();
		entry->scene->cancel_input();
		entry->scene->on_exit();
		state->retired.push_back(std::move(entry));
	};

	switch (command.operation) {
		case Operation::reset:
		case Operation::clear:
			while (!empty())
				retire();
			break;
		case Operation::replace:
		case Operation::pop:
			if (!empty())
				retire();
			break;
		case Operation::swap:
			std::swap(m_stack[command.first], m_stack[command.second]);
			break;
		case Operation::push:
			break;
	}

	if (command.scene) {
		auto entry	   = std::make_unique<Entry>();
		entry->scene   = std::move(command.scene);
		entry->options = command.options;
		entry->scene->on_create();
		if (m_width && m_height)
			entry->scene->on_resize(m_width, m_height);
		m_stack.push_back(std::move(entry));
		m_stack.back()->scene->on_enter();
	}

	state->in = current().get();
	if (animated) {
		state->transition = std::move(command.transition);
		state->incoming	  = composition();
		m_active		  = std::move(state);
		if (m_active->out && m_active->out != m_active->in)
			m_active->out->on_transition_out_begin();
		if (m_active->in && m_active->out != m_active->in)
			m_active->in->on_transition_in_begin();
	} else {
		for (auto &entry: state->retired)
			entry->scene->on_destroy();
	}
	refresh_update_policy();
}

void SceneManager::finish(bool completed) {
	m_cancel   = false;
	auto state = std::move(m_active);
	if (completed && state->out != state->in) {
		if (state->out)
			state->out->on_transition_out_end();
		if (state->in)
			state->in->on_transition_in_end();
	}
	for (auto &entry: state->retired)
		entry->scene->on_destroy();
	refresh_update_policy();
}

void SceneManager::flush() {
	if (m_busy || m_shutdown)
		return;
	Busy busy(*this);
	if (m_active && m_cancel)
		finish(false);
	// A lifecycle callback may continuously enqueue commands.
	constexpr unsigned limit = 64;
	for (unsigned i = 0; i < limit && !m_commands.empty() && !m_active; ++i) {
		auto command = std::move(m_commands.front());
		m_commands.pop_front();
		apply(std::move(command));
	}
}

void SceneManager::update(float delta) {
	if (m_busy || m_shutdown || !std::isfinite(delta) || delta < 0)
		return;
	const auto start = std::chrono::steady_clock::now();
	flush();
	{
		Busy busy(*this);
		for (auto &entry: m_stack)
			if (entry->updating)
				entry->scene->update(delta);
		if (m_active) {
			auto &state = *m_active;
			if (state.transition->options().update ==
				TransitionUpdate2D::both) {
				for (auto scan = state.outgoing_stack.rbegin();
					 scan != state.outgoing_stack.rend(); ++scan) {
					auto *entry = *scan;
					if (std::any_of(state.retired.begin(), state.retired.end(),
									[&](const auto &retired) {
										return retired.get() == entry;
									}))
						entry->scene->update(delta);
					if (!entry->options.update_below)
						break;
				}
			}
			const float duration = state.transition->options().duration;
			state.elapsed += std::min(delta, duration - state.elapsed);
			if (state.elapsed >= duration || m_cancel)
				finish(!m_cancel);
		}
	}
	flush();
	m_update_ms = std::chrono::duration<double, std::milli>(
					  std::chrono::steady_clock::now() - start)
					  .count();
}

void SceneManager::set_integer_presentation(Point raster_size) {
	if (m_raster_size == raster_size)
		return;
	m_raster_size	= raster_size;
	m_drawable_size = {0, 0};
	if (App::is_running() && !m_busy) {
		const auto &buffer = App::backbuffer();
		resize(buffer->width(), buffer->height());
	}
}

Point SceneManager::presentation_size(Point drawable_size) const {
	if (m_present_target && drawable_size == m_drawable_size)
		return {m_present_target->width(), m_present_target->height()};
	return drawable_size;
}

void SceneManager::update_presentation(Point drawable) {
	if (m_drawable_size == drawable)
		return;
	m_drawable_size	  = drawable;
	const auto raster = m_raster_size;
	const int  factor =
		raster.x > 0 && raster.y > 0
			? std::min(drawable.x / raster.x, drawable.y / raster.y)
			: 0;
	if (!factor || !App::is_running()) {
		m_present_target.reset();
		m_present_batch.reset();
		return;
	}
	if (!m_present_target || m_present_target->width() != raster.x ||
		m_present_target->height() != raster.y)
		m_present_target = Target::create(raster.x, raster.y);
	const auto size	   = raster * factor;
	m_present_viewport = Rectf((drawable.x - size.x) / 2,
							   (drawable.y - size.y) / 2, size.x, size.y);
}

Vec2 SceneManager::presentation_pointer(Vec2 screen, Vec2 drawable) const {
	if (!m_present_target ||
		drawable != Vec2(m_drawable_size.x, m_drawable_size.y))
		return screen;
	const Vec2 raster(m_present_target->width(), m_present_target->height());
	return (screen - Vec2(m_present_viewport.x, m_present_viewport.y)) *
		   raster / Vec2(m_present_viewport.w, m_present_viewport.h);
}

void SceneManager::resize(int width, int height) {
	if (m_busy || width <= 0 || height <= 0)
		return;
	update_presentation({width, height});
	const auto effective = presentation_size({width, height});
	width				 = effective.x;
	height				 = effective.y;
	if ((width == m_width && height == m_height))
		return;
	m_width	 = width;
	m_height = height;
	Busy busy(*this);
	for (auto &entry: m_stack)
		entry->scene->on_resize(width, height);
	if (m_active) {
		m_active->outgoing_captured = false;
		m_active->incoming_captured = false;
		for (auto &entry: m_active->retired)
			entry->scene->on_resize(width, height);
	}
}

void SceneManager::render_composition(const std::vector<Entry *> &entries,
									  const TargetRef			 &target) {
	for (auto *entry: entries)
		entry->scene->render_to(target, nullptr, !entry->options.transparent);
}

void SceneManager::render(const TargetRef &target) {
	if (m_busy || m_shutdown)
		return;
	const auto start = std::chrono::steady_clock::now();
	flush();
	if (empty() && !m_active)
		return;
	auto destination =
		target ? target : (App::is_running() ? App::backbuffer() : TargetRef{});
	if (!destination || destination->width() <= 0 || destination->height() <= 0)
		return;
	const auto output = destination;
	const bool integer_present =
		!target && m_present_target &&
		m_drawable_size == Point(destination->width(), destination->height());
	if (integer_present)
		destination = m_present_target;
	{
		Busy busy(*this);
		if (!m_active) {
			render_composition(m_visible, destination);
		} else {
			auto	 &state	 = *m_active;
			const int width	 = destination->width(),
					  height = destination->height();
			if (!m_outgoing || !m_incoming || m_outgoing->width() != width ||
				m_outgoing->height() != height) {
				m_outgoing				= Target::create(width, height);
				m_incoming				= Target::create(width, height);
				state.outgoing_captured = state.incoming_captured = false;
			}
			if (!m_outgoing || !m_incoming) {
				finish(false);
				render_composition(m_visible, destination);
			} else {
				const auto &options = state.transition->options();
				auto		capture = [&](TargetRef &buffer, bool &captured,
										  TransitionCapture2D policy,
										  const auto		 &entries) {
					if (!captured || policy == TransitionCapture2D::live) {
						buffer->clear(Color::transparent);
						render_composition(entries, buffer);
						captured = true;
					}
				};
				capture(m_outgoing, state.outgoing_captured, options.outgoing,
						state.outgoing);
				capture(m_incoming, state.incoming_captured, options.incoming,
						state.incoming);
				if (!m_batch)
					m_batch = std::make_unique<Batch>();
				m_batch->clear();
				const float progress = state.elapsed / options.duration;
				const float eased =
					options.easing ? options.easing(progress) : progress;
				TransitionContext2D context{m_outgoing->texture(0),
											m_incoming->texture(0),
											progress,
											std::isfinite(eased)
												? std::clamp(eased, 0.f, 1.f)
												: progress,
											state.elapsed,
											options.duration,
											Rectf(0, 0, width, height),
											Vec2(width, height),
											destination,
											*m_batch};
				destination->clear(Color::transparent, 1, 0, ClearMask::Color);
				state.transition->render(context);
				m_batch->render(destination);
			}
		}
	}
	if (integer_present) {
		if (!m_present_batch)
			m_present_batch = std::make_unique<Batch>();
		auto &batch = *m_present_batch;
		batch.clear();
		batch.set_sampler(TextureSampler(TextureFilter::Nearest));
		batch.push_blend(
			BlendMode(BlendOp::Add, BlendFactor::One, BlendFactor::Zero));
		batch.tex(destination->texture(0),
				  Vec2(m_present_viewport.x, m_present_viewport.y), Vec2(0),
				  Vec2(m_present_viewport.w / destination->width()), 0,
				  Color::white);
		output->clear(Color::black, 1, 0, ClearMask::Color);
		batch.render(output);
		batch.clear();
	}
	m_render_ms = std::chrono::duration<double, std::milli>(
					  std::chrono::steady_clock::now() - start)
					  .count();
}

SceneManagerStatistics SceneManager::statistics() const {
	const auto active =
		std::count_if(m_stack.begin(), m_stack.end(),
					  [](const auto &entry) { return entry->updating; });
	return {count(),
			std::size_t(active),
			count() - active,
			std::size_t(transitioning()),
			std::size_t(bool(m_outgoing)) + std::size_t(bool(m_incoming)),
			m_commands.size(),
			m_update_ms,
			m_render_ms};
}

bool SceneManager::dispatch(Event2D event, Vec2 target_size) {
	if (m_busy || m_shutdown)
		return false;
	flush();
	Busy busy(*this);
	event.screen = presentation_pointer(event.screen, target_size);
	const auto raster =
		presentation_size({int(target_size.x), int(target_size.y)});
	target_size = Vec2(raster.x, raster.y);
	for (auto it = m_stack.rbegin();
		 it != m_stack.rend() && (*it)->receiving_input; ++it)
		if ((*it)->scene->dispatch(event, target_size))
			return true;
	return false;
}

void SceneManager::poll_input() {
	if (m_busy || m_shutdown || !App::is_running())
		return;
	flush();
	if (empty()) {
		if (m_text_input) {
			Input::set_text_input(false);
			m_text_input = false;
		}
		return;
	}
	const auto &buffer = App::backbuffer();
	const Vec2	size(buffer->width(), buffer->height());
	const auto	effective =
		presentation_size({buffer->width(), buffer->height()});
	const Vec2	raster(effective.x, effective.y);
	bool		text_input = false;
	{
		Busy busy(*this);
		if (!App::focused()) {
			for (auto &entry: m_stack)
				entry->scene->cancel_input();
		} else {
			const auto route = [&](Event2D event) {
				event.screen = presentation_pointer(event.screen, size);
				for (auto it = m_stack.rbegin();
					 it != m_stack.rend() && (*it)->receiving_input; ++it)
					if ((*it)->scene->dispatch(event, raster))
						break;
			};
			const Vec2 screen = Input::mouse_draw();
			Event2D	   pointer{EventType2D::move};
			pointer.screen	= screen;
			pointer.shift	= Input::shift();
			pointer.control = Input::ctrl();
			for (const auto &touch: Input::state.touch_events) {
				Event2D event{EventType2D::move};
				event.touch			= true;
				event.touch_device	= touch.device;
				event.touch_contact = touch.contact;
				event.screen		= touch.position * size;
				switch (touch.type) {
					case TouchEvent::Type::press:
						event.type = EventType2D::press;
						break;
					case TouchEvent::Type::release:
						event.type = EventType2D::release;
						break;
					case TouchEvent::Type::cancel:
						event.type = EventType2D::cancel;
						break;
					case TouchEvent::Type::move:
						break;
				}
				route(event);
			}
			if (!Input::state.mouse_emulated_by_touch &&
				screen != Vec2(Input::last_state.mouse.draw_position))
				route(pointer);
			for (auto button:
				 {MouseButton::Left, MouseButton::Middle, MouseButton::Right}) {
				pointer.button = button;
				if (!Input::state.mouse_emulated_by_touch &&
					Input::pressed(button)) {
					pointer.type = EventType2D::press;
					route(pointer);
				}
				if (!Input::state.mouse_emulated_by_touch &&
					Input::released(button)) {
					pointer.type = EventType2D::release;
					route(pointer);
				}
			}
			const auto scroll = Input::mouse_wheel();
			if (scroll.x || scroll.y) {
				pointer.type   = EventType2D::scroll;
				pointer.button = MouseButton::None;
				pointer.scroll = Vec2(scroll.x, scroll.y);
				route(pointer);
			}
			Event2D keyboard{EventType2D::key_down};
			keyboard.shift	 = pointer.shift;
			keyboard.control = pointer.control;
			for (int index = 0; index < Input::max_keyboard_keys; ++index) {
				keyboard.key = static_cast<Key>(index);
				if (Input::repeating(keyboard.key)) {
					keyboard.type = EventType2D::key_down;
					route(keyboard);
				}
				if (Input::released(keyboard.key)) {
					keyboard.type = EventType2D::key_up;
					route(keyboard);
				}
			}
			const auto &composition = Input::state.keyboard.composition;
			if (composition.changed) {
				keyboard.type				= EventType2D::composition;
				keyboard.text				= composition.text.cstr();
				keyboard.composition_start	= composition.start;
				keyboard.composition_length = composition.length;
				route(keyboard);
			}
			const std::string_view text(Input::state.keyboard.text.cstr());
			if (!text.empty()) {
				keyboard.type = EventType2D::text;
				keyboard.text = text;
				route(keyboard);
			}
			for (auto it = m_stack.rbegin();
				 it != m_stack.rend() && (*it)->receiving_input; ++it)
				text_input = text_input || (*it)->scene->wants_text_input();
		}
	}
	if (text_input != m_text_input) {
		Input::set_text_input(text_input);
		m_text_input = text_input;
	}
	flush();
}
