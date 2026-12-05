#include "internal/blah_pak.h"
#include "internal/blah_resource_file.h"
#include <blah_vfs.h>

#include <atomic>
#include <limits>
#include <streambuf>
#include <unordered_map>

using namespace Blah;

namespace {
	namespace fs = std::filesystem;
	std::atomic<VirtualFileSystem::Mount> next_id{1};

	class MemoryArchiveBuffer : public std::streambuf {
	  public:
		MemoryArchiveBuffer(const void *data, size_t size) {
			if (!size)
				setg(&empty, &empty, &empty);
			else {
				if (!data ||
					size > static_cast<size_t>(
							   std::numeric_limits<std::ptrdiff_t>::max()))
					throw std::invalid_argument("Invalid memory archive");
				const auto first = static_cast<const char *>(data);
				bytes.assign(first, first + size);
				setg(bytes.data(), bytes.data(), bytes.data() + bytes.size());
			}
		}

	  protected:
		pos_type seekoff(off_type offset, std::ios::seekdir direction,
						 std::ios::openmode mode) override {
			if (!(mode & std::ios::in))
				return pos_type(-1);
			const off_type length = egptr() - eback();
			const off_type base	  = direction == std::ios::end ? length
									: direction == std::ios::cur
										? gptr() - eback()
										: 0;
			if (offset < -base || offset > length - base)
				return pos_type(-1);
			setg(eback(), eback() + base + offset, egptr());
			return pos_type(base + offset);
		}

		pos_type seekpos(pos_type position, std::ios::openmode mode) override {
			return seekoff(static_cast<off_type>(position), std::ios::beg,
						   mode);
		}

	  private:
		std::vector<char> bytes;
		char			  empty = 0;
	};

	struct ReadSource {
		explicit ReadSource(const fs::path &path) :
			file(Pak::input(path)), buffer(nullptr, 0), stream(file.rdbuf()) {
		}
		ReadSource(const void *data, size_t size) :
			buffer(data, size), stream(&buffer) {
		}
		std::ifstream		file;
		MemoryArchiveBuffer buffer;
		std::istream		stream;
		std::mutex			mutex;
	};

	class AssetStream : public Stream {
	  public:
		AssetStream(std::shared_ptr<ReadSource> archive, Pak::Entry entry) :
			archive(std::move(archive)), entry(std::move(entry)) {
		}
		size_t length() const override {
			return static_cast<size_t>(entry.size);
		}
		size_t position() const override {
			return cursor;
		}
		size_t seek(size_t offset) override {
			return cursor = std::min(offset, length());
		}
		bool is_open() const override {
			return true;
		}
		bool is_readable() const override {
			return true;
		}
		bool is_writable() const override {
			return false;
		}

	  protected:
		size_t read_data(void *data, size_t size) override {
			size = std::min({size, length() - cursor,
							 static_cast<size_t>(
								 std::numeric_limits<std::streamsize>::max())});
			std::lock_guard<std::mutex> lock(archive->mutex);
			auto					   &stream = archive->stream;
			stream.clear();
			stream.seekg(static_cast<std::streamoff>(entry.offset + cursor));
			stream.read(static_cast<char *>(data),
						static_cast<std::streamsize>(size));
			const auto read = static_cast<size_t>(stream.gcount());
			cursor += read;
			return read;
		}
		size_t write_data(const void *, size_t) override {
			return 0;
		}

	  private:
		std::shared_ptr<ReadSource> archive;
		Pak::Entry					entry;
		size_t						cursor = 0;
	};

	class ArchiveProvider : public ResourceProvider {
	  public:
		explicit ArchiveProvider(std::shared_ptr<ReadSource> archive) :
			archive(std::move(archive)),
			index(Pak::parse(this->archive->stream)) {
		}
		bool immutable() const override {
			return true;
		}
		std::vector<ResourceFile> files() const override {
			std::vector<ResourceFile> result;
			for (const auto &[id, entry]: index)
				result.push_back({id, entry.path, entry.size});
			return result;
		}
		std::unique_ptr<Stream> open(const ResourceFile &file) const override {
			const auto &entry = index.at(file.identifier);
			if (entry.size > std::numeric_limits<size_t>::max())
				throw std::runtime_error(
					"Resource exceeds stream size limits: " + entry.path);
			std::lock_guard<std::mutex> lock(archive->mutex);
			auto					   &stream = archive->stream;
			stream.clear();
			stream.seekg(static_cast<std::streamoff>(entry.offset));
			if (!verified.count(entry.offset) || entry.size == 0) {
				if (Pak::transfer(stream, entry.size) != entry.checksum)
					throw std::runtime_error("PAK checksum mismatch: " +
											 entry.path);
				if (entry.size)
					verified.insert(entry.offset);
			}
			return std::make_unique<AssetStream>(archive, entry);
		}

	  private:
		std::shared_ptr<ReadSource> archive;
		Pak::Index					index;
		mutable std::set<Pak::u64>	verified;
	};

