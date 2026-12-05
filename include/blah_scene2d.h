#pragma once

#include <blah_common.h>
#include <blah_math.h>

#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Blah {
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
	};

	struct NodeOrder2D {
		int layer = 0;
		int order = 0;
	};

	enum class Reparent2D { keep_local, keep_world };
	enum class Destroy2D { subtree, promote_children, orphan_children };

	struct SceneStats2D {
		std::size_t node_count			   = 0;
		std::size_t dirty_nodes			   = 0;
		u64			transform_updates	   = 0;
		u64			dirty_traversal_visits = 0;
	};

	// Owns a 2D hierarchy and optional dense, typed component pools.
	class Scene2D {
	  public:
		Scene2D();
		Scene2D(const Scene2D &)			= delete;
		Scene2D &operator=(const Scene2D &) = delete;

		void   reserve(std::size_t count);
		Node2D create_node(std::string name = {}, Node2D parent = {});
		// Appends handles to caller-owned storage, returning false for an
		// invalid parent.
		bool create_nodes(std::size_t count, std::vector<Node2D> &out,
						  Node2D parent = {});
		bool destroy_node(Node2D node, Destroy2D policy = Destroy2D::subtree);
		std::size_t destroy_nodes(const std::vector<Node2D> &nodes,
								  Destroy2D policy = Destroy2D::subtree);

		bool			 contains(Node2D node) const;
		std::string_view name(Node2D node) const;
		bool			 set_name(Node2D node, std::string name);
		// Duplicate names are allowed. Returns the first match in hierarchy
		// preorder.
		Node2D find(std::string_view name) const;

		Node2D parent(Node2D node) const;
		Node2D first_root() const;
		Node2D first_child(Node2D node) const;
		Node2D next_sibling(Node2D node) const;
		// Returns the next node in preorder, including subsequent roots.
		Node2D next_node(Node2D node) const;

		// keep_world fails if the new parent cannot be inverted or the
		// resulting local transform cannot be represented as
		// position/rotation/scale.
		bool reparent(Node2D node, Node2D parent,
					  Reparent2D mode = Reparent2D::keep_local);
		bool set_transform(Node2D node, const Transform2D &transform);
		std::optional<Transform2D> transform(Node2D node) const;
		std::optional<Mat3>		   local_matrix(Node2D node);
		std::optional<Mat3>		   world_matrix(Node2D node);
		std::optional<Mat3>		   inverse_world_matrix(Node2D node);
		std::optional<Vec2>		   local_to_world(Node2D node, Vec2 point);
		std::optional<Vec2>		   world_to_local(Node2D node, Vec2 point);

		bool					   set_visible(Node2D node, bool visible);
		bool					   set_enabled(Node2D node, bool enabled);
		bool					   visible(Node2D node, bool inherited = true);
		bool					   enabled(Node2D node, bool inherited = true);
		bool					   set_order(Node2D node, NodeOrder2D order);
		std::optional<NodeOrder2D> order(Node2D node) const;

		void		 update();
		SceneStats2D stats() const;
		// Monotonically increasing within this scene, used for stable sort
		// ties.
		u64 creation_order(Node2D node) const;

		// One value per type per node. A returned pointer or component range
		// is valid until the next structural change to that component pool.
		template<class T>
		struct Component {
			Node2D node;
			T	   value;
		};

		template<class T>
		bool set_component(Node2D node, T value) {
			static_assert(std::is_nothrow_move_constructible_v<T> &&
							  std::is_nothrow_move_assignable_v<T>,
						  "Scene components must be nothrow movable");
			if (!contains(node))
				return false;
			const auto key	 = component_key<T>();
			auto	   found = m_components.find(key);
			if (found == m_components.end())
				found = m_components.emplace(key, std::make_unique<Pool<T>>())
							.first;
			auto	 &pool	= static_cast<Pool<T> &>(*found->second);
			const u32 index = pool.index_of(node.slot);
			if (index != none) {
				pool.values[index].value = std::move(value);
			} else {
				if (node.slot >= pool.indices.size())
					pool.indices.resize(std::size_t(node.slot) + 1, none);
				pool.values.push_back({node, std::move(value)});
				pool.indices[node.slot] =
					static_cast<u32>(pool.values.size() - 1);
			}
			return true;
		}

		template<class T>
		T *component(Node2D node) {
			auto *pool = get_pool<T>();
			if (!pool || !contains(node))
				return nullptr;
			const u32 index = pool->index_of(node.slot);
			return index == none ? nullptr : &pool->values[index].value;
		}

		template<class T>
		bool remove_component(Node2D node) {
			auto *pool = get_pool<T>();
			return pool && contains(node) && pool->erase(node.slot);
		}

		template<class T>
		const std::vector<Component<T>> &components() const {
			static const std::vector<Component<T>> empty;
			const auto found = m_components.find(component_key<T>());
			return found == m_components.end()
					   ? empty
					   : static_cast<const Pool<T> &>(*found->second).values;
		}

	  private:
		static constexpr u32 none = std::numeric_limits<u32>::max();
		enum Dirty : unsigned {
			local_dirty = 1,
			world_dirty = 2,
			state_dirty = 4
		};

		struct Slot {
			u32 generation = 1;
			u32 index	   = none;
			u32 parent	   = none;
			u32 first	   = none;
			u32 last	   = none;
			u32 next	   = none;
			u32 previous   = none;
		};

		struct Data {
			Transform2D transform;
			Mat3		local{1};
			Mat3		world{1};
			NodeOrder2D order;
			u64			serial		   = 0;
			u32			slot		   = none;
			u32			pending_index  = none;
			unsigned	dirty		   = 0;
			bool		visible		   = true;
			bool		enabled		   = true;
			bool		world_visible  = true;
			bool		world_enabled  = true;
			bool		world_singular = false;
		};

		struct ComponentPool {
			virtual ~ComponentPool()	 = default;
			virtual bool erase(u32 slot) = 0;
		};

		template<class T>
		struct Pool final : ComponentPool {
			std::vector<Component<T>> values;
			std::vector<u32>		  indices;

			u32 index_of(u32 slot) const {
				return slot < indices.size() ? indices[slot] : none;
			}

			bool erase(u32 slot) override {
				const u32 index = index_of(slot);
				if (index == none)
					return false;
				if (index != values.size() - 1) {
					values[index]					 = std::move(values.back());
					indices[values[index].node.slot] = index;
				}
				values.pop_back();
				indices[slot] = none;
				return true;
			}
		};

		template<class T>
		static std::type_index component_key() {
			static_assert(std::is_same_v<T, std::decay_t<T>>,
						  "Use an unqualified component value type");
			return std::type_index(typeid(T));
		}

		template<class T>
		Pool<T> *get_pool() {
			const auto found = m_components.find(component_key<T>());
			return found == m_components.end()
					   ? nullptr
					   : static_cast<Pool<T> *>(found->second.get());
		}

		static std::size_t		 next_capacity(std::size_t capacity,
											   std::size_t required);
		const u64				 m_id;
		u64						 m_serial	  = 0;
		u32						 m_root		  = none;
		u32						 m_last_root  = none;
		u32						 m_free		  = none;
		std::size_t				 m_free_count = 0;
		std::vector<Slot>		 m_slots;
		std::vector<Data>		 m_data;
		std::vector<std::string> m_names;
		std::vector<u32>		 m_pending;
		std::vector<u32>		 m_path;
		std::unordered_map<std::type_index, std::unique_ptr<ComponentPool>>
					 m_components;
		SceneStats2D m_stats;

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
} // namespace Blah
