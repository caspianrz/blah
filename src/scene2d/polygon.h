#pragma once

#include <array>
#include <blah_math.h>
#include <numeric>
#include <vector>

namespace Blah::Internal {
	using Triangle2D = std::array<Vec2, 3>;
	inline double polygon_cross(Vec2 a, Vec2 b, Vec2 c) {
		const auto u = glm::dvec2(b) - glm::dvec2(a);
		const auto v = glm::dvec2(c) - glm::dvec2(a);
		return u.x * v.y - u.y * v.x;
	}

	inline bool triangulate_polygon(const std::vector<Vec2> &polygon,
									std::vector<Triangle2D> &triangles) {
		triangles.clear();
		if (polygon.size() < 3)
			return false;
		std::vector<std::size_t> boundary;
		boundary.reserve(polygon.size());
		for (std::size_t index = 0; index < polygon.size(); ++index) {
			const auto point = polygon[index];
			if (!std::isfinite(point.x) || !std::isfinite(point.y))
				return false;
			if (boundary.empty() || point != polygon[boundary.back()])
				boundary.push_back(index);
		}
		if (boundary.size() > 1 &&
			polygon[boundary.front()] == polygon[boundary.back()])
			boundary.pop_back();
		if (boundary.size() < 3)
			return false;
		double	   area	  = 0;
		const auto origin = polygon[boundary.front()];
		for (std::size_t index = 1; index + 1 < boundary.size(); ++index)
			area += polygon_cross(origin, polygon[boundary[index]],
								  polygon[boundary[index + 1]]);
		if (!std::isfinite(area) || area == 0)
			return false;
		const double sign = area > 0 ? 1 : -1;
		while (boundary.size() > 2) {
			bool found = false;
			for (std::size_t index = 0; index < boundary.size(); ++index) {
				const auto first =
					boundary[(index + boundary.size() - 1) % boundary.size()];
				const auto middle = boundary[index];
				const auto last	  = boundary[(index + 1) % boundary.size()];
				const auto a = polygon[first], b = polygon[middle],
						   c	= polygon[last];
				const auto turn = sign * polygon_cross(a, b, c);
				if (turn < 0)
					continue;
				if (turn > 0) {
					const auto blocked = std::any_of(
						boundary.begin(), boundary.end(),
						[&](std::size_t vertex) {
							const auto p = polygon[vertex];
							return vertex != first && vertex != middle &&
								   vertex != last &&
								   sign * polygon_cross(a, b, p) >= 0 &&
								   sign * polygon_cross(b, c, p) >= 0 &&
								   sign * polygon_cross(c, a, p) >= 0;
						});
					if (blocked)
						continue;
					triangles.push_back({a, b, c});
				} else if (glm::dot(glm::dvec2(b) - glm::dvec2(a),
									glm::dvec2(b) - glm::dvec2(c)) > 0) {
					continue;
				}
				boundary.erase(boundary.begin() + index);
				found = true;
				break;
			}
			if (!found) {
				triangles.clear();
				return false;
			}
		}
		return !triangles.empty();
	}
} // namespace Blah::Internal