	class DirectoryProvider : public ResourceProvider {
	  public:
		explicit DirectoryProvider(const std::string &path) :
			root(fs::absolute(fs::u8path(path))) {
		}
		std::vector<ResourceFile> files() const override {
			std::vector<ResourceFile> result;
			Pak::scan(
				root,
				[&](const std::string &path, const fs::path &source) {
					result.push_back(
						{Pak::identifier(path), path, fs::file_size(source)});
				},
				[](const fs::path &) {});
			return result;
		}
		std::unique_ptr<Stream> open(const ResourceFile &file) const override {
			auto path = root / fs::u8path(file.path);
			Pak::require_real_path(path);
			if (!fs::is_regular_file(path))
				throw std::runtime_error(
					"Resource is no longer a regular file: " + file.path);
			return Blah::open_resource_file(path.u8string());
		}

	  private:
		fs::path root;
	};

	// Retain the provider even if a custom stream borrows provider-owned
	// storage.
	class ProviderStream : public Stream {
	  public:
		ProviderStream(std::shared_ptr<const ResourceProvider> provider,
					   std::unique_ptr<Stream>				   stream) :
			provider(std::move(provider)), stream(std::move(stream)) {
		}
		size_t length() const override {
			return stream->length();
		}
		size_t position() const override {
			return stream->position();
		}
		size_t seek(size_t offset) override {
			return stream->seek(offset);
		}
		bool is_open() const override {
			return stream->is_open();
		}
		bool is_readable() const override {
			return stream->is_readable();
		}
		bool is_writable() const override {
			return false;
		}

	  protected:
		size_t read_data(void *data, size_t size) override {
			return stream->read(data, size);
		}
		size_t write_data(const void *, size_t) override {
			return 0;
		}

	  private:
		std::shared_ptr<const ResourceProvider> provider;
		std::unique_ptr<Stream>					stream;
	};
} // namespace

std::unique_ptr<Stream> Blah::open_resource_file(const std::string &path) {
	auto source = std::make_shared<ReadSource>(fs::u8path(path));
	source->stream.seekg(0, std::ios::end);
	const auto size = source->stream.tellg();
	if (size < 0 ||
		static_cast<uint64_t>(size) > std::numeric_limits<size_t>::max())
		throw std::runtime_error("Resource exceeds stream size limits: " +
								 path);
	return std::make_unique<AssetStream>(
		std::move(source), Pak::Entry{path, 0, static_cast<uint64_t>(size)});
}

struct VirtualFileSystem::Mounted {
	std::string									  name;
	std::shared_ptr<const ResourceProvider>		  provider;
	int											  priority = 0;
	Mount										  id	   = 0;
	std::unordered_map<std::string, ResourceFile> index;

	Mounted(std::string name, std::shared_ptr<const ResourceProvider> provider,
			int priority) :
		name(Pak::mount_name(std::move(name))), provider(std::move(provider)),
		priority(priority) {
		if (!this->provider)
			throw std::invalid_argument("Resource provider is null");
		for (const auto &file: this->provider->files()) {
			if (Pak::identifier(file.path) != file.identifier)
				throw std::runtime_error("Invalid resource identifier: " +
										 file.identifier);
			auto [it, inserted] = index.emplace(file.identifier, file);
			if (!inserted)
				throw std::runtime_error("Resource collision: " +
										 it->second.path + " and " + file.path);
		}
	}
};

VirtualFileSystem::Mount
VirtualFileSystem::mount(std::string							 name,
						 std::shared_ptr<const ResourceProvider> provider,
						 int									 priority) {
	auto mounted = std::make_shared<Mounted>(std::move(name),
											 std::move(provider), priority);
	std::lock_guard<std::mutex> lock(mutex);
	mounted->id			= next_id++;
	const auto position = std::find_if(
		mounts.begin(), mounts.end(),
		[priority](const auto &item) { return item->priority <= priority; });
	mounts.insert(position, mounted);
	return mounted->id;
}

VirtualFileSystem::Mount
VirtualFileSystem::mount_directory(std::string name, const std::string &path,
								   int priority) {
	return mount(std::move(name), std::make_shared<DirectoryProvider>(path),
				 priority);
}

VirtualFileSystem::Mount
VirtualFileSystem::mount_archive(std::string name, const std::string &path,
								 int priority) {
	return mount(std::move(name),
				 std::make_shared<ArchiveProvider>(
					 std::make_shared<ReadSource>(fs::u8path(path))),
				 priority);
}

VirtualFileSystem::Mount VirtualFileSystem::mount_memory(std::string name,
														 const void *data,
														 size_t		 size,
														 int		 priority) {
	return mount(std::move(name),
				 std::make_shared<ArchiveProvider>(
					 std::make_shared<ReadSource>(data, size)),
				 priority);
}

