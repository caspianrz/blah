#pragma once

#include <blah_scene2d.h>
#include <chrono>
#include <deque>

namespace Blah {
	class SceneHandle {
	  public:
		SceneHandle() = default;
		Scene2D *get() const;
		bool	 valid() const {
			return get() != nullptr;
		}
		explicit operator bool() const {
			return valid();
		}

	  private:
		friend class SceneManager;
		explicit SceneHandle(ObjectHandle2D handle) :
			m_root(std::move(handle)) {
		}
		ObjectHandle2D m_root;
	};

	struct SceneOptions {
		bool transparent  = false;
		bool update_below = false;
		bool input_below  = false;
	};

	enum class TransitionDirection2D { left, right, up, down };
	enum class TransitionUpdate2D { incoming, both, frozen };
	enum class TransitionInput2D { blocked, incoming };
	enum class TransitionCapture2D { live, still };

	struct TransitionOptions {
		float						duration = .25f;
		std::function<float(float)> easing;
		Color						color	 = Color::black;
		TransitionUpdate2D			update	 = TransitionUpdate2D::incoming;
		TransitionInput2D			input	 = TransitionInput2D::blocked;
		TransitionCapture2D			outgoing = TransitionCapture2D::live;
		TransitionCapture2D			incoming = TransitionCapture2D::live;
	};

	struct TransitionContext2D {
		TextureRef outgoing;
		TextureRef incoming;
		float	   progress;
		float	   eased;
		float	   elapsed;
		float	   duration;
		Rectf	   viewport;
		Vec2	   resolution;
		TargetRef  target;
		Batch	  &batch;
	};

	class Transition2D {
	  public:
		explicit Transition2D(TransitionOptions options = {}) :
			m_options(std::move(options)) {
		}
		virtual ~Transition2D()										  = default;
		virtual void			 render(TransitionContext2D &context) = 0;
		const TransitionOptions &options() const {
			return m_options;
		}

		static std::unique_ptr<Transition2D> instant();
		static std::unique_ptr<Transition2D> fade(float duration);
		static std::unique_ptr<Transition2D> fade(TransitionOptions options);
		static std::unique_ptr<Transition2D> crossfade(float duration);
		static std::unique_ptr<Transition2D>
		crossfade(TransitionOptions options);
		static std::unique_ptr<Transition2D>
		slide(TransitionDirection2D direction, float duration);
		static std::unique_ptr<Transition2D>
		slide(TransitionDirection2D direction, TransitionOptions options);
		static std::unique_ptr<Transition2D>
		wipe(TransitionDirection2D direction, TransitionOptions options = {});
		static std::unique_ptr<Transition2D>
		zoom(TransitionOptions options = {});
		static std::unique_ptr<Transition2D>
		pixelate(TransitionOptions options = {});
		static std::unique_ptr<Transition2D>
		dissolve(TransitionOptions options = {});
		static std::unique_ptr<Transition2D> shader(const ShaderRef &shader,
													float			 duration);
		static std::unique_ptr<Transition2D> shader(const ShaderRef	 &shader,
													TransitionOptions options);

	  private:
		TransitionOptions m_options;
	};

	struct SceneManagerStatistics {
		std::size_t stack_size			 = 0;
		std::size_t active_scenes		 = 0;
		std::size_t suspended_scenes	 = 0;
		std::size_t active_transitions	 = 0;
		std::size_t intermediate_targets = 0;
		std::size_t deferred_operations	 = 0;
		double		update_ms			 = 0;
		double		render_ms			 = 0;
	};

	class SceneManager {
	  public:
		SceneManager();
		~SceneManager();
		SceneManager(const SceneManager &)			  = delete;
		SceneManager &operator=(const SceneManager &) = delete;

