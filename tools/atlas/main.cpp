#include "max_rects.h"
#include <blah_aseprite.h>
#include <nlohmann/json.hpp>

#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <stdexcept>
#include <string_view>

namespace {
	namespace fs = std::filesystem;
	using Json	 = nlohmann::json;
	using Blah::Aseprite;
	using Blah::Image;
	using Clock = std::chrono::steady_clock;

	constexpr int padding	= 2;
	constexpr int extrusion = 2;
	constexpr int border	= padding + extrusion;

	std::string read(const fs::path &path) {
		std::ifstream file(path, std::ios::binary);
		if (!file)
			throw std::runtime_error("Cannot read " + path.string());
		std::string bytes((std::istreambuf_iterator<char>(file)), {});
		if (file.bad())
			throw std::runtime_error("Read failed for " + path.string());
		return bytes;
	}

	void write(const fs::path &path, std::string_view bytes) {
		fs::create_directories(path.parent_path());
		if (fs::exists(path) && read(path) == bytes)
			return;
		auto temporary = path;
		temporary += ".tmp";
		std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
		file.write(bytes.data(), bytes.size());
		file.close();
		if (!file)
			throw std::runtime_error("Write failed for " + path.string());
		fs::rename(temporary, path);
	}

	void write_json(const fs::path &path, const Json &json) {
		write(path, json.dump(2) + "\n");
	}

	uint64_t hash(std::string_view bytes) {
		uint64_t result = 14695981039346656037ull;
		for (unsigned char byte: bytes)
			result = (result ^ byte) * 1099511628211ull;
		return result;
	}

	int page_size(int size) {
		if (size != 2048 && size != 4096)
			throw std::runtime_error("Page size must be 2048 or 4096");
		return size;
	}

	// A single * stays within a directory, ** also matches path separators.
	std::regex path_pattern(const std::string &pattern) {
		std::string expression = "^";
		for (size_t i = 0; i < pattern.size(); ++i) {
			const char ch = pattern[i];
			if (ch == '*') {
				const bool recursive =
					i + 1 < pattern.size() && pattern[i + 1] == '*';
				expression += recursive ? ".*" : "[^/]*";
				i += recursive;
			} else if (ch == '?') {
				expression += "[^/]";
			} else {
				if (std::string_view(".^$|()[]{}+\\").find(ch) !=
					std::string_view::npos)
					expression += '\\';
				expression += ch;
			}
		}
		return std::regex(expression + "$");
	}

	fs::path relative_path(const std::string &value) {
		const fs::path path(value);
		if (path.empty() || path.has_root_path())
			throw std::runtime_error("Expected a relative asset directory: " +
									 value);
		for (const auto &part: path)
			if (part == "..")
				throw std::runtime_error("Asset directory escapes the root: " +
										 value);
		return path.lexically_normal();
	}

	struct Group {
		std::string				 name;
		int						 size;
		std::vector<std::string> directories;
		std::vector<std::string> assets;
	};

	struct Sprite {
		std::string id;
		int			index;
		int			duration;
		Image		image;
	};

	Json sprite_metadata(const Aseprite &ase) {
		Json tags = Json::array(), slices = Json::array();
		for (const auto &tag: ase.tags)
			tags.push_back(
				{{"name", tag.name.cstr()},
				 {"from", tag.from},
				 {"to", tag.to},
				 {"direction", int(tag.loops)},
				 {"repeat", tag.repeat},
				 {"color",
				  {tag.color.r, tag.color.g, tag.color.b, tag.color.a}}});
		for (const auto &slice: ase.slices) {
			slices.push_back(
				{{"name", slice.name.cstr()},
				 {"frame", slice.frame},
				 {"bounds",
				  {slice.origin.x, slice.origin.y, slice.width, slice.height}},
				 {"pivot", slice.has_pivot ? Json{slice.pivot.x, slice.pivot.y}
										   : Json()},
				 {"center", slice.has_center
								? Json{slice.center.x, slice.center.y,
									   slice.center.w, slice.center.h}
								: Json()}});
		}
		return {{"width", ase.width},
				{"height", ase.height},
				{"frame_count", ase.frames.size()},
				{"mode", int(ase.mode)},
				{"tags", std::move(tags)},
				{"slices", std::move(slices)}};
	}

	struct Page {
		explicit Page(int size) : packer(size), image(size, size) {
		}
		MaxRects packer;
		Image	 image;
		int		 occupied = 0;
		Json	 assets	  = Json::object();
	};

