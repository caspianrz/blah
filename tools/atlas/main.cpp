#include "internal/blah_asset_glob.h"
#include "max_rects.h"
#include "package_atlas.h"
#ifdef BLAH_PAK_ATLASES
#include "internal/blah_pak.h"
#endif
#include "internal/blah_atlas_hash.h"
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


	std::string read(const fs::path &path) {
#ifdef BLAH_PAK_ATLASES
		Blah::Pak::require_real_path(path);
#endif
		std::ifstream file(path, std::ios::binary);
		if (!file)
			throw std::runtime_error("Cannot read " + path.string());
		std::string bytes((std::istreambuf_iterator<char>(file)), {});
		if (file.bad())
			throw std::runtime_error("Read failed for " + path.string());
		return bytes;
	}

	void write(const fs::path &path, std::string_view bytes) {
#ifdef BLAH_PAK_ATLASES
		Blah::Pak::require_real_path(path);
#endif
		fs::create_directories(path.parent_path());
		if (fs::exists(path) && read(path) == bytes)
			return;
		auto temporary = path;
		temporary += ".tmp";
#ifdef BLAH_PAK_ATLASES
		Blah::Pak::require_real_path(temporary);
#endif
		std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
		file.write(bytes.data(), bytes.size());
		file.close();
		if (!file)
			throw std::runtime_error("Write failed for " + path.string());
#if defined(BLAH_PAK_ATLASES) && defined(_WIN32)
		if (!MoveFileExW(temporary.c_str(), path.c_str(),
						 MOVEFILE_REPLACE_EXISTING))
			throw std::runtime_error("Cannot publish " + path.u8string());
#else
		fs::rename(temporary, path);
#endif
	}

	void write_json(const fs::path &path, const Json &json) {
		write(path, json.dump(2) + "\n");
	}

	using Blah::atlas_hash;

	int page_size(int size) {
		if (size != 2048 && size != 4096)
			throw std::runtime_error("Page size must be 2048 or 4096");
		return size;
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
		int						 padding = 2, extrusion = 2;
		bool					 packaged = false;
	};

	struct Sprite {
		std::string id;
		int			index;
		int			duration;
		Image		image;
	};

	Json userdata(const Aseprite::UserData &data) {
		return {{"text", data.text.cstr()},
				{"color",
				 {data.color.r, data.color.g, data.color.b, data.color.a}}};
	}

	Json sprite_metadata(const Aseprite &ase) {
		Json tags = Json::array(), slices = Json::array();
		for (const auto &tag: ase.tags)
			tags.push_back(
				{{"name", tag.name.cstr()},
				 {"from", tag.from},
				 {"to", tag.to},
				 {"direction", int(tag.loops)},
				 {"repeat", tag.repeat},
				 {"userdata", userdata(tag.userdata)},
				 {"color",
				  {tag.color.r, tag.color.g, tag.color.b, tag.color.a}}});
		for (const auto &slice: ase.slices) {
			slices.push_back(
				{{"name", slice.name.cstr()},
				 {"frame", slice.frame},
				 {"userdata", userdata(slice.userdata)},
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
		explicit Page(int size) : packer(size) {
		}
		MaxRects packer;
		int		 occupied = 0, extent = 1;
		std::vector<std::pair<const Sprite *, AtlasRect>> frames;

		void place(const Sprite &sprite, const AtlasRect &allocated) {
			packer.place(allocated);
			extent = std::max(
				{extent, allocated.x + allocated.w, allocated.y + allocated.h});
			occupied += sprite.image.width * sprite.image.height;
			frames.emplace_back(&sprite, allocated);
		}
	};

	void draw_frame(Image &image, Json &assets, const Sprite &sprite,
					const AtlasRect &allocated, const std::string &page_id,
					const Json &metadata, const Group &group) {
		const int extrusion = group.extrusion,
				  border	= group.padding + extrusion;
		const int w = sprite.image.width, h = sprite.image.height;
		const int x = allocated.x + border, y = allocated.y + border;
		for (int dy = -extrusion; dy < h + extrusion; ++dy)
			for (int dx = -extrusion; dx < w + extrusion; ++dx)
				image.pixels[(y + dy) * image.width + x + dx] =
					sprite.image.pixels[std::clamp(dy, 0, h - 1) * w +
										std::clamp(dx, 0, w - 1)];

		if (!assets.contains(sprite.id))
			assets[sprite.id] = metadata;
		const double size = image.width;
		assets[sprite.id]["frames"].push_back(
			{{"index", sprite.index},
			 {"duration_ms", sprite.duration},
			 {"page", page_id},
			 {"rect", {x, y, w, h}},
			 {"uv", {x / size, y / size, (x + w) / size, (y + h) / size}},
			 {"origin", {0, 0}},
			 {"trim_offset", {0, 0}}});
	}

	Json pack(const Group							&group,
			  const std::map<std::string, fs::path> &sources,
			  const fs::path &output, const Json &fingerprints = Json()) {
		std::vector<Sprite> sprites;
		Json				metadata = Json::object();
		Json				result	 = {{"pages", Json::object()},
										{"assets", Json::object()},
										{"files", Json::object()}};
		const int			border	 = group.padding + group.extrusion;
		for (const auto &id: group.assets) {
			const auto bytes = read(sources.at(id));
			if (!fingerprints.is_null() &&
				atlas_hash(bytes) != fingerprints.at(id))
				throw std::runtime_error(
					id + ": source changed during atlas generation");
			Blah::MemoryStream input(
				reinterpret_cast<const Blah::u8 *>(bytes.data()), bytes.size());
			Aseprite	ase(input, {group.size, 4096, 4096, 64 * 1024 * 1024});
			const char *reason = nullptr;
			if (!ase.valid())
				reason = "invalid, unsupported, or exceeds atlas decode limits";
			else if (ase.width + 2 * border > group.size ||
					 ase.height + 2 * border > group.size)
				reason =
					"sprite exceeds page dimensions with padding and extrusion";
			else if (group.packaged && ase.mode == Aseprite::Modes::Indexed)
				reason = "indexed palette data requires the source asset";
			if (reason) {
				if (!group.packaged)
					throw std::runtime_error(id + ": " + reason);
				std::cerr << "Texture atlas: " << id << ": " << reason << '\n';
				result["assets"][id] = {{"standalone", id}, {"reason", reason}};
				continue;
			}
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
			pages[index].place(sprite,
							   {std::get<3>(best), std::get<2>(best), w, h});
		}
		for (size_t i = 0; i < pages.size(); ++i) {
			auto	  &page = pages[i];
			const auto id	= group.name + "_" + std::to_string(i);
			const auto png = id + ".png", json = id + ".json";
			int		   size = group.size;
			if (group.packaged) {
				size = 1;
				while (size < page.extent)
					size *= 2;
			}
			Image image(size, size);
			Json  assets = Json::object();
			for (const auto &[sprite, allocated]: page.frames)
				draw_frame(image, assets, *sprite, allocated, id,
						   metadata.at(sprite->id), group);
			const Json descriptor = {
				{"width", size},
				{"height", size},
				{"occupancy_percent", 100.0 * page.occupied / (size * size)},
				{"texture", png},
				{"metadata", json}};
			result["pages"][id] = descriptor;
			for (auto asset = assets.begin(); asset != assets.end(); ++asset)
				result["assets"][asset.key()]["pages"].push_back(id);

			Blah::BufferStream encoded;
			if (!image.save_png(encoded))
				throw std::runtime_error("PNG encoding failed for " + id);
			const std::string_view png_bytes(
				reinterpret_cast<const char *>(encoded.data()),
				encoded.length());
			const auto json_bytes =
				Json{{"version", 1}, {"page", id}, {"assets", assets}}.dump(2) +
				"\n";
			write(output / png, png_bytes);
			write(output / json, json_bytes);
			result["files"][png]  = atlas_hash(png_bytes);
			result["files"][json] = atlas_hash(json_bytes);
			if (group.packaged) {
				result["pages"][id]["texture_hash"]	 = result["files"][png];
				result["pages"][id]["metadata_hash"] = result["files"][json];
			}
		}
		return result;
	}

	Json cached_group(const Group							&group,
					  const std::map<std::string, fs::path> &sources,
					  const fs::path &output, const Json &previous,
					  Json inputs) {
		const auto &cached = previous.value(group.name, Json::object());
		if (cached.value("inputs", Json()) == inputs) {
			const auto &files	= cached.at("files");
			bool		current = files.is_object();
			for (auto file = files.begin(); current && file != files.end();
				 ++file)
				current =
					file.value().is_number_unsigned() &&
					fs::path(file.key()).filename() == fs::path(file.key()) &&
					fs::is_regular_file(output / file.key()) &&
					atlas_hash(read(output / file.key())) == file.value();
			if (current)
				return cached;
		}
		auto entry		= pack(group, sources, output, inputs.at("sources"));
		entry["inputs"] = std::move(inputs);
		return entry;
	}

#ifndef BLAH_PAK_ATLASES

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

		const auto exclusions =
			config.value("exclude_patterns", std::vector<std::string>{});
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
				Blah::AssetGlob::matches_any(exclusions, id)) {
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
			const auto fingerprint	= atlas_hash(bytes);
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
				inputs["sources"][id] = atlas_hash(read(root / id));
			std::map<std::string, fs::path> sources;
			for (const auto &id: group.assets)
				sources.emplace(id, root / id);
			auto entry = cached_group(group, sources, output,
									  previous.value("groups", Json::object()),
									  std::move(inputs));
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
#endif
} // namespace

#ifndef BLAH_PAK_ATLASES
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
		generate(root, config, stage, cache, atlas_hash(read(argv[0])));
		return 0;
	} catch (const std::exception &error) {
		std::cerr << "Texture atlas: " << error.what() << '\n';
		return 1;
	}
}

