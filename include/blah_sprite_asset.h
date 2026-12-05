#pragma once

#include <blah_aseprite.h>
#include <blah_subtexture.h>
#include <blah_vfs.h>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace Blah {
	class ResourceManager;
	struct AtlasPageStats {
		String id;
		int	   width, height;
		double occupancy_percent;
	};

	struct SpriteAssetStats {
		std::vector<AtlasPageStats> pages;
		u64							atlas_gpu_bytes		 = 0;
		u64							standalone_gpu_bytes = 0;
		double						generation_ms		 = 0;
		double						loading_ms			 = 0;
	};

	// Asset paths use the same identifiers as standalone Aseprite files.
	// Keep the handle alive while drawing to retain its frame textures.
	class SpriteAsset {
	  public:
		static std::shared_ptr<SpriteAsset> load(const FilePath &path);
		static std::shared_ptr<SpriteAsset> load(Stream &stream, Aseprite::Limits limits);
		static SpriteAssetStats				diagnostics();

		const Aseprite &metadata() const;
		// Materializes CPU frame pixels for callers that inspect the entire
		// file.
		const Aseprite &decoded() const;
		Image			image(int frame, const Recti &region) const;
		Subtexture		subtexture(int frame, const Recti &region);
		Subtexture		subtexture(int frame);

	  private:
		friend struct SpriteAssetStore;
		friend class ResourceManager;
		static std::shared_ptr<SpriteAsset>
		load_atlas(const VirtualFileSystem::File &file,
				   std::string_view original, std::string &revision);
		struct Frame;
		std::string		   m_path;
		mutable Aseprite   m_data;
		std::vector<Frame> m_frames;
		SpriteAsset();

	  public:
		~SpriteAsset();
	};
} // namespace Blah