		// Pending scenes have a valid handle immediately. Stack indices are
		// evaluated when each operation executes, in FIFO order.
#define BLAH_SCENE_OPERATION(method)                                           \
	template<class T, class... Args>                                           \
	SceneHandle method(Args &&...args) {                                       \
		return enqueue(Operation::method,                                      \
					   std::make_unique<T>(std::forward<Args>(args)...), {},   \
					   {});                                                    \
	}                                                                          \
	template<class T, class... Args>                                           \
	SceneHandle method(SceneOptions options, Args &&...args) {                 \
		return enqueue(Operation::method,                                      \
					   std::make_unique<T>(std::forward<Args>(args)...),       \
					   options, {});                                           \
	}                                                                          \
	template<class T, class... Args>                                           \
	SceneHandle method(std::unique_ptr<Transition2D> transition,               \
					   Args &&...args) {                                       \
		return enqueue(Operation::method,                                      \
					   std::make_unique<T>(std::forward<Args>(args)...), {},   \
					   std::move(transition));                                 \
	}                                                                          \
	template<class T, class... Args>                                           \
	SceneHandle method(SceneOptions					 options,                  \
					   std::unique_ptr<Transition2D> transition,               \
					   Args &&...args) {                                       \
		return enqueue(Operation::method,                                      \
					   std::make_unique<T>(std::forward<Args>(args)...),       \
					   options, std::move(transition));                        \
	}
		BLAH_SCENE_OPERATION(push)
		BLAH_SCENE_OPERATION(replace)
		BLAH_SCENE_OPERATION(reset)
#undef BLAH_SCENE_OPERATION

		void pop(std::unique_ptr<Transition2D> transition = {});
		void swap(std::size_t first, std::size_t second,
				  std::unique_ptr<Transition2D> transition = {});
		void clear();
		// Cancelling commits the incoming stack and omits transition end hooks.
		void cancel_transition();
		// Releases registered scenes, queued commands, and compositor targets.
		void shutdown();
		void flush();
		bool dispatch(Event2D event, Vec2 target_size);
		void poll_input();
		void update(float delta);
		void render(const TargetRef &target = {});
		void resize(int width, int height);
		// Present the scene through a fixed logical raster at an integer
		// multiple. A zero size disables this; smaller windows use the regular
		// viewport.
		void  set_integer_presentation(Point raster_size);
		Point presentation_size(Point drawable_size) const;

		SceneHandle current() const;
		SceneHandle previous() const;
		SceneHandle at(std::size_t index) const;
		template<class T>
		SceneHandle find() const {
			for (std::size_t index = count(); index > 0; --index) {
				auto candidate = at(index - 1);
				if (dynamic_cast<T *>(candidate.get()))
					return candidate;
			}
			return {};
		}
		std::size_t count() const {
			return m_stack.size();
		}
		bool empty() const {
			return m_stack.empty();
		}
		bool transitioning() const {
			return m_active != nullptr;
		}
		SceneManagerStatistics statistics() const;

	  private:
		enum class Operation { push, pop, replace, reset, swap, clear };
		struct Entry {
			std::unique_ptr<Scene2D> scene;
			SceneOptions			 options;
			bool					 updating		 = true;
			bool					 receiving_input = false;
		};
		struct Command {
			Operation					  operation;
			std::unique_ptr<Scene2D>	  scene;
			SceneOptions				  options;
			std::unique_ptr<Transition2D> transition;
			std::size_t					  first	 = 0;
			std::size_t					  second = 0;
		};
		struct Active;
		struct Busy;
		std::deque<Command>					m_commands;
		std::vector<std::unique_ptr<Entry>> m_stack;
		std::vector<Entry *>				m_visible;
		std::unique_ptr<Active>				m_active;
		TargetRef							m_outgoing;
		TargetRef							m_incoming;
		TargetRef							m_present_target;
		std::unique_ptr<Batch>				m_present_batch;
		Point								m_raster_size{0, 0};
		Rectf								m_present_viewport;
		Point								m_drawable_size{0, 0};
		void								update_presentation(Point drawable);
		Vec2 presentation_pointer(Vec2 screen, Vec2 drawable) const;
		std::unique_ptr<Batch>				m_batch;
		bool								m_busy		 = false;
		bool								m_text_input = false;
		bool								m_shutdown	 = false;
		bool								m_cancel	 = false;
		int									m_width		 = 0;
		int									m_height	 = 0;
		double								m_update_ms	 = 0;
		double								m_render_ms	 = 0;
		SceneHandle enqueue(Operation op, std::unique_ptr<Scene2D> scene,
							SceneOptions				  options,
							std::unique_ptr<Transition2D> transition);
		void		queue(Command command);
		void		apply(Command command);
		void		finish(bool completed);
		void		refresh_update_policy();
		std::vector<Entry *> composition() const;
		std::vector<Entry *> stack_entries() const;
		void render_composition(const std::vector<Entry *> &composition,
								const TargetRef			   &target);
	};
} // namespace Blah