#else
std::vector<std::string>
Blah::generate_package_atlases(const std::map<std::string, fs::path> &sources,
							   const fs::path &config_path,
							   const fs::path &output, const fs::path &tool,
							   std::map<std::string, uint64_t> &signatures) {
	const auto config	  = Json::parse(read(config_path));
	const auto cache_path = output / "cache.json";
	if (!fs::exists(cache_path) && fs::exists(output) && !fs::is_empty(output))
		throw std::runtime_error(
			"Atlas cache directory must be empty on the first run");
	if (!fs::exists(cache_path))
		write_json(cache_path, Json::object());
	const auto previous = Json::parse(read(cache_path));
	const auto tool_hash =
		fs::is_regular_file(tool) ? atlas_hash(read(fs::canonical(tool))) : 0;
	const int size		= page_size(config.value("max_size", 2048));
	const int padding	= config.value("padding", 2),
			  extrusion = config.value("extrude", 1);
	if (padding < 0 || extrusion < 0 || padding > 64 || extrusion > 64)
		throw std::runtime_error(
			"Atlas padding and extrusion must be between 0 and 64");
	std::set<std::string>							names;
	std::map<std::string, std::vector<std::string>> includes;
	std::vector<Group>								groups;
	const auto										exclusions =
		config.value("exclude_patterns", std::vector<std::string>{});
	for (const auto &entry:
		 config.value("enabled", true) ? config.at("groups") : Json::array()) {
		const auto name = entry.at("name").get<std::string>();
		if (!std::regex_match(name, std::regex("[a-z][a-z0-9_-]*")) ||
			!names.insert(name).second)
			throw std::runtime_error("Invalid or duplicate group: " + name);
		includes.emplace(name,
						 entry.at("include").get<std::vector<std::string>>());
		groups.push_back({name,
						  page_size(entry.value("max_size", size)),
						  {},
						  {},
						  padding,
						  extrusion,
						  true});
	}
	Json fingerprints = Json::object();
	for (const auto &[id, source]: sources) {
		auto ext = source.extension().u8string();
		std::transform(ext.begin(), ext.end(), ext.begin(),
					   [](unsigned char ch) { return std::tolower(ch); });
		if (ext != ".aseprite" || Blah::AssetGlob::matches_any(exclusions, id))
			continue;
		for (auto &group: groups)
			if (Blah::AssetGlob::matches_any(includes.at(group.name), id)) {
				if (fs::file_size(source) > 256ull * 1024 * 1024) {
					std::cerr << "Texture atlas: " << id
							  << ": source exceeds atlas read limit\n";
					break;
				}
				group.assets.push_back(id);
				fingerprints[id] = atlas_hash(read(source));
				break;
			}
	}
	Json manifest = {
		{"version", 1}, {"pages", Json::object()}, {"assets", Json::object()}};
	Json				  cache = Json::object();
	std::set<std::string> files{"manifest.json"};
	for (const auto &group: groups) {
		Json inputs = {{"tool", tool_hash},
					   {"size", group.size},
					   {"padding", padding},
					   {"extrude", extrusion},
					   {"sources", Json::object()}};
		for (const auto &id: group.assets)
			inputs["sources"][id] = fingerprints.at(id);
		auto entry = cached_group(group, sources, output,
								  tool_hash ? previous : Json::object(),
								  std::move(inputs));
		manifest["pages"].update(entry.at("pages"));
		manifest["assets"].update(entry.at("assets"));
		for (auto file = entry.at("files").begin();
			 file != entry.at("files").end(); ++file) {
			files.insert(file.key());
			signatures["__generated/atlases/" + file.key()] = file.value();
		}
		cache[group.name] = std::move(entry);
	}
	for (auto asset = manifest["assets"].begin();
		 asset != manifest["assets"].end(); ++asset) {
		const uint64_t fingerprint	 = fingerprints.at(asset.key());
		asset.value()["source_hash"] = fingerprint;
		signatures[asset.key()]		 = fingerprint;
	}
	const auto manifest_bytes = manifest.dump(2) + "\n";
	write(output / "manifest.json", manifest_bytes);
	signatures["__generated/atlases/manifest.json"] =
		atlas_hash(manifest_bytes);
	const std::regex page_filename(
		"[a-z][a-z0-9_-]*_[0-9]+\\.(png|json)(\\.tmp)?");
	for (const auto &entry: fs::directory_iterator(output)) {
		const auto name = entry.path().filename().u8string();
		if (!files.count(name) && std::regex_match(name, page_filename))
			fs::remove(entry.path());
	}
	write_json(cache_path, cache);
	return {files.begin(), files.end()};
}
#endif
