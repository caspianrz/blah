#pragma once

#include <noon/stream.h>
#include <memory>
#include <string>
#include <vector>

namespace Noon {
	// Read-only resource streams can open before App starts and on worker
	// threads.
	std::unique_ptr<Stream> open_resource_file(const std::string &path);
	std::vector<uint8_t>	read_resource_stream(Stream &stream, size_t limit,
												 const std::string &path);
} // namespace Noon
