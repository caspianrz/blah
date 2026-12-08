#pragma once

#include <noon/aseprite.h>
#include <noon/audio.h>
#include <noon/font.h>
#include <noon/graphics.h>
#include <noon/vfs.h>
#ifdef NOON_TEXTURE_ATLASES
#include <noon/sprite_asset.h>
#endif

#include <any>
#include <future>
#include <map>
#include <optional>
#include <thread>
#include <tuple>
#include <type_traits>
#include <typeindex>

namespace Noon {
	enum class AtlasPolicy { PreferAtlas, OriginalOnly, RequireAtlas };
	// Specialize for additional resource types. Return an empty handle on
	// decode failure.
	template<class T>
	struct ResourceLoader {
		static Ref<T> load(Stream &stream, const std::string &) {
			return T::create(stream);
		}
	};

	template<>
	struct ResourceLoader<Aseprite> {
		static Ref<Aseprite> load(Stream &stream, const std::string &) {
			auto asset = Ref<Aseprite>(
				new Aseprite(stream, {4096, 4096, 4096, 64 * 1024 * 1024}));
			return asset->valid() ? asset : Ref<Aseprite>{};
		}
	};

	template<>
	struct ResourceLoader<Audio> {
		static AudioRef load(Stream &stream, const std::string &path);
	};

#ifdef NOON_TEXTURE_ATLASES
	template<>
	struct ResourceLoader<SpriteAsset> {
		static std::shared_ptr<SpriteAsset> load(Stream &stream,
												 const std::string &);
	};
#endif

	// Construct and use the cache on the thread responsible for creating
	// resources.
	class ResourceManager {
	  public:
		struct Prepared {
			VirtualFileSystem::File file;
			std::vector<uint8_t>	bytes;
			std::string				path;
		};

		VirtualFileSystem &filesystem() {
			return vfs;
		}

		template<class T>
		auto load(const std::string &path) {
#ifdef NOON_TEXTURE_ATLASES
			if constexpr (std::is_same_v<T, SpriteAsset>)
				return load<T>(path, AtlasPolicy::PreferAtlas);
			else
#endif
				return load<T>(path, {}, ResourceLoader<T>::load);
		}

#ifdef NOON_TEXTURE_ATLASES
		template<class T,
				 std::enable_if_t<std::is_same_v<T, SpriteAsset>, int> = 0>
		std::shared_ptr<SpriteAsset> load(const std::string &path,
										  AtlasPolicy		 policy) {
			require_owner();
			return load_sprite(resolve(path), path, policy);
		}
#endif

		// Encode all loader options in parameters when supplying a custom
		// decoder.
		template<class T, class Loader>
		auto load(const std::string &path, const std::string &parameters,
				  Loader loader) {
			require_owner();
			auto file	 = resolve(path);
			using Handle = decltype(loader(std::declval<Stream &>(), path));
			return cached<T, Handle>(file, path, parameters, [&] {
				auto stream = open(file, path);
				return loader(*stream, file ? file.metadata().path : path);
			});
		}

#ifndef NOON_NO_THREADING
		// Only reads bytes in the background. The caller completes decoding on
		// the manager thread using finish(), typically after polling the
		// future.
		std::future<Prepared>
		load_async(const std::string &path,
				   size_t limit = VirtualFileSystem::default_read_limit) const;
#endif

		template<class T>
		auto finish(const Prepared &prepared) {
#ifdef NOON_TEXTURE_ATLASES
			if constexpr (std::is_same_v<T, SpriteAsset>)
				return finish<T>(prepared, AtlasPolicy::PreferAtlas);
			else
#endif
				return finish<T>(prepared, {}, ResourceLoader<T>::load);
		}

#ifdef NOON_TEXTURE_ATLASES
		template<class T,
				 std::enable_if_t<std::is_same_v<T, SpriteAsset>, int> = 0>
		std::shared_ptr<SpriteAsset> finish(const Prepared &prepared,
											AtlasPolicy		policy) {
			require_owner();
			return load_sprite(prepared.file, prepared.path, policy,
							   &prepared.bytes);
		}
#endif

		template<class T, class Loader>
		auto finish(const Prepared &prepared, const std::string &parameters,
					Loader loader) {
			require_owner();
			using Handle =
				decltype(loader(std::declval<Stream &>(), prepared.path));
			return cached<T, Handle>(
				prepared.file, prepared.path, parameters, [&] {
					PreparedStream stream(prepared.bytes.data(),
										  prepared.bytes.size());
					return loader(stream, prepared.file
											  ? prepared.file.metadata().path
											  : prepared.path);
				});
		}

		// Existing callers retain their handles. Clearing allows physical paths
		// to be loaded again and releases cache entries from obsolete mounts.
		void clear_cache();

	  private:
		class PreparedStream : public MemoryStream {
		  public:
			PreparedStream(const uint8_t *bytes, size_t size) :
				MemoryStream(bytes, size) {
			}
			bool is_open() const override {
				return true;
			}
			bool is_readable() const override {
				return true;
			}
		};
		using Key = std::tuple<std::type_index, std::type_index,
							   VirtualFileSystem::Mount, std::string,
							   std::string, std::optional<AtlasPolicy>>;
		VirtualFileSystem		vfs;
		struct Cached {
			std::any	handle;
			std::string revision;
		};
		std::map<Key, Cached> cache;
#ifdef NOON_TEXTURE_ATLASES
		std::shared_ptr<SpriteAsset>
		load_sprite(const VirtualFileSystem::File &file,
					const std::string &path, AtlasPolicy policy,
					const std::vector<uint8_t> *prepared = nullptr);
#endif
#ifndef NOON_NO_THREADING
		const std::thread::id owner = std::this_thread::get_id();
#endif

		void						   require_owner() const;
		VirtualFileSystem::File		   resolve(const std::string &path) const;
		static std::unique_ptr<Stream> open(const VirtualFileSystem::File &file,
											const std::string &path);

		template<class T, class Handle, class Decode>
		Handle cached(const VirtualFileSystem::File &file,
					  const std::string &path, const std::string &parameters,
					  Decode decode, const std::string &revision = {},
					  std::optional<AtlasPolicy> atlas_policy = std::nullopt) {
			auto key = Key(typeid(T), typeid(Handle), file.mount_id(),
						   file ? file.metadata().identifier : path, parameters,
						   atlas_policy);
			const auto found = cache.find(key);
			if (found != cache.end()) {
				if (found->second.revision == revision)
					return std::any_cast<Handle>(found->second.handle);
				cache.erase(found);
			}
			auto result = decode();
			if (result)
				cache.emplace(std::move(key), Cached{result, revision});
			return result;
		}
	};
} // namespace Noon
