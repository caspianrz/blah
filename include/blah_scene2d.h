#pragma once

#include <blah_graphics.h>
#include <blah_math.h>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Blah {
	class Object2D;
	class Scene2D;
	class SceneManager;
	class SceneStorage2D;
	class Camera2D;
	class RenderContext2D;
	class Batch;
	class Flow2D;
	class PostProcess;
	class Interactive2D;
	struct Event2D;

	enum class Reparent2D { keep_local, keep_world };

	class ObjectHandle2D {
	  public:
		Object2D *get() const;
		bool	  valid() const {
			return get() != nullptr;
		}
		explicit operator bool() const {
			return valid();
		}

	  private:
		friend class Scene2D;
		friend class Object2D;
		std::weak_ptr<Scene2D *> m_owner;
		u32						 m_slot		  = 0;
		u32						 m_generation = 0;
	};

	class Object2D {
	  public:
		Object2D();
		virtual ~Object2D();
		Object2D(const Object2D &)			  = delete;
		Object2D &operator=(const Object2D &) = delete;

		template<class T, class... Args>
		T &create(Args &&...args) {
			auto  object = std::make_unique<T>(std::forward<Args>(args)...);
			auto &result = *object;
			adopt(std::move(object), 0);
			return result;
		}

		// During traversal, destruction is deferred until the outermost pass
		// ends.
		bool destroy();
		// Reparenting stays within this scene. During traversal, true means
		// the operation was queued and will be revalidated when applied.
		// Use Scene2D::defer to create children from traversal callbacks.
		bool		   reparent(Object2D  &parent,
								Reparent2D mode = Reparent2D::keep_local);
		ObjectHandle2D handle() const;
		Scene2D		  *scene() const {
			return m_scene;
		}
		Object2D *parent() const;
		Object2D *first_child() const;
		Object2D *next_sibling() const;
		Object2D *find_child(std::string_view name) const;
		// Preorder traversal bounded to this object's subtree.
		Object2D *next_descendant(const Object2D &within) const;
		Object2D *find_descendant(std::string_view name) const;

		template<class T>
		T *find_child() const {
			for (auto *child = first_child(); child;
				 child		 = child->next_sibling())
				if (auto *match = dynamic_cast<T *>(child))
					return match;
			return nullptr;
		}

		void			 set_name(std::string name);
		std::string_view name() const;
		void			 set_tag(std::string tag) {
			m_tag = std::move(tag);
		}
		std::string_view tag() const {
			return m_tag;
		}
		void set_position(Vec2 value);
		void set_rotation(float radians);
		void set_scale(Vec2 value);
		// Pivot is the local point placed at position before origin offset.
		void set_pivot(Vec2 value);
		// Origin offsets geometry in local units before the pivot transform.
		void  set_origin(Vec2 value);
		Vec2  position() const;
		float rotation() const;
		Vec2  scale() const;
		Vec2  pivot() const;
		Vec2  origin() const;
		void  move(Vec2 offset) {
			set_position(position() + offset);
		}
		void rotate(float radians) {
			set_rotation(rotation() + radians);
		}
		Mat3				local_matrix() const;
		Mat3				world_matrix() const;
		Vec2				local_to_world(Vec2 value) const;
		std::optional<Vec2> world_to_local(Vec2 value) const;

		void  set_visible(bool value);
		void  set_enabled(bool value);
		void  set_opacity(float value);
		bool  visible(bool inherited = true) const;
		bool  enabled(bool inherited = true) const;
		float opacity(bool inherited = true) const;

		virtual std::optional<Rectf> local_bounds() const {
			return {};
		}
		std::optional<Rectf> world_bounds() const;
		std::optional<Rectf> subtree_bounds() const;

	  protected:
		// Call after changes to local geometry used by local_bounds().
		void		 invalidate_bounds();
		virtual void on_added() {
		}
		virtual void on_removed() {
		}
		virtual void on_update(float) {
		}
		virtual void on_destroy() {
		}
		void adopt(std::unique_ptr<Object2D> object, int32_t layer);

	  private:
		friend class Scene2D;
		friend class Layers2D;
		Scene2D	   *m_scene		 = nullptr;
		u32			m_slot		 = 0;
		u32			m_generation = 0;
		int32_t		m_layer		 = 0;
		float		m_opacity	 = 1;
		bool		m_destroying = false;
		std::string m_tag;
		struct Detached;
		std::unique_ptr<Detached>	 m_initial;
		mutable std::optional<Rectf> m_subtree_cache;
		mutable bool				 m_bounds_dirty	   = true;
		mutable bool				 m_bounds_complete = true;
		void						 invalidate_ancestor_bounds();
		void						 refresh_subtree_bounds() const;
		Detached					&initial();
	};

	class Container2D : public Object2D {};

	using LayerIndex = int32_t;
	enum class LayerSort {
		insertion,
		x_ascending,
		x_descending,
		y_ascending,
		y_descending,
		custom
	};

	struct Layer2D {
		LayerIndex index	   = 0;
		bool	   visible	   = true;
		bool	   enabled	   = true;
		bool	   interactive = true;
		float	   alpha	   = 1;
		LayerSort  sort		   = LayerSort::insertion;

	  private:
		friend class Layers2D;
		friend class Scene2D;
		friend class Object2D;
		std::vector<Object2D *> members;
		std::vector<Object2D *> ordered;
		struct SortEntry {
			Object2D   *object;
			float		coordinate;
			std::size_t insertion_order;
		};
		std::vector<SortEntry>									sort_entries;
		std::function<bool(const Object2D &, const Object2D &)> compare;
		bool													dirty = true;
	};

	class Layers2D : public Container2D {
	  public:
		Layers2D();
		template<class T, class... Args>
		T &create_at(LayerIndex index, Args &&...args) {
			auto  object = std::make_unique<T>(std::forward<Args>(args)...);
			auto &result = *object;
			adopt(std::move(object), index);
			return result;
		}

		// Mutations requested during traversal are queued and revalidated.
		// A true return from a queued mutation reports acceptance.
		bool create_layer(LayerIndex index);
		// Only empty non-default layers can be removed. Clearing destroys their
		// subtrees.
		bool					  remove_layer(LayerIndex index);
		bool					  clear_layer(LayerIndex index);
		bool					  has_layer(LayerIndex index) const;
		std::optional<LayerIndex> get_layer(const Object2D &object) const;
		bool					  set_layer(Object2D &object, LayerIndex index);
		// Moving requires an unused destination. Merging appends source
		// members.
		bool		move_layer(LayerIndex source, LayerIndex destination);
		bool		swap_layers(LayerIndex first, LayerIndex second);
		bool		merge_layers(LayerIndex source, LayerIndex destination);
		std::size_t layer_count() const {
			return m_layers.size();
		}
		std::vector<LayerIndex>		layer_indices() const;
		std::vector<ObjectHandle2D> layer_objects(LayerIndex index) const;
		const Layer2D			   *layer(LayerIndex index) const;
		bool set_layer_visible(LayerIndex index, bool value);
		bool set_layer_enabled(LayerIndex index, bool value);
		bool set_layer_interactive(LayerIndex index, bool value);
		bool set_layer_alpha(LayerIndex index, float value);
		// Automatic sort uses parent-local position. Manual order breaks ties.
		bool set_layer_sort(LayerIndex index, LayerSort sort);
		bool set_layer_comparator(
			LayerIndex												index,
			std::function<bool(const Object2D &, const Object2D &)> compare);
		bool invalidate_layer_sort(LayerIndex index);
		bool move_above(Object2D &object, const Object2D &reference);
		bool move_below(Object2D &object, const Object2D &reference);
		bool move_to_front(Object2D &object);
		bool move_to_back(Object2D &object);

	  private:
		friend class Scene2D;
		friend class Object2D;
		std::map<LayerIndex, Layer2D> m_layers;
		bool						  mutable_layers() const;
		bool	 defer_layer(std::function<void(Layers2D &)> operation);
		Layer2D &ensure(LayerIndex index);
		void	 attach(Object2D &object, LayerIndex index);
		void	 detach(Object2D &object);
		bool reorder(Object2D &object, const Object2D *reference, bool above);
		const std::vector<Object2D *> &ordered(Layer2D &layer);
	};

	struct SceneStatistics2D {
		std::size_t objects				  = 0;
		std::size_t updated_objects		  = 0;
		std::size_t drawables			  = 0;
		std::size_t culled_objects		  = 0;
		std::size_t layer_sorts			  = 0;
		std::size_t deferred_destructions = 0;
		std::size_t layout_updates		  = 0;
		std::size_t culled_subtrees		  = 0;
		u64			transform_updates	  = 0;
		std::size_t active_layers		  = 0;
		std::size_t active_animations	  = 0;
		std::size_t tilemap_chunks		  = 0;
		std::size_t active_particles	  = 0;
		std::size_t render_commands		  = 0;
		i64			draw_calls			  = 0;
		i64			batch_flushes		  = 0;
		i64			vertices			  = 0;
		i64			indices				  = 0;
		double		update_ms			  = 0;
		double		render_ms			  = 0;
	};

	class Scene2D : public Layers2D {
	  public:
		explicit Scene2D(int width = 320, int height = 180);
		~Scene2D() override;
		void update(float delta);
		void defer(std::function<void(Scene2D &)> operation);
		void resize(int width, int height);
		Vec2 resolution() const {
			return m_resolution;
		}
		Camera2D &camera() const {
			return *m_camera;
		}
		void set_background(Color color) {
			m_background = color;
		}
		Color background() const {
			return m_background;
		}
		void set_clear(bool value) {
			m_clear = value;
		}
		void set_pixel_snap(bool value) {
			m_pixel_snap = value;
		}
		void set_post_process(Vector<MaterialRef> passes);
		void render(const TargetRef &target = {}, Camera2D *camera = nullptr);
		bool dispatch(Event2D event, Vec2 target_size,
					  Camera2D *camera = nullptr);
		void cancel_input();
		bool wants_text_input() const;
		void submit(Batch &batch, const Mat3 &world_to_pixels, Rectf viewport);
		const SceneStatistics2D &statistics() const {
			return m_statistics;
		}
		void set_profiling(bool enabled) {
			m_profile = enabled;
		}

	  protected:
		virtual void on_create() {
		}
		virtual void on_enter() {
		}
		virtual void on_exit() {
		}
		virtual void on_pause() {
		}
		virtual void on_resume() {
		}
		virtual void on_resize(int, int) {
		}
		virtual void on_transition_in_begin() {
		}
		virtual void on_transition_in_end() {
		}
		virtual void on_transition_out_begin() {
		}
		virtual void on_transition_out_end() {
		}

	  private:
		friend class Object2D;
		friend class ObjectHandle2D;
		friend class Layers2D;
		friend class SceneManager;
		friend class Flow2D;
		class Pass;
		std::unique_ptr<SceneStorage2D>			   m_storage;
		std::shared_ptr<Scene2D *>				   m_lifetime;
		std::unique_ptr<Batch>					   m_batch;
		std::unique_ptr<PostProcess>			   m_effects;
		Vector<MaterialRef>						   m_passes;
		TargetRef								   m_effect_target;
		std::deque<std::function<void(Scene2D &)>> m_deferred;
		bool									   m_draining = false;
		std::vector<ObjectHandle2D>				   m_pending;
		Camera2D								  *m_camera = nullptr;
		Vec2									   m_resolution;
		Color				m_background = Color::transparent;
		std::optional<bool> m_clear;
		bool				m_pixel_snap   = false;
		bool				m_profile	   = false;
		bool				m_shutdown	   = false;
		unsigned			m_pass_depth   = 0;
		unsigned			m_adding_depth = 0;
		std::size_t			m_flow_count   = 0;
		SceneStatistics2D	m_statistics;
		bool				can_edit() const {
			return m_pass_depth == 0 && !m_shutdown;
		}
		Object2D *resolve(u32 slot, u32 generation) const;
		void adopt_child(Object2D &parent, std::unique_ptr<Object2D> object,
						 LayerIndex layer);
		void remove(Object2D &object);
		ObjectHandle2D m_focus;
		struct PointerState {
			ObjectHandle2D capture;
			ObjectHandle2D hover;
			ObjectHandle2D pressed;
			ObjectHandle2D last_click;
			double		   last_click_time = -1;
		};
		PointerState								m_mouse;
		std::map<std::pair<i64, i64>, PointerState> m_touches;
		void		   cancel_pointer(PointerState &pointer, Event2D event);
		void		   change_focus(Interactive2D *target);
		bool		   input_eligible(const Interactive2D *target) const;
		Interactive2D *hit_object(Object2D &object, Vec2 screen, Vec2 world,
								  const Mat3 &matrix, const Camera2D &camera);
		void	  route(Interactive2D &target, Event2D &event, bool propagate);
		Object2D *resolve_child(Object2D &object, bool sibling) const;
		void	  drain();
		void	  render_to(const TargetRef &target, Camera2D *selected,
							bool default_clear);
		void	  submit_view(Batch &batch, const Mat3 &matrix, Rectf viewport,
							  const Camera2D *camera, bool snap);
		struct DrawFrame;
		std::vector<DrawFrame> m_draw_frames;
		void				   draw_graph(RenderContext2D &context);
		void draw_content(Object2D &object, RenderContext2D &context,
						  float opacity, Mat3 matrix);
	};
} // namespace Blah
