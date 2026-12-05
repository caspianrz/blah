#pragma once

#include "blah_atlas_hash.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <vector>

namespace Blah::Pak {
	namespace fs					 = std::filesystem;
	using u64						 = uint64_t;
	inline constexpr u64 header_size = 24;
	inline constexpr u64 max_entries = 100000;
	inline constexpr u64 max_path	 = 4096;
	inline constexpr u64 max_index	 = 64 * 1024 * 1024;

	struct Entry {
		std::string path;
		u64			offset	 = 0;
		u64			size	 = 0;
		uint32_t	checksum = 0;
	};
	using Index = std::map<std::string, Entry>;

	inline bool valid_utf8(std::string_view value) {
		for (size_t i = 0; i < value.size();) {
			const auto lead = static_cast<unsigned char>(value[i++]);
			if (lead < 0x80)
				continue;
			unsigned remaining = 0;
			uint32_t code	   = 0;
			uint32_t minimum   = 0;
			if (lead >= 0xc2 && lead <= 0xdf) {
				remaining = 1;
				code	  = lead & 0x1f;
				minimum	  = 0x80;
			} else if (lead >= 0xe0 && lead <= 0xef) {
				remaining = 2;
				code	  = lead & 0x0f;
				minimum	  = 0x800;
			} else if (lead >= 0xf0 && lead <= 0xf4) {
				remaining = 3;
				code	  = lead & 0x07;
				minimum	  = 0x10000;
			} else {
				return false;
			}
			if (remaining > value.size() - i)
				return false;
			while (remaining--) {
				const auto byte = static_cast<unsigned char>(value[i++]);
				if ((byte & 0xc0) != 0x80)
					return false;
				code = (code << 6) | (byte & 0x3f);
			}
			if (code < minimum || code > 0x10ffff ||
				(code >= 0xd800 && code <= 0xdfff))
				return false;
		}
		return true;
	}

	inline void validate_layout(const std::set<std::string> &paths) {
		for (const auto &path: paths) {
			const auto prefix = path + '/';
			const auto child  = paths.lower_bound(prefix);
			if (child != paths.end() &&
				child->compare(0, prefix.size(), prefix) == 0)
				throw std::runtime_error(
					"Resource is both a file and directory: " + path + " and " +
					*child);
		}
	}

	inline bool safe_component(const std::string &value) {
		if (value.empty() || value == "." || value == ".." ||
			value.back() == '.' || value.back() == ' ')
			return false;
		for (unsigned char ch: value)
			if (ch < 32 || ch == 127 ||
				std::string_view("\\/:*?\"<>|").find(ch) !=
					std::string_view::npos)
				return false;
		auto stem = value.substr(0, value.find('.'));
		while (!stem.empty() && stem.back() == ' ')
			stem.pop_back();
		for (auto &ch: stem)
			if (ch >= 'a' && ch <= 'z')
				ch -= 'a' - 'A';
		const bool port =
			stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0;
		const auto suffix = port ? stem.substr(3) : std::string();
		return stem != "CON" && stem != "PRN" && stem != "AUX" &&
			   stem != "NUL" && stem != "CONIN$" && stem != "CONOUT$" &&
			   !((suffix.size() == 1 && suffix[0] >= '0' && suffix[0] <= '9') ||
				 suffix == "\xc2\xb9" || suffix == "\xc2\xb2" ||
				 suffix == "\xc2\xb3");
	}

	inline std::string identifier(const std::string &path) {
		if (!valid_utf8(path))
			throw std::runtime_error("Resource path is not valid UTF-8");
		if (path.size() > max_path)
			throw std::runtime_error("Resource path exceeds format limits");
		size_t start = 0;
		for (;;) {
			auto end = path.find('/', start);
			if (!safe_component(path.substr(start, end - start)))
				throw std::runtime_error("Unsafe resource path: " + path);
			if (end == std::string::npos)
				break;
			start = end + 1;
		}
		auto id = path;
		std::replace(id.begin(), id.end(), '/', '.');
		return id;
	}

	inline std::string mount_name(std::string name) {
		if (!name.empty() && name.front() == '@')
			name.erase(0, 1);
		if (name.empty() || name.find_first_not_of(
								"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRST"
								"UVWXYZ0123456789_-") != std::string::npos)
			throw std::runtime_error("Invalid resource namespace: " + name);
		return "@" + name;
	}

