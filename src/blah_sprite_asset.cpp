#include "internal/blah_atlas_hash.h"
#include <blah_app.h>
#include <blah_sprite_asset.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>

namespace Blah {
	namespace {
		using Json					   = nlohmann::json;
		using Clock					   = std::chrono::steady_clock;
		namespace fs				   = std::filesystem;
		constexpr auto atlas_directory = "assets/atlases/";
		constexpr auto mounted_atlas_directory = "__generated.atlases.";

		struct LoadTimer {
			double			 &total;
			Clock::time_point start = Clock::now();
			~LoadTimer() {
				total += std::chrono::duration<double, std::milli>(
							 Clock::now() - start)
							 .count();
			}
		};

		Json read_json(const std::string &path) {
			std::ifstream file(path, std::ios::binary);
			if (!file)
				throw std::runtime_error("Missing atlas metadata: " + path);
			return Json::parse(file);
		}

		Color color(const Json &value) {
			const auto rgba = value.get<std::array<u8, 4>>();
			return Color(rgba[0], rgba[1], rgba[2], rgba[3]);
		}

		void read_userdata(Aseprite::UserData &out, const Json &value) {
			const auto data = value.find("userdata");
			if (data != value.end()) {
				out.text =
					data->at("text").get_ref<const std::string &>().c_str();
				out.color = color(data->at("color"));
			}
		}

		Recti rect(const Json &value) {
			const auto r = value.get<std::array<int, 4>>();
			return Recti(r[0], r[1], r[2], r[3]);
		}

		bool inside(const Recti &region, int width, int height) {
			return region.x >= 0 && region.y >= 0 && region.w > 0 &&
				   region.h > 0 && region.x <= width - region.w &&
				   region.y <= height - region.h;
		}

#ifdef BLAH_NO_SHARED_PTR
		// The engine's alternate Ref implementation exposes strong counts only.
		struct CachedTexture {
			TextureRef	   texture;
			CachedTexture &operator=(const TextureRef &value) {
				texture = value;
				return *this;
			}
			TextureRef lock() const {
				return texture;
			}
			bool expired() const {
				return texture.use_count() <= 1;
			}
			void trim() {
				if (expired())
					texture.reset();
			}
		};
#else
		using CachedTexture = std::weak_ptr<Texture>;
#endif

		struct Page {
			AtlasPageStats		 stats;
			std::string			 png, metadata;
			Json				 assets;
			CachedTexture		 texture;
			std::weak_ptr<Image> pixels;
			std::shared_ptr<Image> validated_pixels;
			std::string			   encoded;
		};
	} // namespace

	struct SpriteAsset::Frame {
		std::shared_ptr<Page>		   page;
		Recti						   region;
		TextureRef					   texture;
		mutable std::shared_ptr<Image> pixels;
	};

	struct SpriteAssetStore {
		std::map<std::string, std::weak_ptr<SpriteAsset>> assets;
		std::map<std::pair<std::string, int>, CachedTexture>
													 standalone_textures;
		std::map<std::string, std::shared_ptr<Page>> pages;
		Json										 manifest;
		double										 generation_ms	  = 0;
		double										 loading_ms		  = 0;
		bool										 manifest_checked = false;

		void load_manifest() {
			if (manifest_checked)
				return;
			const std::string path =
				std::string(atlas_directory) + "manifest.json";
			if (!fs::exists(path)) {
				manifest_checked = true;
				return;
			}
			auto index = read_json(path);
			if (index.at("version") != 1 || !index.at("assets").is_object() ||
				!index.at("pages").is_object())
				throw std::runtime_error("Invalid atlas manifest: " + path);
			std::map<std::string, std::shared_ptr<Page>> parsed_pages;
			for (auto item = index["pages"].begin();
				 item != index["pages"].end(); ++item) {
				const int w = item->at("width"), h = item->at("height");
				if ((w != 2048 && w != 4096) || h != w)
					throw std::runtime_error("Invalid page dimensions: " +
											 item.key());
				auto page	= std::make_shared<Page>();
				page->stats = {item.key().c_str(), w, h,
							   item->at("occupancy_percent")};
				page->png =
					atlas_directory + item->at("texture").get<std::string>();
				page->metadata =
					atlas_directory + item->at("metadata").get<std::string>();
				parsed_pages.emplace(item.key(), std::move(page));
			}
			const std::string timing =
				std::string(atlas_directory) + "generation.json";
			if (fs::exists(timing))
				generation_ms = read_json(timing).at("milliseconds");
			pages.merge(parsed_pages);
			manifest		 = std::move(index["assets"]);
			manifest_checked = true;
		}

