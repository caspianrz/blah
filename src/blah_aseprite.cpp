#include <blah_aseprite.h>
#include <blah_calc.h>
#include <blah_filesystem.h>

#define STBI_NO_STDIO
#define STBI_ONLY_ZLIB
#include "third_party/stb_image.h"

using namespace Blah;

#ifndef BLAH_OFFLINE_ASSETS
Aseprite::Aseprite(const FilePath &path) {
	FileStream fs(path, FileMode::OpenRead);
	parse(fs);
}

#endif

Aseprite::Aseprite(Stream &stream) {
	parse(stream);
}

Aseprite::Aseprite(Stream &stream, Limits limits) :
	m_limits(limits), m_pixels_left(limits.decoded_pixels) {
	parse(stream);
}

namespace {
	// Chunk reads cannot consume bytes from the next chunk.
	class ChunkStream final : public Stream {
	  public:
		ChunkStream(Stream &source, size_t end) : source(source), end(end) {
		}
		bool   failed = false;
		size_t length() const override {
			return end;
		}
		size_t position() const override {
			return source.position();
		}
		size_t seek(size_t pos) override {
			if (pos > end) {
				failed = true;
				pos	   = end;
			}
			return source.seek(pos);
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
		size_t read_data(void *out, size_t size) override {
			if (size > end - position() || source.read(out, size) != size) {
				memset(out, 0, size);
				failed = true;
				return 0;
			}
			return size;
		}
		size_t write_data(const void *, size_t) override {
			return 0;
		}

	  private:
		Stream &source;
		size_t	end;
	};
} // namespace

void Aseprite::parse(Stream &stream) {
	const auto start = stream.position();
	if (!stream.is_readable() || stream.length() - start < 128 ||
		stream.read_u32() != stream.length() - start ||
		stream.read_u16() != 0xA5E0)
		return;

	const int frame_count = stream.read_u16();
	width				  = stream.read_u16();
	height				  = stream.read_u16();
	const int depth		  = stream.read_u16();
	if (!frame_count || !width || !height || frame_count > m_limits.frames ||
		width > m_limits.side || height > m_limits.side ||
		size_t(width) * height * frame_count > m_pixels_left ||
		i64(width) * height > INT32_MAX / 4 ||
		(depth != 8 && depth != 16 && depth != 32))
		return;
	mode = static_cast<Modes>(depth / 8);
	stream.seek(start + 28);
	m_transparent_index = stream.read_u8();
	stream.seek(start + 128);

	m_pixels_left -= size_t(width) * height * frame_count;
	frames.resize(frame_count);
	if (mode == Modes::Indexed)
		palette.resize(256);
	m_valid = true;

	for (int i = 0; i < frame_count; ++i) {
		const auto frame_start = stream.position();
		if (stream.length() - frame_start < 16) {
			m_valid = false;
			return;
		}
		const auto frame_size = stream.read_u32();
		if (frame_size < 16 || frame_size > stream.length() - frame_start ||
			stream.read_u16() != 0xF1FA) {
			m_valid = false;
			return;
		}
		const auto frame_end = frame_start + frame_size;
		const auto old_count = stream.read_u16();
		frames[i].duration	 = stream.read_u16();
		stream.read_u16();
		const auto new_count	= stream.read_u32();
		const auto count		= old_count == 0xFFFF ? new_count : old_count;
		const auto chunks_start = stream.position();

		bool modern_palette = false;
		for (unsigned j = 0; j < count; ++j) {
			const auto pos = stream.position();
			if (frame_end - pos < 6) {
				m_valid = false;
				return;
			}
			const auto size = stream.read_u32();
			if (size < 6 || size > frame_end - pos) {
				m_valid = false;
				return;
			}
			modern_palette |= stream.read_u16() == u16(Chunks::Palette);
			stream.seek(pos + size);
		}

		frames[i].image = Image(width, height);
		m_last_userdata = nullptr;
		stream.seek(chunks_start);
		for (unsigned j = 0; j < count; ++j) {
			const auto	pos	 = stream.position();
			const auto	end	 = pos + stream.read_u32();
			const auto	type = static_cast<Chunks>(stream.read_u16());
			ChunkStream chunk(stream, end);
			switch (type) {
				case Chunks::Layer:
					parse_layer(chunk, i);
					break;
				case Chunks::Cel:
					parse_cel(chunk, i, end);
					break;
				case Chunks::OldPaletteA:
				case Chunks::OldPaletteB:
					if (!modern_palette)
						parse_old_palette(chunk, type == Chunks::OldPaletteB);
					break;
				case Chunks::Palette:
					parse_palette(chunk, i);
					break;
				case Chunks::UserData:
					parse_user_data(chunk, i);
					break;
				case Chunks::FrameTags:
					parse_tag(chunk, i);
					break;
				case Chunks::Slice:
					parse_slice(chunk, i);
					break;
				default:
					break;
			}
			if (chunk.failed || !m_valid) {
				m_valid = false;
				return;
			}
			stream.seek(end);
		}

		if (mode == Modes::Indexed && m_limits.keep_frame_palettes)
			frames[i].palette = palette;
		for (auto &cel: frames[i].cels) {
			if (cel.layer_index >= layers.size()) {
				m_valid = false;
				return;
			}
			if (mode == Modes::Indexed && cel.linked_frame_index < 0) {
				for (int pixel = 0; pixel < cel.indices.size(); ++pixel)
					cel.image.pixels[pixel] = indexed_color(
						cel.indices[pixel], layers[cel.layer_index]);
			}
			if (layers[cel.layer_index].visible)
				render_cel(&cel, &frames[i]);
		}
		stream.seek(frame_end);
	}
	for (const auto &tag: tags)
		m_valid &= tag.from <= tag.to && tag.to < frame_count &&
				   int(tag.loops) <= 3 && int(tag.loops) >= 0;
	for (const auto &slice: slices)
		m_valid &= slice.frame >= 0 && slice.frame < frame_count &&
				   slice.width > 0 && slice.height > 0;
	m_valid &= stream.position() == stream.length();
	m_last_userdata = nullptr;
}

void Aseprite::parse_layer(Stream &stream, int frame) {
	if (layers.size() >= m_limits.layers) {
		m_valid = false;
		return;
	}
	layers.emplace_back();

	auto &layer	  = layers.back();
	layer.flag	  = static_cast<LayerFlags>(stream.read_u16(Endian::Little));
	layer.visible = ((int) layer.flag & (int) LayerFlags::Visible) ==
					(int) LayerFlags::Visible;
	layer.type	  = static_cast<LayerTypes>(stream.read_u16(Endian::Little));
	layer.child_level = stream.read_u16(Endian::Little);
	stream.read_u16(Endian::Little); // width
	stream.read_u16(Endian::Little); // height
	layer.blendmode = stream.read_u16(Endian::Little);
	layer.alpha		= stream.read_u8(Endian::Little);
	stream.seek(stream.position() + 3); // for future

	const auto name_length = stream.read_u16(Endian::Little);
	if (name_length > m_limits.name_bytes || name_length > stream.length() - stream.position()) {
		m_valid = false;
		return;
	}
	layer.name.append('\0', name_length);
	stream.read(layer.name.cstr(), layer.name.length());

	layer.userdata.color = 0xffffff;
	layer.userdata.text	 = "";
	m_last_userdata		 = &(layer.userdata);
}

void Aseprite::parse_cel(Stream &stream, int frameIndex, size_t maxPosition) {
	Frame &frame = frames[frameIndex];
	if (frame.cels.size() >= m_limits.layers) {
		m_valid = false;
		return;
	}
	frame.cels.emplace_back();
	auto &cel			   = frame.cels.back();
	cel.layer_index		   = stream.read_u16(Endian::Little);
	cel.x				   = stream.read_i16(Endian::Little);
	cel.y				   = stream.read_i16(Endian::Little);
	cel.alpha			   = stream.read_u8(Endian::Little);
	cel.linked_frame_index = -1;

	auto celType = stream.read_u16(Endian::Little);
	stream.seek(stream.position() + 7);

	// RAW or DEFLATE
	if (celType == 0 || celType == 2) {
		auto width	= stream.read_u16(Endian::Little);
		auto height = stream.read_u16(Endian::Little);
		if (!width || !height || width > m_limits.side || height > m_limits.side ||
			size_t(width) * height > m_pixels_left || i64(width) * height > INT32_MAX / 4 ||
			(celType == 0 && i64(width) * height * int(mode) >
								 maxPosition - stream.position())) {
			m_valid = false;
			return;
		}
		m_pixels_left -= size_t(width) * height;
		auto count = width * height * int(mode);

		cel.image = Image(width, height);

		// RAW
		if (celType == 0) {
			stream.read(cel.image.pixels, count);
		}
		// DEFLATE (zlib)
		else {
			// this could be optimized to use a buffer on the stack if we only
			// read set chunks at a time stbi's zlib doesn't have that
			// functionality though
			auto size = maxPosition - stream.position();
			if (size > INT32_MAX)
				size = INT32_MAX;

			char *buffer = new char[size];
			stream.read(buffer, size);

			int olen = width * height * sizeof(Color);
			int res	 = stbi_zlib_decode_buffer((char *) cel.image.pixels, olen,
											   buffer, (int) size);

			delete[] buffer;

			if (res != count) {
				m_valid = false;
				return;
			}
		}

		// convert to pixels
		// note: we work in-place to save having to store stuff in a buffer
		if (mode == Modes::Grayscale) {
			auto src = (unsigned char *) cel.image.pixels;
			auto dst = cel.image.pixels;
			for (int d = width * height - 1, s = (width * height - 1) * 2;
				 d >= 0; d--, s -= 2)
				dst[d] = Color(src[s], src[s], src[s], src[s + 1]);
		} else if (mode == Modes::Indexed) {
			const auto src = (const u8 *) cel.image.pixels;
			cel.indices.resize(width * height);
			for (int i = 0; i < width * height; ++i)
				cel.indices[i] = src[i];
		}

	}
	// REFERENCE
	// this cel directly references a previous cel
	else if (celType == 1) {
		cel.linked_frame_index = stream.read_u16(Endian::Little);
		m_valid				   = cel.linked_frame_index < frameIndex;
	} else {
		m_valid = false;
	}

	cel.userdata.color = 0xffffff;
	cel.userdata.text  = "";
	m_last_userdata	   = &(cel.userdata);
}

void Aseprite::parse_palette(Stream &stream, int frame) {
	auto size  = stream.read_u32(Endian::Little);
	auto start = stream.read_u32(Endian::Little);
	auto end   = stream.read_u32(Endian::Little);
	stream.seek(stream.position() + 8);

	if (size > 256 || start > end || end >= size) {
		m_valid = false;
		return;
	}
	palette.resize(size);

	for (int p = 0, len = static_cast<int>(end - start) + 1; p < len; p++) {
		auto	   hasName = stream.read_u16(Endian::Little);
		const auto r	   = stream.read_u8();
		const auto g	   = stream.read_u8();
		const auto b	   = stream.read_u8();
		const auto a	   = stream.read_u8();
		palette[start + p] = Color(r, g, b, a);

		if (hasName & 1) {
			int len = stream.read_u16(Endian::Little);
			stream.seek(stream.position() + len);
		}
	}
}

void Aseprite::parse_old_palette(Stream &stream, bool six_bit) {
	if (palette.size() < 256)
		palette.resize(256);
	const auto packets = stream.read_u16(Endian::Little);
	int		   index   = 0;
	for (int packet = 0; packet < packets; ++packet) {
		index += stream.read_u8();
		int count = stream.read_u8();
		if (count == 0)
			count = 256;
		if (index + count > 256) {
			m_valid = false;
			return;
		}
		for (int i = 0; i < count; ++i) {
			auto r = stream.read_u8();
			auto g = stream.read_u8();
			auto b = stream.read_u8();
			if (six_bit) {
				r = (r << 2) | (r >> 4);
				g = (g << 2) | (g >> 4);
				b = (b << 2) | (b >> 4);
			}
			palette[index++] = Color(r, g, b);
		}
	}
}

Color Aseprite::indexed_color(u8 index, const Layer &layer) const {
	if ((index == m_transparent_index &&
		 !((int) layer.flag & (int) LayerFlags::Background)) ||
		index >= palette.size())
		return Color::transparent;
	return palette[index];
}

void Aseprite::parse_user_data(Stream &stream, int frame) {
	if (m_last_userdata != nullptr) {
		auto flags = stream.read_u32(Endian::Little);

		// has text
		if (flags & (1 << 0)) {
			const auto length = stream.read_u16(Endian::Little);
			if (length > stream.length() - stream.position()) {
				m_valid = false;
				return;
			}
			m_last_userdata->text.clear();
			m_last_userdata->text.append('\0', length);
			stream.read(m_last_userdata->text.cstr(),
						m_last_userdata->text.length());
		}

		// has color
		if (flags & (1 << 1))
			m_last_userdata->color = stream.read_u32(Endian::Little);
	}
}

void Aseprite::parse_tag(Stream &stream, int frame) {
	auto count = stream.read_u16(Endian::Little);
	stream.seek(stream.position() + 8);
	if (size_t(tags.size()) + count > m_limits.tags ||
		count > (stream.length() - stream.position()) / 19) {
		m_valid = false;
		return;
	}
	for (int t = 0; t < count; t++) {
		Tag tag;
		tag.from  = stream.read_u16(Endian::Little);
		tag.to	  = stream.read_u16(Endian::Little);
		tag.loops = static_cast<LoopDirections>(stream.read_i8(Endian::Little));

		tag.repeat = stream.read_u16();
		stream.seek(stream.position() + 6);
		tag.color = Color(stream.read_i8(), stream.read_i8(),
						  stream.read_i8(Endian::Little), 255);
		stream.seek(stream.position() + 1);

		const auto length = stream.read_u16(Endian::Little);
		if (length > m_limits.name_bytes || length > stream.length() - stream.position()) {
			m_valid = false;
			return;
		}
		tag.name.append('\0', length);
		stream.read(tag.name.cstr(), tag.name.length());

		tags.push_back(tag);
	}
}

void Aseprite::parse_slice(Stream &stream, int frame) {
	auto count = stream.read_u32(Endian::Little);
	int	 flags = stream.read_u32(Endian::Little);
	stream.read_u32(Endian::Little); // reserved

	const auto length = stream.read_u16(Endian::Little);
	if (length > m_limits.name_bytes || length > stream.length() - stream.position() ||
		size_t(slices.size()) + count > m_limits.slices) {
		m_valid = false;
		return;
	}
	String name;
	name.append('\0', length);
	stream.read(name.cstr(), name.length());

	const size_t key_size = 20 + ((flags & 1) ? 16 : 0) + ((flags & 2) ? 8 : 0);
	if (count > (stream.length() - stream.position()) / key_size) {
		m_valid = false;
		return;
	}
	for (unsigned s = 0; s < count; s++) {
		slices.emplace_back();

		auto &slice	   = slices.back();
		slice.name	   = name;
		slice.frame	   = stream.read_u32(Endian::Little);
		slice.origin.x = stream.read_i32(Endian::Little);
		slice.origin.y = stream.read_i32(Endian::Little);
		slice.width	   = stream.read_u32(Endian::Little);
		slice.height   = stream.read_u32(Endian::Little);

		slice.has_center = (flags & 1) != 0;
		if (slice.has_center) {
			slice.center.x = stream.read_i32();
			slice.center.y = stream.read_i32();
			slice.center.w = stream.read_u32();
			slice.center.h = stream.read_u32();
		}

		// pivot point
		slice.has_pivot = false;
		if (flags & (1 << 1)) {
			slice.has_pivot = true;
			slice.pivot.x	= stream.read_u32(Endian::Little);
			slice.pivot.y	= stream.read_u32(Endian::Little);
		}

		slice.userdata.color = 0xffffff;
		slice.userdata.text	 = "";
		m_last_userdata		 = &(slice.userdata);
	}
}

#define MUL_UN8(a, b, t)                                                       \
	((t) = (a) * (u16) (b) + 0x80, ((((t) >> 8) + (t)) >> 8))

void Aseprite::render_cel(Cel *cel, Frame *frame) {
	Layer &layer = layers[cel->layer_index];

	const auto srcX	 = cel->x;
	const auto srcY	 = cel->y;
	const auto alpha = cel->alpha;
	while (cel->linked_frame_index >= 0) {
		auto &frame	 = frames[cel->linked_frame_index];
		auto *linked = cel;
		for (auto &it: frame.cels)
			if (it.layer_index == cel->layer_index) {
				linked = &it;
				break;
			}
		if (linked == cel) {
			m_valid = false;
			return;
		}
		cel = linked;
	}

	int			  t;
	unsigned char opacity = MUL_UN8(alpha, layer.alpha, t);
	if (opacity <= 0)
		return;

	auto src  = cel->image.pixels;
	auto srcW = cel->image.width;
	auto srcH = cel->image.height;
	auto dst  = frame->image.pixels;
	auto dstW = frame->image.width;
	auto dstH = frame->image.height;

	// blit pixels
	int left   = Calc::max(0, srcX);
	int right  = Calc::min(dstW, srcX + srcW);
	int top	   = Calc::max(0, srcY);
	int bottom = Calc::min(dstH, srcY + srcH);

	if (layer.blendmode != 0 && layer.blendmode != 1 && layer.blendmode != 2 &&
		layer.blendmode != 16) {
		m_valid = false;
		return;
	}
	for (int dy = top; dy < bottom; ++dy) {
		for (int dx = left; dx < right; ++dx) {
			const auto pixel = dx - srcX + (dy - srcY) * srcW;
			const Color color = mode == Modes::Indexed
				? indexed_color(cel->indices[pixel], layer) : src[pixel];
			auto &out = dst[dx + dy * dstW];
			out = composite(out, color, opacity, layer.blendmode);
		}
	}
}

Color Aseprite::composite(Color back, Color front, int opacity, int blend) {
	int temporary;
	const int alpha = MUL_UN8(front.a, opacity, temporary);
	if (!alpha)
		return back;
	const int overlap = MUL_UN8(back.a, alpha, temporary);
	const int coverage = back.a + alpha - overlap;
	const auto channel = [&](int dst, int src) -> u8 {
		if (!blend)
			return u8(dst + (src - dst) * alpha / coverage);
		int mixed = src;
		if (blend == 1)
			mixed = dst * src / 255;
		else if (blend == 2)
			mixed = 255 - (255 - dst) * (255 - src) / 255;
		else if (blend == 16)
			mixed = Calc::min(255, dst + src);
		return u8((dst * (back.a - overlap) + src * (alpha - overlap) +
				   mixed * overlap) / coverage);
	};
	return Color(channel(back.r, front.r), channel(back.g, front.g),
				 channel(back.b, front.b), u8(coverage));
}