	inline void require_real_path(const fs::path &path) {
		auto absolute = fs::absolute(path);
		auto current  = absolute.root_path();
		for (const auto &component: absolute.relative_path()) {
			current /= component;
			if (fs::is_symlink(fs::symlink_status(current)))
				throw std::runtime_error("Symlink in resource path: " +
										 current.u8string());
#ifdef _WIN32
			const auto attributes = GetFileAttributesW(current.c_str());
			if (attributes != INVALID_FILE_ATTRIBUTES &&
				(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
				throw std::runtime_error("Reparse point in resource path: " +
										 current.u8string());
#endif
		}
	}

	inline std::ifstream input(const fs::path &path) {
		std::ifstream stream(path, std::ios::binary);
		if (!stream)
			throw std::runtime_error("Cannot open " + path.u8string());
		return stream;
	}

	inline void read(std::istream &stream, char *data, size_t length) {
		if (!stream.read(data, static_cast<std::streamsize>(length)))
			throw std::runtime_error("Truncated resource data");
	}

	inline u64 number(std::istream &stream, unsigned width) {
		unsigned char bytes[8];
		read(stream, reinterpret_cast<char *>(bytes), width);
		u64 result = 0;
		for (unsigned i = 0; i < width; ++i)
			result |= u64(bytes[i]) << (8 * i);
		return result;
	}

	inline void number(std::ostream &stream, u64 value, unsigned width) {
		for (unsigned i = 0; i < width; ++i)
			stream.put(static_cast<char>((value >> (8 * i)) & 255));
	}

	inline std::string string(std::istream &stream) {
		const auto length = number(stream, 4);
		if (!length || length > max_path)
			throw std::runtime_error("Invalid PAK string length");
		std::string value(static_cast<size_t>(length), '\0');
		read(stream, value.data(), value.size());
		return value;
	}

	inline void string(std::ostream &stream, const std::string &value) {
		number(stream, value.size(), 4);
		stream.write(value.data(), value.size());
	}

	inline Index parse(std::istream &stream) {
		stream.seekg(0, std::ios::end);
		const auto end = stream.tellg();
		if (end < static_cast<std::streamoff>(header_size))
			throw std::runtime_error("Truncated PAK header");
		stream.seekg(0);
		char magic[4];
		read(stream, magic, 4);
		if (std::string_view(magic, 4) != "BPAK" || number(stream, 4) != 1)
			throw std::runtime_error("Unsupported PAK signature or version");
		const auto count		= number(stream, 8);
		const auto index_offset = number(stream, 8);
		const auto length		= static_cast<u64>(end);
		if (index_offset < header_size || index_offset > length ||
			count > max_entries || length - index_offset > max_index ||
			count > (length - index_offset) / 42)
			throw std::runtime_error("Invalid PAK index bounds");

		stream.seekg(static_cast<std::streamoff>(index_offset));
		Index				  index;
		std::set<std::string> paths;
		u64					  next = header_size;
		std::string			  previous;
		for (u64 i = 0; i < count; ++i) {
			auto  id = string(stream);
			Entry entry;
			entry.path		  = string(stream);
			entry.offset	  = number(stream, 8);
			const auto stored = number(stream, 8);
			entry.size		  = number(stream, 8);
			const auto method = number(stream, 4);
			entry.checksum	  = static_cast<uint32_t>(number(stream, 4));
			if (id != identifier(entry.path) || (i && id <= previous) ||
				entry.offset != next || stored != entry.size || method != 0 ||
				entry.size > index_offset - next)
				throw std::runtime_error("Invalid PAK entry: " + id);
			next += entry.size;
			previous = id;
			paths.insert(entry.path);
			index.emplace(std::move(id), std::move(entry));
		}
		if (next != index_offset || stream.tellg() != end)
			throw std::runtime_error("Invalid PAK length");
		validate_layout(paths);
		return index;
	}

	inline uint32_t transfer(std::istream &stream, u64 size,
							 std::ostream *output	   = nullptr,
							 uint64_t	  *fingerprint = nullptr) {
		static const auto table = [] {
			std::array<uint32_t, 256> values{};
			for (uint32_t i = 0; i < values.size(); ++i) {
				auto value = i;
				for (int bit = 0; bit < 8; ++bit)
					value = (value >> 1) ^ ((value & 1) ? 0xedb88320u : 0);
				values[i] = value;
			}
			return values;
		}();
		std::array<char, 16 * 1024> bytes;
		uint32_t				crc = 0xffffffffu;
		while (size) {
			const auto count =
				static_cast<size_t>(std::min<u64>(size, bytes.size()));
			read(stream, bytes.data(), count);
			for (size_t i = 0; i < count; ++i)
				crc =
					table[(crc ^ static_cast<unsigned char>(bytes[i])) & 255] ^
					(crc >> 8);
			if (fingerprint)
				*fingerprint = atlas_hash({bytes.data(), count}, *fingerprint);
			if (output && !output->write(bytes.data(), count))
				throw std::runtime_error("Cannot write resource data");
			size -= count;
		}
		return crc ^ 0xffffffffu;
	}
} // namespace Blah::Pak

namespace Blah::Pak {
	template<class Visit, class Directory>
	void scan(const fs::path &root, Visit visit, Directory directory) {
		require_real_path(root);
		for (const auto &file: fs::recursive_directory_iterator(root)) {
			require_real_path(file.path());
			if (file.is_regular_file())
				visit(file.path().lexically_relative(root).generic_u8string(),
					  file.path());
			else if (file.is_directory())
				directory(file.path());
		}
	}
} // namespace Blah::Pak
