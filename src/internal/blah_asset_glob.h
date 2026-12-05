#pragma once
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace Blah::AssetGlob {
	// Match UTF-8 bytes. A single star and question mark stay within a
	// component.
	inline bool matches(std::string_view pattern, std::string_view path) {
		std::vector<bool> matched(path.size() + 1), next(path.size() + 1);
		matched[0] = true;
		for (size_t i = 0; i < pattern.size(); ++i) {
			std::fill(next.begin(), next.end(), false);
			const char token = pattern[i];
			if (token == '*') {
				const bool recursive =
					i + 1 < pattern.size() && pattern[i + 1] == '*';
				if (recursive)
					++i;
				if (recursive && i + 1 < pattern.size() &&
					pattern[i + 1] == '/') {
					++i;
					bool started = false;
					for (size_t j = 0; j <= path.size(); ++j) {
						next[j] =
							matched[j] || (started && j && path[j - 1] == '/');
						started = started || matched[j];
					}
				} else {
					next[0] = matched[0];
					for (size_t j = 1; j <= path.size(); ++j)
						next[j] =
							matched[j] ||
							(next[j - 1] && (recursive || path[j - 1] != '/'));
				}
			} else {
				for (size_t j = 0; j < path.size(); ++j)
					next[j + 1] =
						matched[j] &&
						(token == path[j] || (token == '?' && path[j] != '/'));
			}
			matched.swap(next);
		}
		return matched.back();
	}

	inline bool matches_any(const std::vector<std::string> &patterns,
							const std::string			   &path) {
		return std::any_of(
			patterns.begin(), patterns.end(),
			[&](const auto &pattern) { return matches(pattern, path); });
	}

} // namespace Blah::AssetGlob