	void place(Page &page, const Sprite &sprite, const AtlasRect &allocated,
			   const std::string &page_id, const Json &metadata) {
		page.packer.place(allocated);
		const int w = sprite.image.width, h = sprite.image.height;
		const int x = allocated.x + border, y = allocated.y + border;
		for (int dy = -extrusion; dy < h + extrusion; ++dy)
			for (int dx = -extrusion; dx < w + extrusion; ++dx)
				page.image.pixels[(y + dy) * page.image.width + x + dx] =
					sprite.image.pixels[std::clamp(dy, 0, h - 1) * w +
										std::clamp(dx, 0, w - 1)];

		page.occupied += w * h;
		auto asset = page.assets.find(sprite.id);
		if (asset == page.assets.end()) {
			page.assets[sprite.id]			 = metadata;
			page.assets[sprite.id]["frames"] = Json::array();
		}
		const double size = page.image.width;
		page.assets[sprite.id]["frames"].push_back(
			{{"index", sprite.index},
			 {"duration_ms", sprite.duration},
			 {"page", page_id},
			 {"rect", {x, y, w, h}},
			 {"uv", {x / size, y / size, (x + w) / size, (y + h) / size}},
			 {"origin", {0, 0}},
			 {"trim_offset", {0, 0}}});
	}

	Json pack(const Group &group, const fs::path &root,
			  const fs::path &output) {
		std::vector<Sprite> sprites;
		Json				metadata = Json::object();
		for (const auto &id: group.assets) {
			const auto		   bytes = read(root / id);
			Blah::MemoryStream input(
				reinterpret_cast<const Blah::u8 *>(bytes.data()), bytes.size());
			if (bytes.size() >= 12) {
				input.seek(8);
				const int w = input.read_u16(), h = input.read_u16();
				if (w + 2 * border > group.size || h + 2 * border > group.size)
					throw std::runtime_error(id +
											 ": sprite exceeds page dimensions "
											 "with padding and extrusion");
				input.seek(0);
			}
			Aseprite ase(input);
			if (!ase.valid())
				throw std::runtime_error(
					id + ": invalid or unsupported Aseprite asset");
			metadata[id] = sprite_metadata(ase);
			for (int i = 0; i < ase.frames.size(); ++i)
				sprites.push_back({id, i, ase.frames[i].duration,
								   std::move(ase.frames[i].image)});
		}
		// Stable size ordering, followed by source path and frame order.
		std::stable_sort(
			sprites.begin(), sprites.end(), [](const auto &a, const auto &b) {
				return std::make_pair(std::max(a.image.width, a.image.height),
									  a.image.width * a.image.height) >
					   std::make_pair(std::max(b.image.width, b.image.height),
									  b.image.width * b.image.height);
			});

		std::vector<Page> pages;
		Json			  result = {{"pages", Json::object()},
									{"assets", Json::object()},
									{"files", Json::object()}};
		for (const auto &sprite: sprites) {
			const int		w	  = sprite.image.width + 2 * border,
							h	  = sprite.image.height + 2 * border;
			size_t			index = 0;
			MaxRects::Score best{MaxRects::no_fit, MaxRects::no_fit,
								 MaxRects::no_fit, MaxRects::no_fit};
			for (size_t i = 0; i < pages.size(); ++i) {
				const auto score = pages[i].packer.find(w, h);
				if (score < best) {
					best  = score;
					index = i;
				}
			}
			if (std::get<0>(best) == MaxRects::no_fit) {
				index = pages.size();
				pages.emplace_back(group.size);
				best = pages.back().packer.find(w, h);
			}
			const auto page_id = group.name + "_" + std::to_string(index);
			place(pages[index], sprite,
				  {std::get<3>(best), std::get<2>(best), w, h}, page_id,
				  metadata.at(sprite.id));
		}
		for (size_t i = 0; i < pages.size(); ++i) {
			auto	  &page = pages[i];
			const auto id	= group.name + "_" + std::to_string(i);
			const auto png = id + ".png", json = id + ".json";
			const Json descriptor = {
				{"width", group.size},
				{"height", group.size},
				{"occupancy_percent",
				 100.0 * page.occupied / (group.size * group.size)},
				{"texture", png},
				{"metadata", json}};
			result["pages"][id] = descriptor;
			for (auto asset = page.assets.begin(); asset != page.assets.end();
				 ++asset)
				result["assets"][asset.key()]["pages"].push_back(id);

			Blah::BufferStream encoded;
			if (!page.image.save_png(encoded))
				throw std::runtime_error("PNG encoding failed for " + id);
			const std::string_view png_bytes(
				reinterpret_cast<const char *>(encoded.data()),
				encoded.length());
			const auto json_bytes =
				Json{{"version", 1}, {"page", id}, {"assets", page.assets}}
					.dump(2) +
				"\n";
			write(output / png, png_bytes);
			write(output / json, json_bytes);
			result["files"][png]  = hash(png_bytes);
			result["files"][json] = hash(json_bytes);
		}
		return result;
	}

