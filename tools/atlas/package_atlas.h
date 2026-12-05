#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Blah {
	std::vector<std::string> generate_package_atlases(
		const std::map<std::string, std::filesystem::path> &sources,
		const std::filesystem::path						   &config,
		const std::filesystem::path &output, const std::filesystem::path &tool,
		std::map<std::string, uint64_t> &fingerprints);
}