		void packed(
			SpriteAsset &asset, const std::string &id, const Json &listing,
			const std::map<std::string, std::shared_ptr<Page>> &atlas_pages) {
			const Json *first = nullptr;
			for (const auto &name: listing.at("pages")) {
				auto page = atlas_pages.at(name.get<std::string>());
				if (page->assets.is_null()) {
					auto metadata = read_json(page->metadata);
					if (metadata.at("version") != 1 ||
						metadata.at("page") != name ||
						!metadata.at("assets").is_object())
						throw std::runtime_error("Invalid page metadata: " +
												 page->metadata);
					page->assets = std::move(metadata["assets"]);
				}
				const auto &source = page->assets.at(id);
				auto	   &data   = asset.m_data;
				const int	width  = source.at("width"),
							height = source.at("height");
				const int	count  = source.at("frame_count");
				if (width <= 0 || height <= 0 || count <= 0 || count > 65535)
					throw std::runtime_error(
						"Invalid sprite dimensions or frame count");
				if (!first) {
					first		   = &source;
					const int mode = source.at("mode");
					if (mode != 1 && mode != 2 && mode != 4)
						throw std::runtime_error("Invalid sprite color mode");
					data.mode	= static_cast<Aseprite::Modes>(mode);
					data.width	= width;
					data.height = height;
					data.frames.resize(count);
					asset.m_frames.resize(count);
					for (const auto &value: source.at("tags")) {
						data.tags.emplace_back();
						auto &tag  = data.tags.back();
						tag.name   = value.at("name")
										 .get_ref<const std::string &>()
										 .c_str();
						tag.from   = value.at("from");
						tag.to	   = value.at("to");
						tag.repeat = value.at("repeat");
						const int direction = value.at("direction");
						if (tag.from < 0 || tag.from > tag.to ||
							tag.to >= count || direction < 0 || direction > 3)
							throw std::runtime_error("Invalid animation tag");
						tag.loops =
							static_cast<Aseprite::LoopDirections>(direction);
						tag.color = color(value.at("color"));
						read_userdata(tag.userdata, value);
					}
					for (const auto &value: source.at("slices")) {
						data.slices.emplace_back();
						auto &slice		  = data.slices.back();
						slice.name		  = value.at("name")
												.get_ref<const std::string &>()
												.c_str();
						slice.frame		  = value.at("frame");
						const auto bounds = rect(value.at("bounds"));
						slice.origin	  = Point(bounds.x, bounds.y);
						slice.width		  = bounds.w;
						slice.height	  = bounds.h;
						if (slice.frame < 0 || slice.frame >= count ||
							bounds.w <= 0 || bounds.h <= 0)
							throw std::runtime_error("Invalid slice key");
						if ((slice.has_pivot = !value.at("pivot").is_null())) {
							const auto pivot =
								value.at("pivot").get<std::array<int, 2>>();
							slice.pivot = Point(pivot[0], pivot[1]);
						}
						if ((slice.has_center = !value.at("center").is_null()))
							slice.center = rect(value.at("center"));
						read_userdata(slice.userdata, value);
					}
				} else if (data.width != width || data.height != height ||
						   data.frames.size() != count ||
						   source.at("mode") != first->at("mode") ||
						   source.at("tags") != first->at("tags") ||
						   source.at("slices") != first->at("slices")) {
					throw std::runtime_error(
						"Inconsistent sprite metadata across pages");
				}
				for (const auto &value: source.at("frames")) {
					const int  index	= value.at("index"),
							   duration = value.at("duration_ms");
					const auto region	= rect(value.at("rect"));
					const std::array<int, 2> zero{};
					if (value.at("origin").get<std::array<int, 2>>() != zero ||
						value.at("trim_offset").get<std::array<int, 2>>() !=
							zero ||
						index < 0 || index >= count || duration < 0 ||
						duration > 65535 || region.w != width ||
						region.h != height || value.at("page") != name ||
						!inside(region, page->stats.width,
								page->stats.height) ||
						asset.m_frames[index].page)
						throw std::runtime_error(
							"Invalid or duplicate frame rectangle");
					asset.m_frames[index].page	 = page;
					asset.m_frames[index].region = region;
					data.frames[index].duration	 = duration;
				}
			}
			if (asset.m_frames.empty())
				throw std::runtime_error("Asset has no atlas frames");
			for (const auto &frame: asset.m_frames)
				if (!frame.page)
					throw std::runtime_error("Missing atlas frame");
			asset.m_data.m_valid = true;
		}

