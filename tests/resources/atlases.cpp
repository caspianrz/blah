#include <blah_app.h>
#include <blah_resource_manager.h>
#include <blah_scene2d_render.h>

#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
	using namespace Blah;
	namespace fs = std::filesystem;
	using Bytes	 = std::string;

	void check(bool condition, const char *message) {
		if (!condition)
			throw std::runtime_error(message);
	}

	void number(Bytes &bytes, unsigned value, int width = 2) {
		for (int i = 0; i < width; ++i)
			bytes.push_back(static_cast<char>(value >> (i * 8)));
	}

	void name(Bytes &bytes, const std::string &value) {
		number(bytes, value.size());
		bytes += value;
	}

	void chunk(Bytes &frame, int type, const Bytes &data) {
		number(frame, data.size() + 6, 4);
		number(frame, type);
		frame += data;
	}

	void write(const fs::path &path, const Bytes &bytes) {
		fs::create_directories(path.parent_path());
		std::ofstream out(path, std::ios::binary);
		out.write(bytes.data(), bytes.size());
		check(bool(out), "Could not write fixture");
	}

	void sprite(const fs::path &path, int size, int duration,
				bool indexed = false) {
		Bytes layer;
		number(layer, 1);
		layer.append(10, '\0');
		layer.push_back(char(255));
		layer.append(3, '\0');
		name(layer, "paint");

		Bytes tag;
		number(tag, 1);
		tag.append(10, '\0');
		number(tag, 1);
		tag.push_back(3);
		number(tag, 2);
		tag.append(10, '\0');
		name(tag, "loop");

		Bytes slice;
		number(slice, 1, 4);
		number(slice, 3, 4);
		number(slice, 0, 4);
		name(slice, "button");
		for (unsigned value: {0, 0, 0, 2, 2, 0, 0, 1, 1, 1, 1})
			number(slice, value, 4);

		Bytes frames;
		for (int i = 0; i < 2; ++i) {
			Bytes cel(6, '\0');
			cel.push_back(char(255));
			cel.append(9, '\0');
			number(cel, 1);
			number(cel, 1);
			if (indexed)
				cel.push_back(1);
			else {
				cel.push_back(char(80 + i));
				cel += Bytes("\x10\x20\xff", 3);
			}

			Bytes chunks;
			if (i == 0) {
				chunk(chunks, 0x2004, layer);
				chunk(chunks, 0x2018, tag);
				chunk(chunks, 0x2022, slice);
				if (indexed)
					chunk(chunks, 0x0011,
						  Bytes("\x01\x00\x01\x01\xff\x20\x10", 7));
			}
			chunk(chunks, 0x2005, cel);
			number(frames, chunks.size() + 16, 4);
			number(frames, 0xf1fa);
			number(frames, i ? 1 : (indexed ? 5 : 4));
			number(frames, duration + i);
			frames.append(6, '\0');
			frames += chunks;
		}

		Bytes bytes;
		number(bytes, frames.size() + 128, 4);
		number(bytes, 0xa5e0);
		number(bytes, 2);
		number(bytes, size);
		number(bytes, size);
		number(bytes, indexed ? 8 : 32);
		bytes.resize(128, '\0');
		write(path, bytes + frames);
	}

	constexpr auto button = "@assets/ui.button.aseprite";
	constexpr auto cursor = "@assets/ui.icons.cursor.aseprite";

	void check_archive(const fs::path &archive, const fs::path &root) {
		ResourceManager manager;
		auto		   &vfs	  = manager.filesystem();
		const auto		mount = vfs.mount_archive("assets", archive.u8string());
		check(vfs.exists("@assets/__generated.atlases.ui_0.png"),
			  "Missing atlas texture");
		check(vfs.exists("@assets/__generated.atlases.ui_0.json"),
			  "Missing atlas page metadata");
		check(vfs.exists("@assets/__generated.atlases.manifest.json"),
			  "Missing atlas index");
		auto packed = manager.load<SpriteAsset>(button);
		check(packed && packed->metadata().layers.size() == 0,
			  "Default did not use the atlas");
		check(manager.load<SpriteAsset>("@assets/ui.button.aseprite") == packed,
			  "Identifier spellings did not share a cache entry");
		check(manager.load<SpriteAsset>(button, AtlasPolicy::RequireAtlas) !=
				  nullptr,
			  "RequireAtlas did not resolve");
		auto original =
			manager.load<SpriteAsset>(button, AtlasPolicy::OriginalOnly);
		check(original && original != packed &&
				  original->metadata().layers.size() == 1,
			  "OriginalOnly lost layers or reused the atlas");
		for (int i = 0; i < 2; ++i) {
			auto pixels = packed->image(i, {0, 0, 2, 2});
			check(pixels.pixels &&
					  pixels.pixels[0] ==
						  original->metadata().frames[i].image.pixels[0] &&
					  pixels.pixels[0].r == 80 + i,
				  "Atlas frame pixels differ");
			check(packed->metadata().frames[i].duration == 42 + i,
				  "Duration lost");
		}
		const auto &tag	  = packed->metadata().tags[0];
		const auto &slice = packed->metadata().slices[0];
		check(tag.name == "loop" &&
				  tag.loops == Aseprite::LoopDirections::PingPongReverse &&
				  tag.from == 0 && tag.to == 1 && tag.repeat == 2,
			  "Animation tag lost");
		check(slice.has_pivot && slice.pivot.x == 1 && slice.has_center &&
				  slice.center.w == 1,
			  "Slice pivot or nine-slice lost");

		for (auto id: {"@assets/enemies.scout.aseprite",
					   "@assets/ui.indexed.aseprite"}) {
			check(!manager.load<SpriteAsset>(id, AtlasPolicy::RequireAtlas),
				  "Excluded asset got packed");
			check(manager.load<SpriteAsset>(id)->metadata().layers.size() == 1,
				  "Original fallback failed");
		}
		auto indexed = manager.load<SpriteAsset>("@assets/ui.indexed.aseprite",
												 AtlasPolicy::OriginalOnly);
		check(indexed && indexed->metadata().mode == Aseprite::Modes::Indexed &&
				  indexed->metadata().frames[0].palette.size() != 0,
			  "Original indexed palette lost");

		auto wide = manager.load<SpriteAsset>(
			"@assets/environment.wide.aseprite", AtlasPolicy::RequireAtlas);
		check(wide && wide->metadata().frames.size() == 2 &&
				  vfs.exists("@assets/__generated.atlases.environment_1.png") &&
				  wide->image(1, {0, 0, 1, 1}).pixels[0].r == 81,
			  "Pagination lost a frame");
#ifndef BLAH_NO_THREADING
		auto prepared = manager.load_async(cursor).get();
#endif
		vfs.unmount(mount);
#ifndef BLAH_NO_THREADING
		check(manager.finish<SpriteAsset>(prepared,
										  AtlasPolicy::RequireAtlas) != nullptr,
			  "Prepared asset lost its archive snapshot");
#endif
		manager.clear_cache();
		check(packed->image(0, {0, 0, 1, 1}).pixels[0].r == 80,
			  "Old atlas handle became invalid");

		vfs.mount_directory("assets", root.u8string());
		auto loose =
			manager.load<SpriteAsset>(button, AtlasPolicy::RequireAtlas);
		check(loose != nullptr, "Loose provider could not resolve the atlas");
		sprite(root / "ui/button.aseprite", 2, 86);
		check(!manager.load<SpriteAsset>(button, AtlasPolicy::RequireAtlas),
			  "Stale atlas accepted");
		check(
			manager.load<SpriteAsset>(button)->metadata().frames[0].duration ==
				86,
			"Changed loose asset did not fall back");
		sprite(root / "ui/button.aseprite", 2, 42);
		check(manager.load<SpriteAsset>(button, AtlasPolicy::RequireAtlas) !=
				  nullptr,
			  "Restored source did not resolve the atlas");
		write(root / "__generated/atlases/ui_0.json", "bad");
		check(!manager.load<SpriteAsset>(button, AtlasPolicy::RequireAtlas),
			  "Corrupt page accepted");
		check(manager.load<SpriteAsset>(button)->metadata().layers.size() == 1,
			  "Corrupt page did not fall back");
		fs::remove(root / "__generated/atlases/manifest.json");
		check(!manager.load<SpriteAsset>(button, AtlasPolicy::RequireAtlas),
			  "Missing manifest accepted");
		check(loose->image(1, {0, 0, 1, 1}).pixels[0].r == 81,
			  "Old loose handle became invalid");
	}

	std::string gpu_archive;
	std::string gpu_error;

	void check_gpu() {
		try {
			{
				ResourceManager manager;
				manager.filesystem().mount_archive("assets", gpu_archive);
				auto a = manager.load<SpriteAsset>(button);
				auto b = manager.load<SpriteAsset>(cursor);
				check(a && b, "GPU test sprites failed to load");
				check(SpriteAsset::diagnostics().atlas_gpu_bytes == 0,
					  "Eager GPU upload");
				auto first	= a->subtexture(0);
				auto second = b->subtexture(0);
				check(first.texture && first.texture == second.texture &&
						  first.texture->is_atlas_page(),
					  "Atlas page texture was not shared");
				const auto bytes =
					u64(first.texture->width()) * first.texture->height() * 4;
				check(SpriteAsset::diagnostics().atlas_gpu_bytes == bytes,
					  "Shared page double counted");
				auto animation = AnimationClip2D::from_aseprite(*a, "loop");
				check(animation && animation->frame_count() == 2 &&
						  animation->frame(0).image.texture == first.texture &&
						  animation->frame(0).seconds == 0.043,
					  "Scene2D animation did not use the atlas");
				a.reset();
				b.reset();
				manager.clear_cache();
				check(SpriteAsset::diagnostics().atlas_gpu_bytes == bytes,
					  "Draw handles lost page ownership");
			}
			check(SpriteAsset::diagnostics().atlas_gpu_bytes == 0,
				  "Atlas page remained owned after its last draw handle was "
				  "released");
		} catch (const std::exception &error) {
			gpu_error = error.what();
		}
		App::exit();
	}
} // namespace

int main(int argc, char **argv) {
	try {
		check(argc >= 3, "Expected test mode and path");
		const std::string mode = argv[1];
		const auto		  path = fs::u8path(argv[2]);
		if (mode == "fixtures") {
			sprite(path / "ui/button.aseprite", 2, 42);
			sprite(path / "ui/icons/cursor.aseprite", 2, 60);
			sprite(path / "ui/indexed.aseprite", 2, 68, true);
			sprite(path / "environment/wide.aseprite", 1100, 62);
			sprite(path / "enemies/scout.aseprite", 2, 64);
		} else if (mode == "update") {
			sprite(path / "ui/button.aseprite", 2, 86);
		} else if (mode == "gpu") {
			gpu_archive = path.u8string();
			Config config;
			config.width = config.height = 64;
			config.flags				 = 0;
			config.automatic_scenes		 = false;
			config.on_startup			 = check_gpu;
			check(App::run(&config), "GPU test could not initialize renderer");
			check(gpu_error.empty(), gpu_error.c_str());
		} else {
			check(argc == 4, "Expected archive and extraction directory");
			check_archive(path, fs::u8path(argv[3]));
		}
		return 0;
	} catch (const std::exception &error) {
		std::cerr << error.what() << '\n';
		return 1;
	}
}
