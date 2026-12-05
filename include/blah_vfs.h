#pragma once

#include <blah_stream.h>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace Blah {
	struct ResourceFile {
		std::string identifier;
		std::string path;
		uint64_t	size = 0;
	};

	class ResourceProvider {
	  public:
		virtual ~ResourceProvider() = default;
		// Immutable providers expose the same bytes for their mounted lifetime.
		virtual bool immutable() const {
			return false;
		}
		// Relative identifiers must be the indexed form of each original path.
		virtual std::vector<ResourceFile> files() const = 0;
		virtual std::unique_ptr<Stream>
		open(const ResourceFile &file) const = 0;
	};

	class VirtualFileSystem {
		struct Mounted;

	  public:
		using Mount								   = uint64_t;
		static constexpr size_t default_read_limit = 256 * 1024 * 1024;
		class File {
		  public:
			const ResourceFile &metadata() const {
				return info;
			}
			bool	 immutable() const;
			Mount	 mount_id() const;
			explicit operator bool() const {
				return bool(snapshot);
			}
			std::unique_ptr<Stream> open() const;
			// Look up another entry in this exact provider snapshot.
			File resolve_sibling(const std::string &relative_identifier) const;
			std::vector<uint8_t>
						read_binary(size_t limit = default_read_limit) const;
			std::string read_text(size_t limit = default_read_limit) const;

		  private:
			friend class VirtualFileSystem;
			ResourceFile							info;
			std::shared_ptr<const Mounted>			snapshot;
		};

		// Mount operations throw on invalid input. Higher priority wins.
		// At equal priority the most recently mounted provider wins.
		Mount mount(std::string								name,
					std::shared_ptr<const ResourceProvider> provider,
					int										priority = 0);
		Mount mount_directory(std::string name, const std::string &path,
							  int priority = 0);
		Mount mount_archive(std::string name, const std::string &path,
							int priority = 0);
		// Copies a complete PAK image. The caller can release its buffer after
		// mounting.
		Mount mount_memory(std::string name, const void *data, size_t size,
						   int priority = 0);
		// Reindex a directory mount and assign it a fresh cache identity.
		Mount					  refresh_directory(Mount id);
		bool					  unmount(Mount id);
		size_t					  unmount(std::string name);
		File					  resolve(const std::string &id) const;
		std::unique_ptr<Stream>	  open(const std::string &id) const;
		bool					  exists(const std::string &id) const;
		std::vector<ResourceFile> files() const;

	  private:
		mutable std::mutex					  mutex;
		std::vector<std::shared_ptr<Mounted>> mounts;
	};
} // namespace Blah
