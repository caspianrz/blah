#pragma once

#include <noon/scene2d.h>

#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Noon {
	struct Node2D {
		u64 scene	   = 0;
		u32 slot	   = 0;
		u32 generation = 0;

		explicit operator bool() const {
			return scene != 0;
		}
		bool operator==(Node2D other) const {
			return scene == other.scene && slot == other.slot &&
				   generation == other.generation;
		}
		bool operator!=(Node2D other) const {
			return !(*this == other);
		}
	};

	struct Transform2D {
		Vec2  position{0};
		float rotation = 0;
		Vec2  scale{1};
		Vec2  pivot{0};
		Vec2  origin{0};
	};

	struct SceneStats2D {
		std::size_t node_count			   = 0;
		std::size_t dirty_nodes			   = 0;
		u64			transform_updates	   = 0;
		u64			dirty_traversal_visits = 0;
	};

	// Owns stable objects and keeps transform data dense.
	class SceneStorage2D {
	  public:
		SceneStorage2D();
		Node2D key(u32 slot, u32 generation) const {
			return {m_id, slot, generation};
		}
		SceneStorage2D(const SceneStorage2D &)			  = delete;
		SceneStorage2D &operator=(const SceneStorage2D &) = delete;

		void   reserve(std::size_t count);
		Node2D create_node(std::string name = {}, Node2D parent = {});
		bool   destroy_node(Node2D node);
		void   own(Node2D node, std::unique_ptr<Object2D> object) {
			m_slots[node.slot].object = std::move(object);
		}
		Object2D *object(Node2D node) const {
			return contains(node) ? m_slots[node.slot].object.get() : nullptr;
		}

		bool			 contains(Node2D node) const;
		std::string_view name(Node2D node) const;
		bool			 set_name(Node2D node, std::string name);

		Node2D parent(Node2D node) const;
		Node2D first_child(Node2D node) const;
		Node2D next_sibling(Node2D node) const;
		Node2D last_child(Node2D node) const {
			return contains(node) ? handle(m_slots[node.slot].last) : Node2D{};
		}
		Node2D previous_sibling(Node2D node) const {
			return contains(node) ? handle(m_slots[node.slot].previous)
								  : Node2D{};
		}

		// keep_world fails if the new parent cannot be inverted or the
		// resulting local transform cannot be represented as
		// position/rotation/scale.
		bool reparent(Node2D node, Node2D parent, Reparent2D mode);
		bool set_transform(Node2D node, const Transform2D &transform);
		std::optional<Transform2D> transform(Node2D node) const;
		std::optional<Mat3>		   local_matrix(Node2D node);
		std::optional<Mat3>		   world_matrix(Node2D node);
		std::optional<Mat3>		   inverse_world_matrix(Node2D node);
		std::optional<Vec2>		   local_to_world(Node2D node, Vec2 point);
		std::optional<Vec2>		   world_to_local(Node2D node, Vec2 point);

		bool		 set_visible(Node2D node, bool visible);
		bool		 set_enabled(Node2D node, bool enabled);
		bool		 visible(Node2D node, bool inherited = true);
		bool		 enabled(Node2D node, bool inherited = true);
		void		 update();
		SceneStats2D stats() const;

	  private:
		static constexpr u32 none = std::numeric_limits<u32>::max();
		enum Dirty : unsigned {
			local_dirty = 1,
			world_dirty = 2,
			state_dirty = 4
		};

		struct Slot {
			std::unique_ptr<Object2D> object;
			u32						  generation = 1;
			u32						  index		 = none;
			u32						  parent	 = none;
			u32						  first		 = none;
			u32						  last		 = none;
			u32						  next		 = none;
			u32						  previous	 = none;
		};

		struct Data {
			Transform2D transform;
			Mat3		local{1};
			Mat3		world{1};
			u32			slot		   = none;
			u32			pending_index  = none;
			unsigned	dirty		   = 0;
			bool		visible		   = true;
			bool		enabled		   = true;
			bool		world_visible  = true;
			bool		world_enabled  = true;
			bool		world_singular = false;
		};

		static std::size_t		 next_capacity(std::size_t capacity,
											   std::size_t required);
		const u64				 m_id;
		u32						 m_root		  = none;
		u32						 m_last_root  = none;
		u32						 m_free		  = none;
		std::size_t				 m_free_count = 0;
		std::vector<Slot>		 m_slots;
		std::vector<Data>		 m_data;
		std::vector<std::string> m_names;
		std::vector<u32>		 m_pending;
		std::vector<u32>		 m_path;
		SceneStats2D			 m_stats;

		Node2D handle(u32 slot) const;
		Data  &data(u32 slot) {
			return m_data[m_slots[slot].index];
		}
		const Data &data(u32 slot) const {
			return m_data[m_slots[slot].index];
		}
		Node2D create(std::string name, u32 parent);
		bool   reserve_create(std::size_t count);
		void   link(u32 slot, u32 parent);
		void   unlink(u32 slot);
		void   erase_leaf(u32 slot);
		void   mark(u32 root, unsigned flags);
		void   enqueue(Data &node, unsigned flags);
		void   dequeue(Data &node);
		void   resolve(u32 slot);
		void   recompute(u32 slot);
	};
} // namespace Noon
