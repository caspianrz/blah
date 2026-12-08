#pragma once

#include <noon/input.h>
#include <noon/scene2d.h>

namespace Noon {
	enum class EventType2D {
		move,
		press,
		release,
		click,
		double_click,
		drag,
		scroll,
		enter,
		leave,
		cancel,
		focus,
		blur,
		key_down,
		key_up,
		text,
		composition
	};
	enum class EventPhase2D { capture, target, bubble };

	struct Event2D {
		EventType2D		 type;
		EventPhase2D	 phase = EventPhase2D::target;
		Vec2			 screen{0};
		Vec2			 world{0};
		Vec2			 local{0};
		Vec2			 scroll{0};
		MouseButton		 button = MouseButton::None;
		Key				 key	= Key::Unknown;
		std::string_view text;
		int				 composition_start	= 0;
		int				 composition_length = 0;
		i64				 touch_device		= 0;
		i64				 touch_contact		= 0;
		bool			 touch				= false;
		ObjectHandle2D	 target;
		bool			 shift	 = false;
		bool			 control = false;
		bool			 handled = false;
		void			 consume() {
			handled = true;
		}
	};
	using PointerEvent = Event2D;

	class Interactive2D : public Object2D {
	  public:
		explicit Interactive2D(Rectf bounds = {}) : m_bounds(bounds) {
		}
		void set_hit_bounds(Rectf bounds) {
			m_bounds = bounds;
			invalidate_bounds();
		}
		void set_hit_circle(Vec2 center, float radius);
		void set_hit_test(std::function<bool(Vec2)> test) {
			m_hit = std::move(test);
		}
		void set_focusable(bool value) {
			m_focusable = value;
		}
		void set_pointer_capture(bool value) {
			m_capture = value;
		}
		void set_input_enabled(bool value) {
			m_input = value;
		}
		void on_click(std::function<void(const PointerEvent &)> callback) {
			m_on_click = std::move(callback);
		}
		virtual bool		 hit_test(Vec2 local) const;
		std::optional<Rectf> local_bounds() const override {
			return m_bounds;
		}

	  protected:
		virtual void on_event(Event2D &event);

	  private:
		friend class Scene2D;
		Rectf									  m_bounds;
		std::function<bool(Vec2)>				  m_hit;
		std::function<void(const PointerEvent &)> m_on_click;
		bool									  m_focusable = false;
		bool									  m_capture	  = false;
		bool									  m_input	  = true;
	};

	class TextInput2D : public Interactive2D {
	  public:
		explicit TextInput2D(Rectf bounds = {});
		void			   set_text(std::string text);
		const std::string &text() const {
			return m_text;
		}
		std::size_t cursor() const {
			return m_cursor;
		}
		std::string_view composition() const {
			return m_composition;
		}
		std::pair<int, int> composition_range() const {
			return m_composition_range;
		}
		std::pair<std::size_t, std::size_t> selection() const;
		void								select_all();

	  protected:
		void on_event(Event2D &event) override;

	  private:
		std::string			m_text;
		std::string			m_composition;
		std::pair<int, int> m_composition_range{};
		std::size_t			m_cursor = 0;
		std::size_t			m_anchor = 0;
		void				replace_selection(std::string_view text);
	};
} // namespace Noon
