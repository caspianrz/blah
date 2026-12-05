#pragma once

#include <cstdint>
#include <string_view>

namespace Blah {
	inline constexpr uint64_t atlas_hash_basis = 14695981039346656037ull;
	inline uint64_t			  atlas_hash(std::string_view bytes,
										 uint64_t		  result = atlas_hash_basis) {
		for (unsigned char byte: bytes)
			result = (result ^ byte) * 1099511628211ull;
		return result;
	}
} // namespace Blah
