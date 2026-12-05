#include "internal/blah_atlas_hash.h"
#include "internal/blah_resource_file.h"
#include <blah_resource_manager.h>
#ifdef BLAH_TEXTURE_ATLASES
#include <blah_app.h>
#endif
#include <filesystem>
#include <stdexcept>

using namespace Blah;

AudioRef ResourceLoader<Audio>::load(Stream &stream, const std::string &path) {
	const auto ext = std::filesystem::u8path(path).extension().u8string();
	if (ext == ".ogg")
		return Audio::create_from_ogg(stream);
	if (ext == ".wav")
		return Audio::create_from_wav(stream);
	return {};
}

#ifdef BLAH_TEXTURE_ATLASES
std::shared_ptr<SpriteAsset>
ResourceLoader<SpriteAsset>::load(Stream &stream, const std::string &) {
	Aseprite::Limits limits{4096, 4096, 4096, 64 * 1024 * 1024};
	limits.keep_frame_palettes = true;
	return SpriteAsset::load(stream, limits);
}
std::shared_ptr<SpriteAsset>
ResourceManager::load_sprite(const VirtualFileSystem::File &file,
							 const std::string &path, AtlasPolicy policy,
							 const std::vector<uint8_t> *prepared) {
	using Handle		   = std::shared_ptr<SpriteAsset>;
	const bool allow_atlas = file && policy != AtlasPolicy::OriginalOnly;
	const auto limit =
		allow_atlas && App::is_running() ? App::renderer().max_texture_size : 0;
	const auto			 parameters	 = std::to_string(limit);
	const auto			&source_path = file ? file.metadata().path : path;
	std::vector<uint8_t> buffer;
	auto				 source = [&] {
		if (!prepared) {
			auto stream = open(file, path);
			buffer		= read_resource_stream(
				*stream, VirtualFileSystem::default_read_limit, path);
			prepared = &buffer;
		}
		return std::string_view(
			prepared->empty()
				? ""
				: reinterpret_cast<const char *>(prepared->data()),
			prepared->size());
	};
	auto original = [&]() -> Handle {
		if (policy == AtlasPolicy::RequireAtlas)
			return {};
		if (!prepared) {
			auto stream = open(file, path);
			return ResourceLoader<SpriteAsset>::load(*stream, source_path);
		}
		const auto	   bytes = source();
		PreparedStream stream(reinterpret_cast<const uint8_t *>(bytes.data()),
							  bytes.size());
		return ResourceLoader<SpriteAsset>::load(stream, source_path);
	};
	if (!file || file.immutable())
		return cached<SpriteAsset, Handle>(
			file, path, parameters,
			[&] {
				std::string revision;
				if (allow_atlas)
					if (auto packed =
							SpriteAsset::load_atlas(file, source(), revision))
						return packed;
				return original();
			},
			{}, policy);
	const auto	bytes = source();
	std::string revision;
	Handle		packed;
	if (allow_atlas)
		packed = SpriteAsset::load_atlas(file, bytes, revision);
	revision = packed ? "atlas/" + revision
					  : "original/" + std::to_string(atlas_hash(bytes));
	return cached<SpriteAsset, Handle>(
		file, path, parameters, [&] { return packed ? packed : original(); },
		revision, policy);
}

#endif

void ResourceManager::require_owner() const {
#ifndef BLAH_NO_THREADING
	if (std::this_thread::get_id() != owner)
		throw std::logic_error("ResourceManager decoding and cache access "
							   "require the owner thread");
#endif
}

void ResourceManager::clear_cache() {
	require_owner();
	cache.clear();
}

VirtualFileSystem::File
ResourceManager::resolve(const std::string &path) const {
	if (path.empty() || path.front() != '@')
		return {};
	auto file = vfs.resolve(path);
	if (!file)
		throw std::runtime_error("Resource does not exist: " + path);
	return file;
}

std::unique_ptr<Stream>
ResourceManager::open(const VirtualFileSystem::File &file,
					  const std::string				&path) {
	if (file)
		return file.open();
	return open_resource_file(path);
}

#ifndef BLAH_NO_THREADING
std::future<ResourceManager::Prepared>
ResourceManager::load_async(const std::string &path, size_t limit) const {
	auto file = resolve(path);
	return std::async(std::launch::async, [file = std::move(file), path,
										   limit] {
		auto stream = open(file, path);
		return Prepared{file, read_resource_stream(*stream, limit, path), path};
	});
}
#endif
