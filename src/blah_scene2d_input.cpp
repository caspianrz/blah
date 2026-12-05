#include <blah_app.h>
#include <blah_geometry.h>
#include <blah_scene2d_input.h>

using namespace Blah;

void Interactive2D::set_hit_circle(Vec2 center, float radius) {
	m_hit = [center, radius](Vec2 point) {
		return Math::contains(Circlef(center, radius), point);
	};
}

bool Interactive2D::hit_test(Vec2 point) const {
	return m_hit ? m_hit(point)
				 : m_bounds.w > 0 && m_bounds.h > 0 &&
					   Math::contains(m_bounds, point);
}

void Interactive2D::on_event(Event2D &event) {
	if (event.phase == EventPhase2D::target &&
		event.type == EventType2D::click && m_on_click) {
		auto callback = m_on_click;
		callback(event);
		event.consume();
	}
}

namespace {
	bool continuation(char byte) {
		return (static_cast<unsigned char>(byte) & 0xC0) == 0x80;
	}

	std::size_t previous(const std::string &value, std::size_t cursor) {
		if (cursor)
			while (--cursor && continuation(value[cursor])) {
			}
		return cursor;
	}

	std::size_t next(const std::string &value, std::size_t cursor) {
		if (cursor < value.size())
			while (++cursor < value.size() && continuation(value[cursor])) {
			}
		return cursor;
	}
} // namespace

TextInput2D::TextInput2D(Rectf bounds) : Interactive2D(bounds) {
	set_focusable(true);
}

void TextInput2D::set_text(std::string text) {
	m_text	 = std::move(text);
	m_cursor = m_anchor = m_text.size();
	m_composition.clear();
	m_composition_range = {};
}

std::pair<std::size_t, std::size_t> TextInput2D::selection() const {
	return {std::min(m_anchor, m_cursor), std::max(m_anchor, m_cursor)};
}

void TextInput2D::select_all() {
	m_anchor = 0;
	m_cursor = m_text.size();
}

void TextInput2D::replace_selection(std::string_view value) {
	const auto range = selection();
	m_text.replace(range.first, range.second - range.first,
				   value.data() ? value.data() : "", value.size());
	m_cursor = m_anchor = range.first + value.size();
}

void TextInput2D::on_event(Event2D &event) {
	Interactive2D::on_event(event);
	if (event.phase != EventPhase2D::target || event.handled)
		return;
	if (event.type == EventType2D::composition) {
		m_composition		= event.text;
		m_composition_range = {event.composition_start,
							   event.composition_length};
		event.consume();
		return;
	}
	if (event.type == EventType2D::blur || event.type == EventType2D::text) {
		m_composition.clear();
		m_composition_range = {};
	}
	if (event.type == EventType2D::text) {
		replace_selection(event.text);
		event.consume();
		return;
	}
	if (event.type != EventType2D::key_down)
		return;
	const auto range = selection();
	if (event.control && event.key == Key::A) {
		select_all();
	} else if (event.control && event.key == Key::V) {
		if (App::is_running())
			replace_selection(Input::get_clipboard().cstr());
	} else if (event.control && (event.key == Key::C || event.key == Key::X)) {
		if (App::is_running() && range.first != range.second) {
			Input::set_clipboard(String(m_text.data() + range.first,
										m_text.data() + range.second));
			if (event.key == Key::X)
				replace_selection({});
		}
	} else if (event.key == Key::Backspace || event.key == Key::Delete) {
		if (m_anchor == m_cursor)
			m_anchor = event.key == Key::Backspace ? previous(m_text, m_cursor)
												   : next(m_text, m_cursor);
		replace_selection({});
	} else {
		switch (event.key) {
			case Key::Left:
				m_cursor = !event.shift && range.first != range.second
							   ? range.first
							   : previous(m_text, m_cursor);
				break;
			case Key::Right:
				m_cursor = !event.shift && range.first != range.second
							   ? range.second
							   : next(m_text, m_cursor);
				break;
			case Key::Home:
				m_cursor = 0;
				break;
			case Key::End:
				m_cursor = m_text.size();
				break;
			default:
				return;
		}
		if (!event.shift)
			m_anchor = m_cursor;
	}
	event.consume();
}