VirtualFileSystem::Mount VirtualFileSystem::refresh_directory(Mount id) {
	std::shared_ptr<Mounted> previous;
	{
		std::lock_guard<std::mutex> lock(mutex);
		for (const auto &item: mounts)
			if (item->id == id)
				previous = item;
	}
	if (!previous ||
		!dynamic_cast<const DirectoryProvider *>(previous->provider.get()))
		throw std::invalid_argument("Expected a mounted directory");
	auto updated = std::make_shared<Mounted>(previous->name, previous->provider,
											 previous->priority);
	std::lock_guard<std::mutex> lock(mutex);
	const auto found = std::find(mounts.begin(), mounts.end(), previous);
	if (found == mounts.end())
		throw std::runtime_error("Directory mount changed during refresh");
	updated->id = next_id++;
	*found		= updated;
	return updated->id;
}

bool VirtualFileSystem::unmount(Mount id) {
	std::shared_ptr<Mounted> removed;
	{
		std::lock_guard<std::mutex> lock(mutex);
		const auto					found =
			std::find_if(mounts.begin(), mounts.end(),
						 [id](const auto &item) { return item->id == id; });
		if (found == mounts.end())
			return false;
		removed = std::move(*found);
		mounts.erase(found);
	}
	return true;
}

size_t VirtualFileSystem::unmount(std::string name) {
	name = Pak::mount_name(std::move(name));
	std::vector<std::shared_ptr<Mounted>> removed;
	{
		std::lock_guard<std::mutex> lock(mutex);
		for (auto it = mounts.begin(); it != mounts.end();) {
			if ((*it)->name == name) {
				removed.push_back(std::move(*it));
				it = mounts.erase(it);
			} else {
				++it;
			}
		}
	}
	return removed.size();
}

VirtualFileSystem::File
VirtualFileSystem::resolve(const std::string &id) const {
	auto slash = id.find('/');
	if (slash == std::string::npos)
		slash = id.find('.');
	if (id.empty() || id.front() != '@' || slash == std::string::npos)
		return {};
	const auto					name	 = id.substr(0, slash);
	const auto					relative = id.substr(slash + 1);
	std::lock_guard<std::mutex> lock(mutex);
	for (const auto &item: mounts) {
		if (item->name != name)
			continue;
		const auto found = item->index.find(relative);
		if (found != item->index.end()) {
			File file;
			file.info	  = found->second;
			file.snapshot = item;
			return file;
		}
	}
	return {};
}

VirtualFileSystem::File
VirtualFileSystem::File::resolve_sibling(const std::string &relative) const {
	if (!snapshot)
		return {};
	const auto found = snapshot->index.find(relative);
	if (found == snapshot->index.end())
		return {};
	File file;
	file.info	  = found->second;
	file.snapshot = snapshot;
	return file;
}

std::unique_ptr<Stream> VirtualFileSystem::open(const std::string &id) const {
	return resolve(id).open();
}
bool VirtualFileSystem::exists(const std::string &id) const {
	return bool(resolve(id));
}

std::vector<ResourceFile> VirtualFileSystem::files() const {
	std::map<std::string, ResourceFile> visible;
	std::lock_guard<std::mutex>			lock(mutex);
	for (const auto &item: mounts)
		for (const auto &[id, info]: item->index) {
			auto full = item->name + "/" + id;
			visible.emplace(full, ResourceFile{full, info.path, info.size});
		}
	std::vector<ResourceFile> result;
	for (auto &[id, info]: visible)
		result.push_back(std::move(info));
	return result;
}

bool VirtualFileSystem::File::immutable() const {
	return snapshot && snapshot->provider->immutable();
}

VirtualFileSystem::Mount VirtualFileSystem::File::mount_id() const {
	return snapshot ? snapshot->id : 0;
}

std::unique_ptr<Stream> VirtualFileSystem::File::open() const {
	if (!snapshot)
		return nullptr;
	const auto &provider = snapshot->provider;
	auto stream = provider->open(info);
	if (!stream || !stream->is_open() || !stream->is_readable())
		throw std::runtime_error("Cannot open resource: " + info.path);
	return std::make_unique<ProviderStream>(provider, std::move(stream));
}

std::vector<uint8_t> VirtualFileSystem::File::read_binary(size_t limit) const {
	auto stream = open();
	if (!stream)
		throw std::runtime_error("Resource does not exist");
	return read_resource_stream(*stream, limit, info.path);
}

std::vector<uint8_t> Blah::read_resource_stream(Stream &stream, size_t limit,
												const std::string &path) {
	const auto size = stream.length();
	if (size > limit)
		throw std::runtime_error("Resource exceeds read limit: " + path);
	std::vector<uint8_t> data(size);
	for (size_t offset = 0; offset < size;) {
		const auto count = stream.read(data.data() + offset, size - offset);
		if (!count)
			throw std::runtime_error("Truncated resource: " + path);
		offset += count;
	}
	return data;
}

std::string VirtualFileSystem::File::read_text(size_t limit) const {
	auto data = read_binary(limit);
	return std::string(data.begin(), data.end());
}
