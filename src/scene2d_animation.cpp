#include <noon/scene2d_animation.h>

using namespace Noon;

Timeline2D::Timeline2D(
	Mode mode, std::vector<std::shared_ptr<const Animation2D>> animations) {
	m_entries.reserve(animations.size());
	for (auto &animation: animations) {
		if (!animation || !std::isfinite(animation->duration()) ||
			animation->duration() < 0)
			throw std::invalid_argument(
				"Timeline entries require finite non-negative durations");
		const double offset = mode == Mode::sequence ? m_duration : 0;
		m_duration = std::max(m_duration, offset + animation->duration());
		if (!std::isfinite(m_duration))
			throw std::invalid_argument("Timeline duration overflow");
		m_entries.push_back({offset, std::move(animation)});
	}
}

void Timeline2D::sample(double time) const {
	if (!std::isfinite(time))
		return;
	for (const auto &entry: m_entries) {
		if (time < entry.offset)
			break;
		entry.animation->sample(
			std::min(time - entry.offset, entry.animation->duration()));
	}
}

void AnimationPlayer2D::play(std::shared_ptr<const Animation2D> animation) {
	const auto serial = m_serial + 1;
	stop();
	if (m_serial != serial || !animation ||
		!std::isfinite(animation->duration()) || animation->duration() < 0)
		return;
	m_animation = std::move(animation);
	m_paused	= false;
	seek(m_speed < 0 ? m_animation->duration() : 0);
}

void AnimationPlayer2D::set_speed(double speed) {
	if (std::isfinite(speed))
		m_speed = speed;
}

void AnimationPlayer2D::stop() {
	++m_serial;
	if (std::exchange(m_animation, {})) {
		auto callback = m_cancel;
		if (callback)
			callback();
	}
}

void AnimationPlayer2D::seek(double seconds) {
	if (auto animation = m_animation; animation && std::isfinite(seconds)) {
		m_time = std::clamp(seconds, 0., animation->duration());
		animation->sample(m_time);
	}
}

void AnimationPlayer2D::advance(double delta) {
	const double step	   = delta * m_speed;
	auto		 animation = m_animation;
	if (!animation || m_paused || !std::isfinite(step))
		return;
	const auto serial	= m_serial;
	const auto duration = animation->duration();
	if (m_loop && duration > 0) {
		double position =
			std::fmod(m_time + std::fmod(step, duration), duration);
		seek(position < 0 ? position + duration : position);
		return;
	}
	seek(std::clamp(m_time + step, 0., duration));
	if (serial != m_serial)
		return;
	if (duration == 0 || (step > 0 && m_time >= duration) ||
		(step < 0 && m_time <= 0)) {
		m_animation.reset();
		auto callback = m_complete;
		if (callback)
			callback();
	}
}

bool AnimationStateMachine2D::add_state(
	std::string name, std::shared_ptr<const Animation2D> animation, bool loop) {
	return animation &&
		   m_states.emplace(std::move(name), State{std::move(animation), loop})
			   .second;
}

void AnimationStateMachine2D::add_transition(std::string from, std::string to,
											 std::function<bool()> ready) {
	if (ready)
		m_edges.push_back({std::move(from), std::move(to), std::move(ready)});
}

bool AnimationStateMachine2D::set_state(std::string_view name) {
	auto	  *player = dynamic_cast<AnimationPlayer2D *>(m_player.get());
	const auto found  = m_states.find(std::string(name));
	if (!player || found == m_states.end())
		return false;
	m_state = found->first;
	player->set_loop(found->second.loop);
	player->play(found->second.animation);
	return true;
}

void AnimationStateMachine2D::on_update(float) {
	const auto count = m_edges.size();
	for (std::size_t index = 0; index < count; ++index) {
		if (m_edges[index].from != m_state)
			continue;
		const auto edge = m_edges[index];
		if (edge.ready() && set_state(edge.to))
			break;
	}
}