		void prune_pages() {
			for (auto it = pages.begin(); it != pages.end();) {
				if (!it->second->encoded.empty() &&
					it->second.use_count() == 1 &&
					it->second->texture.expired())
					it = pages.erase(it);
				else
					++it;
			}
		}

		std::shared_ptr<Page> mounted_page(const VirtualFileSystem::File &file,
										   const std::string			 &key,
										   const std::string &page_id,
										   const Json &descriptor, int width,
										   int height) {
			const auto existing = pages.find(key);
			if (file.immutable() && existing != pages.end())
				return existing->second;

			auto read_page_file = [&](const char *field, const char *suffix,
									  size_t limit) {
				const auto filename = page_id + suffix;
				if (descriptor.at(field) != filename)
					throw std::runtime_error("Invalid atlas page filename");
				const auto resource = file.resolve_sibling(
					std::string(mounted_atlas_directory) + filename);
				if (!resource)
					throw std::runtime_error("Missing atlas resource " +
											 filename);
				return resource.read_text(limit);
			};
			const auto metadata =
				read_page_file("metadata", ".json", 32 * 1024 * 1024);
			auto encoded = read_page_file("texture", ".png", 80 * 1024 * 1024);
			if (descriptor.at("metadata_hash") != atlas_hash(metadata) ||
				descriptor.at("texture_hash") != atlas_hash(encoded))
				throw std::runtime_error(
					"Atlas page differs from its manifest");
			if (existing != pages.end())
				return existing->second;

			auto document = Json::parse(metadata);
			if (document.at("version") != 1 || document.at("page") != page_id ||
				!document.at("assets").is_object())
				throw std::runtime_error("Invalid atlas page metadata");
			const auto png_dimension = [&](size_t offset) {
				uint32_t value = 0;
				for (size_t i = offset; i < offset + 4; ++i)
					value =
						(value << 8) | static_cast<unsigned char>(encoded[i]);
				return value;
			};
			if (encoded.size() < 24 ||
				encoded.compare(0, 8, "\x89PNG\r\n\x1a\n") ||
				encoded.compare(12, 4, "IHDR") ||
				png_dimension(16) != static_cast<uint32_t>(width) ||
				png_dimension(20) != static_cast<uint32_t>(height))
				throw std::runtime_error("Invalid atlas PNG header");

			auto page			   = std::make_shared<Page>();
			page->stats			   = {page_id.c_str(), width, height,
									  descriptor.at("occupancy_percent")};
			page->assets		   = std::move(document["assets"]);
			page->encoded		   = std::move(encoded);
			page->validated_pixels = pixels(*page);
			if (!page->validated_pixels->pixels ||
				page->validated_pixels->width != width ||
				page->validated_pixels->height != height)
				throw std::runtime_error("Invalid atlas PNG");
			pages.emplace(key, page);
			return page;
		}

		std::shared_ptr<Image> pixels(Page &page) {
			if (auto cached = page.pixels.lock())
				return cached;
			if (!page.encoded.empty()) {
				MemoryStream stream(
					reinterpret_cast<const u8 *>(page.encoded.data()),
					page.encoded.size());
				auto image	= std::make_shared<Image>(stream);
				page.pixels = image;
				return image;
			}
			LoadTimer			  timer{loading_ms};
			std::ifstream		  input(page.png, std::ios::binary);
			const std::vector<u8> bytes((std::istreambuf_iterator<char>(input)),
										{});
			if (input.bad() || bytes.empty()) {
				Log::error("Missing atlas texture: %s", page.png.c_str());
				return {};
			}
			MemoryStream stream(bytes.data(), bytes.size());
			auto		 image = std::make_shared<Image>(stream);
			if (!image->pixels || image->width != page.stats.width ||
				image->height != page.stats.height) {
				Log::error("Invalid atlas texture: %s", page.png.c_str());
				return {};
			}
			page.pixels = image;
			return image;
		}
	};

	namespace {
		SpriteAssetStore &store() {
			static SpriteAssetStore value;
			return value;
		}
	} // namespace

	SpriteAsset::SpriteAsset()	= default;
	SpriteAsset::~SpriteAsset() = default;

