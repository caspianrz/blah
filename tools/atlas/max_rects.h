#pragma once

#include <algorithm>
#include <limits>
#include <tuple>
#include <vector>

struct AtlasRect {
	int x, y, w, h;

	bool contains(const AtlasRect &other) const {
		return x <= other.x && y <= other.y && x + w >= other.x + other.w &&
			   y + h >= other.y + other.h;
	}
	bool intersects(const AtlasRect &other) const {
		return x < other.x + other.w && x + w > other.x &&
			   y < other.y + other.h && y + h > other.y;
	}
};

class MaxRects {
  public:
	explicit MaxRects(int size) : free_rects{{0, 0, size, size}} {
	}

	using Score					= std::tuple<int, int, int, int>;
	static constexpr int no_fit = std::numeric_limits<int>::max();

	Score find(int width, int height) const {
		Score best{no_fit, no_fit, no_fit, no_fit};
		for (const auto &rect: free_rects) {
			if (width > rect.w || height > rect.h)
				continue;
			const int dx = rect.w - width, dy = rect.h - height;
			best = std::min(best, Score{std::min(dx, dy), std::max(dx, dy),
										rect.y, rect.x});
		}
		return best;
	}

	void place(const AtlasRect &used) {
		std::vector<AtlasRect> remaining;
		for (const auto &rect: free_rects) {
			if (!rect.intersects(used)) {
				remaining.push_back(rect);
				continue;
			}
			const int right = rect.x + rect.w, bottom = rect.y + rect.h;
			const int used_right  = used.x + used.w,
					  used_bottom = used.y + used.h;
			if (used.x > rect.x)
				remaining.push_back({rect.x, rect.y, used.x - rect.x, rect.h});
			if (used_right < right)
				remaining.push_back(
					{used_right, rect.y, right - used_right, rect.h});
			if (used.y > rect.y)
				remaining.push_back({rect.x, rect.y, rect.w, used.y - rect.y});
			if (used_bottom < bottom)
				remaining.push_back(
					{rect.x, used_bottom, rect.w, bottom - used_bottom});
		}
		free_rects.clear();
		for (size_t i = 0; i < remaining.size(); ++i) {
			const auto &rect	  = remaining[i];
			bool		contained = false;
			for (size_t j = 0; j < remaining.size() && !contained; ++j)
				contained = i != j && remaining[j].contains(rect) &&
							(j < i || !rect.contains(remaining[j]));
			if (!contained)
				free_rects.push_back(rect);
		}
	}

  private:
	std::vector<AtlasRect> free_rects;
};
