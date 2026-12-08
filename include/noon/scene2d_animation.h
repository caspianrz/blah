#pragma once

#include <noon/ease.h>
#include <noon/scene2d_render.h>
#include <stdexcept>

namespace Noon {
	class Animation2D {
	  public:
		virtual ~Animation2D()					 = default;
		virtual double duration() const			 = 0;
		virtual void   sample(double time) const = 0;
	};

	class AnimationTrack2D : public Animation2D {
	  public:
		template<class V>
		struct Keyframe {
			double time;
			V	   value;
			Easer  easing = Ease::linear;
		};

		// The optional interpolator can implement shortest-arc rotation or a
		// user-defined value type. Otherwise floating-point and vector values
		// interpolate linearly, colors interpolate by channel, others step.
		template<class T, class V>
		static std::shared_ptr<const AnimationTrack2D>
		bind(ObjectHandle2D			  target, void (T::*setter)(V),
			 std::vector<Keyframe<V>> keys,
			 std::function<V(const V &, const V &, float)> interpolate = {}) {
			if (keys.empty() || !std::isfinite(keys.front().time) ||
				keys.front().time < 0)
				throw std::invalid_argument(
					"Animation tracks require finite non-negative key times");
			for (std::size_t i = 1; i < keys.size(); ++i)
				if (!std::isfinite(keys[i].time) ||
					keys[i].time <= keys[i - 1].time)
					throw std::invalid_argument(
						"Animation track keys must be strictly increasing");
			const auto duration = keys.back().time;
			auto apply = [target, setter, keys = std::move(keys),
						  interpolate = std::move(interpolate)](double time) {
				auto *object = dynamic_cast<T *>(target.get());
				if (!object)
					return;
				const auto end = std::upper_bound(
					keys.begin(), keys.end(), time,
					[](double at, const auto &key) { return at < key.time; });
				if (end == keys.begin() || end == keys.end()) {
					(object->*setter)(
						(end == keys.begin() ? keys.front() : keys.back())
							.value);
					return;
				}
				const auto &start = *std::prev(end);
				const float position =
					float((time - start.time) / (end->time - start.time));
				const float progress =
					start.easing ? start.easing(position) : position;
				(object->*setter)(
					interpolate ? interpolate(start.value, end->value, progress)
								: mix(start.value, end->value, progress));
			};
			return std::shared_ptr<const AnimationTrack2D>(
				new AnimationTrack2D(duration, std::move(apply)));
		}

		double duration() const override {
			return m_duration;
		}
		void sample(double time) const override {
			if (std::isfinite(time))
				m_apply(time);
		}

	  protected:
		AnimationTrack2D(double duration, std::function<void(double)> apply) :
			m_duration(duration), m_apply(std::move(apply)) {
		}

	  private:
		double						m_duration;
		std::function<void(double)> m_apply;
		template<class T>
		static T mix(T a, T b, float t) {
			if constexpr (std::is_floating_point_v<T> ||
						  std::is_same_v<T, Vec2> || std::is_same_v<T, Vec4> ||
						  std::is_same_v<T, glm::vec3>)
				return a + (b - a) * t;
			else if constexpr (std::is_same_v<T, Color>) {
				auto channel = [t](u8 a, u8 b) {
					return u8(
						std::clamp(std::round(a + (b - a) * t), 0.f, 255.f));
				};
				return Color(channel(a.r, b.r), channel(a.g, b.g),
							 channel(a.b, b.b), channel(a.a, b.a));
			} else
				return t < 1 ? a : b;
		}
	};

	class Tween2D {
	  public:
		template<class T, class V>
		static std::shared_ptr<const AnimationTrack2D>
		bind(ObjectHandle2D object, void (T::*setter)(V), V from, V to,
			 double duration, Easer easing = Ease::linear) {
			if (!std::isfinite(duration) || duration < 0)
				throw std::invalid_argument(
					"Tween duration must be finite and non-negative");
			if (duration == 0)
				return AnimationTrack2D::bind(object, setter, {{0, to}});
			return AnimationTrack2D::bind(object, setter,
										  {{0, from, easing}, {duration, to}});
		}
	};

	class Timeline2D : public Animation2D {
	  public:
		enum class Mode { sequence, parallel };
		Timeline2D(Mode											   mode,
				   std::vector<std::shared_ptr<const Animation2D>> animations);
		double duration() const override {
			return m_duration;
		}
		void sample(double time) const override;

	  private:
		struct Entry {
			double							   offset;
			std::shared_ptr<const Animation2D> animation;
		};
		std::vector<Entry> m_entries;
		double			   m_duration = 0;
	};

	class AnimationPlayer2D : public Object2D, public Animatable2D {
	  public:
		void play(std::shared_ptr<const Animation2D> animation);
		void set_speed(double speed);
		void set_loop(bool value) {
			m_loop = value;
		}
		void pause(bool paused = true) override {
			m_paused = paused;
		}
		void stop() override;
		void seek(double seconds) override;
		void advance(double seconds) override;
		void on_complete(std::function<void()> callback) {
			m_complete = std::move(callback);
		}
		void on_cancel(std::function<void()> callback) {
			m_cancel = std::move(callback);
		}
		bool playing() const {
			return bool(m_animation);
		}
		double time() const {
			return m_time;
		}

	  private:
		std::shared_ptr<const Animation2D> m_animation;
		std::function<void()>			   m_complete;
		std::function<void()>			   m_cancel;
		double							   m_time = 0, m_speed = 1;
		bool							   m_loop = false, m_paused = false;
		u64								   m_serial = 0;
	};

	class AnimationStateMachine2D : public Object2D {
	  public:
		void set_player(AnimationPlayer2D &player) {
			m_player = player.handle();
		}
		bool			 add_state(std::string						  name,
								   std::shared_ptr<const Animation2D> animation,
								   bool								  loop = false);
		void			 add_transition(std::string from, std::string to,
										std::function<bool()> ready);
		bool			 set_state(std::string_view name);
		std::string_view state() const {
			return m_state;
		}

	  protected:
		void on_update(float delta) override;

	  private:
		struct State {
			std::shared_ptr<const Animation2D> animation;
			bool							   loop;
		};
		struct Edge {
			std::string			  from, to;
			std::function<bool()> ready;
		};
		std::unordered_map<std::string, State> m_states;
		std::vector<Edge>					   m_edges;
		std::string							   m_state;
		ObjectHandle2D						   m_player;
	};
} // namespace Noon