	void generate(const fs::path &root, const fs::path &config_path,
				  const fs::path &stage, const fs::path &cache_path,
				  uint64_t tool_hash) {
		const auto			  start	 = Clock::now();
		const auto			  config = Json::parse(read(config_path));
		const int			  size = page_size(config.value("page_size", 2048));
		std::vector<Group>	  groups;
		std::set<std::string> group_names;
		for (const auto &entry: config.at("groups")) {
			auto name = entry.at("name").get<std::string>();
			if (!std::regex_match(name, std::regex("[a-z][a-z0-9_-]*")) ||
				!group_names.insert(name).second)
				throw std::runtime_error("Invalid or duplicate group: " + name);
			Group group{
				name, page_size(entry.value("page_size", size)), {}, {}};
			for (const auto &dir: entry.at("directories")) {
				auto path =
					relative_path(dir.get<std::string>()).generic_string();
				if (path.back() == '/')
					path.pop_back();
				group.directories.push_back(path);
			}
			groups.push_back(std::move(group));
		}
		if (!group_names.count("misc"))
			groups.push_back({"misc", size, {}, {}});
		auto fallback =
			std::find_if(groups.begin(), groups.end(),
						 [](const auto &g) { return g.name == "misc"; });

		std::vector<std::regex> exclusions;
		for (const auto &pattern:
			 config.value("exclude_patterns", std::vector<std::string>{}))
			exclusions.push_back(path_pattern(pattern));
		const auto explicit_ids =
			config.value("exclude_assets", std::set<std::string>{});
		std::set<std::string> candidates;
		std::set<std::string> portable_ids;
		for (const auto &dir: config.at("roots")) {
			for (const auto &entry: fs::recursive_directory_iterator(
					 root / relative_path(dir.get<std::string>()))) {
				if (!entry.is_regular_file())
					continue;
				auto ext = entry.path().extension().string();
				std::transform(
					ext.begin(), ext.end(), ext.begin(),
					[](unsigned char ch) { return std::tolower(ch); });
				if (ext != ".aseprite")
					continue;
				const auto id		= entry.path()
										  .lexically_normal()
										  .lexically_relative(root)
										  .generic_string();
				auto	   portable = id;
				std::transform(
					portable.begin(), portable.end(), portable.begin(),
					[](unsigned char ch) { return std::tolower(ch); });
				if (!candidates.insert(id).second ||
					!portable_ids.insert(portable).second)
					throw std::runtime_error("Duplicate asset identifier: " +
											 id);
			}
		}
		Json				  manifest = {{"version", 1},
										  {"pages", Json::object()},
										  {"assets", Json::object()}};
		std::set<std::string> packed;
		for (const auto &id: candidates) {
			if (explicit_ids.count(id) ||
				std::any_of(exclusions.begin(), exclusions.end(),
							[&](const auto &pattern) {
								return std::regex_match(id, pattern);
							})) {
				manifest["assets"][id] = {{"standalone", id}};
				continue;
			}
			auto group =
				std::find_if(groups.begin(), groups.end(), [&](const auto &g) {
					return std::any_of(
						g.directories.begin(), g.directories.end(),
						[&](const auto &dir) {
							return dir == "." || id.compare(0, dir.size() + 1,
															dir + "/") == 0;
						});
				});
			(group == groups.end() ? fallback : group)->assets.push_back(id);
			packed.insert(id);
		}

		Json	   previous = Json::object();
		const auto stage_id = stage.generic_string();
		if (fs::exists(cache_path)) {
			previous = Json::parse(read(cache_path));
			if (!previous.is_object() ||
				previous.value("stage", stage_id) != stage_id)
				throw std::runtime_error(
					"Atlas cache belongs to another staging directory");
		} else {
			if (fs::exists(stage)) {
				for (const auto &entry: fs::directory_iterator(stage)) {
					// MSBuild creates the manifest's parent before running the packer.
					if (entry.path().filename() != "atlases" ||
						!fs::is_directory(entry.symlink_status()) ||
						!fs::is_empty(entry.path()))
						throw std::runtime_error(
							"Atlas staging directory must be empty on the first run: " +
							stage.string());
				}
			}
			// Claim the dedicated staging directory before the first page is
			// written.
			write_json(cache_path, {{"stage", stage_id}});
		}
		Json cache		= {{"stage", stage_id}};
		Json standalone = Json::object();
		for (auto asset = manifest["assets"].begin();
			 asset != manifest["assets"].end(); ++asset) {
			const auto bytes		= read(root / asset.key());
			const auto fingerprint	= hash(bytes);
			standalone[asset.key()] = fingerprint;
			if (previous.value("tool_hash", uint64_t(0)) == tool_hash &&
				previous.value("standalone", Json::object())
						.value(asset.key(), uint64_t(0)) == fingerprint)
				continue;
			Blah::MemoryStream input(
				reinterpret_cast<const Blah::u8 *>(bytes.data()), bytes.size());
			if (!Aseprite(input).valid())
				throw std::runtime_error(
					asset.key() +
					": invalid or unsupported standalone Aseprite asset");
		}
		cache["standalone"]			 = std::move(standalone);
		cache["tool_hash"]			 = tool_hash;
		const auto			  output = stage / "atlases";
		std::set<std::string> expected{"atlases/manifest.json",
									   "atlases/generation.json"};
		for (const auto &group: groups) {
			Json inputs = {{"tool", tool_hash},
						   {"size", group.size},
						   {"sources", Json::object()}};
			for (const auto &id: group.assets)
				inputs["sources"][id] = hash(read(root / id));
			Json entry;
			if (previous["groups"].contains(group.name) &&
				previous["groups"][group.name].value("inputs", Json()) ==
					inputs) {
				entry = previous["groups"][group.name];
				for (auto file = entry.at("files").begin();
					 file != entry.at("files").end(); ++file) {
					if (!fs::is_regular_file(output / file.key()) ||
						hash(read(output / file.key())) != file.value()) {
						entry = nullptr;
						break;
					}
				}
			}
			if (entry.is_null()) {
				entry			= pack(group, root, output);
				entry["inputs"] = std::move(inputs);
			}
			manifest["pages"].update(entry.at("pages"));
			manifest["assets"].update(entry.at("assets"));
			for (auto file = entry.at("files").begin();
				 file != entry.at("files").end(); ++file)
				expected.insert("atlases/" + file.key());
			cache["groups"][group.name] = std::move(entry);
		}
		for (const auto &entry: fs::recursive_directory_iterator(root)) {
			if (!entry.is_regular_file())
				continue;
			const auto id =
				entry.path().lexically_relative(root).generic_string();
			if (id.rfind("atlases/", 0) == 0)
				throw std::runtime_error("Reserved asset directory: atlases");
			if (packed.count(id) && !config.value("keep_sources", false))
				continue;
			expected.insert(id);
			write(stage / id, read(entry.path()));
		}
		write_json(output / "manifest.json", manifest);
		for (const auto &entry: fs::recursive_directory_iterator(stage)) {
			if (entry.is_regular_file() &&
				!expected.count(
					entry.path().lexically_relative(stage).generic_string()))
				fs::remove(entry.path());
		}
		write_json(cache_path, cache);
		const double ms =
			std::chrono::duration<double, std::milli>(Clock::now() - start)
				.count();
		write_json(output / "generation.json", {{"milliseconds", ms}});
		std::cout << "Generated " << manifest["pages"].size()
				  << " atlas pages in " << ms << " ms\n";
	}
} // namespace

int main(int argc, char **argv) {
	try {
		if (argc != 5)
			throw std::runtime_error("Usage: blah_atlas_packer ASSET_ROOT "
									 "CONFIG STAGING_DIRECTORY CACHE_FILE");
		const auto root		= fs::weakly_canonical(fs::absolute(argv[1]));
		const auto config	= fs::weakly_canonical(fs::absolute(argv[2]));
		const auto stage	= fs::weakly_canonical(fs::absolute(argv[3]));
		const auto cache	= fs::weakly_canonical(fs::absolute(argv[4]));
		const auto contains = [](const fs::path &directory,
								 const fs::path &path) {
			const auto relative = path.lexically_relative(directory);
			return !relative.empty() && *relative.begin() != "..";
		};
		if (contains(root, stage) || contains(stage, root) ||
			contains(stage, config) || contains(stage, cache) ||
			contains(root, cache))
			throw std::runtime_error("Staging directory must be separate from "
									 "source inputs and cache");
		generate(root, config, stage, cache, hash(read(argv[0])));
		return 0;
	} catch (const std::exception &error) {
		std::cerr << "Texture atlas: " << error.what() << '\n';
		return 1;
	}
}
