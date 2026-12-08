#pragma once

#include <noon/color.h>
#include <noon/common.h>
#include <noon/image.h>
#include <noon/stream.h>
#include <noon/string.h>

namespace Noon {
	// A simple Aseprite file parser.
	// Note:
	//  - Supports normal, multiply, screen and addition blend modes.
	//  - This implementation does not yet support Tilesets.
	class Aseprite {
	  public:
		enum class Modes { Indexed = 1, Grayscale = 2, RGBA = 4 };

		enum class Chunks {
			OldPaletteA = 0x0004,
			OldPaletteB = 0x0011,
			Layer		= 0x2004,
			Cel			= 0x2005,
			CelExtra	= 0x2006,
			Mask		= 0x2016,
			Path		= 0x2017,
			FrameTags	= 0x2018,
			Palette		= 0x2019,
			UserData	= 0x2020,
			Slice		= 0x2022
		};

		enum class LoopDirections { Forward = 0, Reverse = 1, PingPong = 2, PingPongReverse = 3 };

		enum class LayerFlags {
			Visible			 = 1,
			Editable		 = 2,
			LockMovement	 = 4,
			Background		 = 8,
			PreferLinkedCels = 16,
			Collapsed		 = 32,
			Reference		 = 64
		};

		enum class LayerTypes { Normal = 0, Group = 1 };

		struct UserData {
			String text;
			Color  color;
		};

		struct Cel {
			int			  layer_index		 = 0;
			int			  linked_frame_index = 0;
			int			  x					 = 0;
			int			  y					 = 0;
			unsigned char alpha				 = 0;
			Image		  image;
			// Retain indices so linked cels can use later frame palettes.
			Vector<u8> indices;
			UserData   userdata;
		};

		struct Frame {
			int			duration = 0;
			Image		image;
			Vector<Cel> cels;
			Vector<Color> palette;
		};

		struct Layer {
			LayerFlags	  flag = (LayerFlags) 0;
			LayerTypes	  type = LayerTypes::Normal;
			String		  name;
			int			  child_level = 0;
			int			  blendmode	  = 0;
			unsigned char alpha		  = 0;
			bool		  visible	  = true;
			UserData	  userdata;
		};

		struct Tag {
			String		   name;
			LoopDirections loops = LoopDirections::Forward;
			int            repeat = 0;
			int			   from	 = 0;
			int			   to	 = 0;
			Color		   color;
			UserData	   userdata;
		};

		struct Slice {
			int		 frame = 0;
			String	 name;
			Point	 origin;
			int		 width	   = 0;
			int		 height	   = 0;
			bool     has_center = false;
			Recti    center;
			bool	 has_pivot = false;
			Point	 pivot;
			UserData userdata;
		};

		Modes		  mode	 = Modes::RGBA;
		int			  width	 = 0;
		int			  height = 0;
		Vector<Layer> layers;
		Vector<Frame> frames;
		Vector<Tag>	  tags;
		Vector<Slice> slices;
		Vector<Color> palette;

		Aseprite() = default;
		Aseprite(const FilePath &path);
		Aseprite(Stream &stream);
		struct Limits {
			int side, frames, layers;
			size_t decoded_pixels;
			size_t tags = 65535, slices = 65535, name_bytes = 65535;
			bool keep_frame_palettes = false;
		};
		Aseprite(Stream &stream, Limits limits);
		static Color composite(Color back, Color front, int opacity, int blend);
		u8 transparent_index() const { return m_transparent_index; }
		bool valid() const { return m_valid; }

	  private:
		friend struct SpriteAssetStore;
		bool m_valid = false;
		Limits m_limits{65535, 65535, 65535, SIZE_MAX};
		size_t m_pixels_left = SIZE_MAX;
		UserData *m_last_userdata	  = nullptr;
		u8		  m_transparent_index = 0;

		void  parse(Stream &stream);
		void  parse_layer(Stream &stream, int frame);
		void  parse_cel(Stream &stream, int frame, size_t maxPosition);
		void  parse_palette(Stream &stream, int frame);
		void  parse_old_palette(Stream &stream, bool six_bit);
		Color indexed_color(u8 index, const Layer &layer) const;
		void  parse_user_data(Stream &stream, int frame);
		void  parse_tag(Stream &stream, int frame);
		void  parse_slice(Stream &stream, int frame);
		void  render_cel(Cel *cel, Frame *frame);
	};
} // namespace Noon
