#pragma once

#include <blah_scene2d.h>

namespace Blah {
	class Flow2D : public Container2D {
	  public:
		enum class Axis { horizontal, vertical };
		enum class Align { start, center, end };
		struct Options {
			Axis  axis	= Axis::horizontal;
			Align align = Align::start;
			Vec2  spacing{0};
			Vec4  padding{0}; // left, top, right, bottom
			Vec2  minimum{0};
			Vec2  maximum{0}; // zero means unconstrained
			bool  wrap = false;
		};
		void set_layout(Options options);
		void invalidate_layout() {
			m_dirty = true;
		}
		void layout();
		Vec2 measure() const {
			return m_size;
		}
		std::optional<Rectf> local_bounds() const override {
			return Rectf(0, 0, m_size.x, m_size.y);
		}

	  protected:
		void on_update(float delta) override;

	  private:
		Options m_options;
		Vec2	m_size{0};
		bool	m_dirty = true;
	};
} // namespace Blah
