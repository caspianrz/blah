#include "internal/blah_resource_file.h"
#include <blah_resource_manager.h>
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
	return SpriteAsset::load(stream, {4096, 4096, 4096, 64 * 1024 * 1024});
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