	std::shared_ptr<SpriteAsset> SpriteAsset::load(const FilePath &path) {
		auto	  &cache = store();
		LoadTimer  timer{cache.loading_ms};
		const auto normalized =
			fs::path(path.cstr()).lexically_normal().generic_string();
		if (auto existing = cache.assets[normalized].lock())
			return existing;
		auto asset = std::shared_ptr<SpriteAsset>(new SpriteAsset);
		try {
			const bool bundled = normalized.rfind("assets/", 0) == 0;
			if (bundled)
				cache.load_manifest();
			const auto id = bundled ? normalized.substr(7) : std::string();
			const auto entry =
				bundled ? cache.manifest.find(id) : cache.manifest.end();
			if (entry != cache.manifest.end() &&
				!entry->contains("standalone")) {
				cache.packed(*asset, id, *entry, cache.pages);
			} else {
				const auto standalone =
					entry == cache.manifest.end()
						? normalized
						: "assets/" +
							  entry->at("standalone").get<std::string>();
				std::ifstream file(standalone, std::ios::binary);
				if (!file) {
					if (entry != cache.manifest.end())
						Log::error("Missing standalone sprite asset: %s",
								   standalone.c_str());
					return {};
				}
				const std::vector<u8> bytes(
					(std::istreambuf_iterator<char>(file)), {});
				MemoryStream stream(bytes.data(), bytes.size());
				asset->m_data = Aseprite(stream);
				if (file.bad() || !asset->m_data.valid())
					throw std::runtime_error(
						"Invalid or unsupported Aseprite file");
				asset->m_frames.resize(asset->m_data.frames.size());
				asset->m_path = standalone;
			}
		} catch (const std::exception &error) {
			Log::error("Sprite asset %s: %s", path.cstr(), error.what());
			return {};
		}
		cache.assets[normalized] = asset;
		return asset;
	}

	std::shared_ptr<SpriteAsset>
	SpriteAsset::load_atlas(const VirtualFileSystem::File &file,
							std::string_view original, std::string &revision) {
		const auto manifest = file.resolve_sibling(
			std::string(mounted_atlas_directory) + "manifest.json");
		if (!manifest)
			return {};

		auto	 &cache = store();
		LoadTimer timer{cache.loading_ms};
		try {
			const auto index =
				Json::parse(manifest.read_text(32 * 1024 * 1024));
			if (index.at("version") != 1)
				throw std::runtime_error("Unsupported atlas manifest version");
			const auto &id	   = file.metadata().path;
			const auto &assets = index.at("assets");
			const auto	entry  = assets.find(id);
			if (entry == assets.end() || entry->contains("standalone") ||
				entry->at("source_hash") != atlas_hash(original))
				return {};
			cache.prune_pages();

			std::map<std::string, std::shared_ptr<Page>> pages;
			for (const auto &name: entry->at("pages")) {
				const auto page_id = name.get<std::string>();
				if (page_id.empty() ||
					page_id.find_first_not_of(
						"abcdefghijklmnopqrstuvwxyz0123456789_-") !=
						std::string::npos)
					throw std::runtime_error("Invalid atlas page identifier");

				const auto &descriptor = index.at("pages").at(page_id);
				const int	w		   = descriptor.at("width"),
							h		   = descriptor.at("height");
				if (w <= 0 || w > 4096 || h <= 0 || h > 4096)
					throw std::runtime_error("Invalid atlas page dimensions");
				if (App::is_running() && App::renderer().max_texture_size > 0 &&
					std::max(w, h) > App::renderer().max_texture_size)
					return {};
				const auto key = ":" + std::to_string(file.mount_id()) + "/" +
								 page_id + "/" + descriptor.dump();
				pages.emplace(page_id, cache.mounted_page(file, key, page_id,
														  descriptor, w, h));
				revision += key;
			}
			auto asset = std::shared_ptr<SpriteAsset>(new SpriteAsset);
			cache.packed(*asset, id, *entry, pages);
			return asset;
		} catch (const std::exception &error) {
			Log::warn("Atlas for %s: %s", file.metadata().path.c_str(),
					  error.what());
			return {};
		}
	}

	std::shared_ptr<SpriteAsset> SpriteAsset::load(Stream &stream, Aseprite::Limits limits) {
		auto asset = std::shared_ptr<SpriteAsset>(new SpriteAsset);
		asset->m_data = Aseprite(stream, limits);
		if (!asset->m_data.valid())
			return {};
		asset->m_frames.resize(asset->m_data.frames.size());
		return asset;
	}

	const Aseprite &SpriteAsset::metadata() const {
		return m_data;
	}

	const Aseprite &SpriteAsset::decoded() const {
		// Packed frames are immutable to asset users. Populate the
		// compatibility view only if a caller actually asks for the decoded
		// file.
		auto &data = m_data;
		for (int i = 0; i < data.frames.size(); ++i)
			if (!data.frames[i].image.pixels)
				data.frames[i].image =
					image(i, Recti(0, 0, data.width, data.height));
		return data;
	}

	Image SpriteAsset::image(int frame, const Recti &region) const {
		if (frame < 0 || frame >= m_data.frames.size() ||
			!inside(region, m_data.width, m_data.height))
			return {};
		const auto &source = m_frames[frame];
		if (!source.page || m_data.frames[frame].image.pixels)
			return m_data.frames[frame].image.get_sub_image(region);
		if (!source.pixels)
			source.pixels = store().pixels(*source.page);
		return source.pixels
				   ? source.pixels->get_sub_image(
						 Recti(source.region.x + region.x,
							   source.region.y + region.y, region.w, region.h))
				   : Image();
	}

	Subtexture SpriteAsset::subtexture(int frame, const Recti &region) {
		if (frame < 0 || frame >= m_data.frames.size() ||
			!inside(region, m_data.width, m_data.height))
			return {};
		auto &source = m_frames[frame];
		if (!source.texture) {
			auto	  &cache = store();
			const auto limit = App::renderer().max_texture_size;
			const int w = source.page ? source.page->stats.width : m_data.width;
			const int h =
				source.page ? source.page->stats.height : m_data.height;
			if (limit > 0 && (w > limit || h > limit)) {
				Log::error("Texture %dx%d exceeds backend limit %d", w, h,
						   limit);
				return {};
			}
			if (source.page) {
				// GPU ownership follows the handles and the Subtextures
				// returned to callers.
				source.texture = source.page->texture.lock();
				if (!source.texture) {
					if (auto pixels = cache.pixels(*source.page)) {
						LoadTimer timer{cache.loading_ms};
						source.texture = Texture::create(*pixels);
						if (source.texture)
							source.texture->m_atlas_page = true;
						source.page->texture = source.texture;
						source.page->validated_pixels.reset();
					}
				}
			} else if (m_path.empty()) {
				source.texture = Texture::create(m_data.frames[frame].image);
			} else {
				auto &cached   = cache.standalone_textures[{m_path, frame}];
				source.texture = cached.lock();
				if (!source.texture) {
					LoadTimer timer{cache.loading_ms};
					source.texture =
						Texture::create(m_data.frames[frame].image);
					cached = source.texture;
				}
			}
		}
		if (!source.texture)
			return {};
		return {source.texture,
				Rectf(source.region.x + region.x, source.region.y + region.y,
					  region.w, region.h)};
	}

	Subtexture SpriteAsset::subtexture(int frame) {
		return subtexture(frame, Recti(0, 0, m_data.width, m_data.height));
	}

	SpriteAssetStats SpriteAsset::diagnostics() {
		auto			&cache = store();
		SpriteAssetStats stats;
		cache.prune_pages();
		stats.generation_ms = cache.generation_ms;
		stats.loading_ms	= cache.loading_ms;
		for (const auto &[id, page]: cache.pages) {
			stats.pages.push_back(page->stats);
			if (!page->texture.expired())
				stats.atlas_gpu_bytes +=
					u64(page->stats.width) * page->stats.height * 4;
		}
		for (auto entry = cache.standalone_textures.begin();
			 entry != cache.standalone_textures.end();) {
			if (!entry->second.expired()) {
				const auto texture = entry->second.lock();
				stats.standalone_gpu_bytes +=
					u64(texture->width()) * texture->height() * 4;
				++entry;
			} else {
				entry = cache.standalone_textures.erase(entry);
			}
		}
		return stats;
	}
	namespace Internal {
		void reset_sprite_assets() {
			store() = SpriteAssetStore{};
		}

#ifdef BLAH_NO_SHARED_PTR
		void trim_sprite_textures() {
			auto &cache = store();
			for (auto &[id, page]: cache.pages)
				page->texture.trim();
			cache.prune_pages();
			for (auto entry = cache.standalone_textures.begin();
				 entry != cache.standalone_textures.end();) {
				if (entry->second.expired())
					entry = cache.standalone_textures.erase(entry);
				else
					++entry;
			}
		}
#endif
	} // namespace Internal

} // namespace Blah
