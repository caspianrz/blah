#pragma once

#include <noon/spatial.h>

#include <array>
#include <cstddef>

namespace Noon::Math {
	using Rectangle = Rectf;
	using Circle	= Circlef;
	using Segment	= Linef;

	struct Ray {
		Vec2 origin{0};
		Vec2 direction{0};
	};

	struct AABB {
		Vec2 min{0};
		Vec2 max{0};
	};

	struct OBB {
		Vec2  center{0};
		Vec2  half_extents{0};
		float radians = 0;
	};

	// Non-owning view of a simple polygon boundary.
	struct Polygon {
		const Vec2 *vertices = nullptr;
		std::size_t count	 = 0;
	};

	inline AABB bounds(const Rectangle &rect) {
		const Vec2 a(rect.x, rect.y), b = a + Vec2(rect.w, rect.h);
		return {glm::min(a, b), glm::max(a, b)};
	}

	inline AABB bounds(const Segment &segment) {
		return {glm::min(Vec2(segment.a), Vec2(segment.b)),
				glm::max(Vec2(segment.a), Vec2(segment.b))};
	}

	inline AABB transformed_bounds(const Rectangle &rect, const Mat3 &matrix) {
		const AABB box = bounds(rect);
		const Vec2 a   = transform_point(matrix, box.min);
		const Vec2 b   = transform_point(matrix, {box.max.x, box.min.y});
		const Vec2 c   = transform_point(matrix, {box.min.x, box.max.y});
		const Vec2 d   = transform_point(matrix, box.max);
		return {glm::min(glm::min(a, b), glm::min(c, d)),
				glm::max(glm::max(a, b), glm::max(c, d))};
	}

	inline bool contains(const AABB &box, Vec2 point) {
		return point.x >= box.min.x && point.x <= box.max.x &&
			   point.y >= box.min.y && point.y <= box.max.y;
	}

	inline bool contains(const Rectangle &rect, Vec2 point) {
		return contains(bounds(rect), point);
	}

	inline bool contains(const Circle &circle, Vec2 point) {
		return circle.radius >= 0 &&
			   distance(Vec2(circle.center), point) <= circle.radius;
	}

	inline bool contains(const OBB &box, Vec2 point) {
		const Vec2 local = glm::abs(rotate(point - box.center, -box.radians));
		return local.x <= box.half_extents.x && local.y <= box.half_extents.y;
	}

	inline bool overlaps(const AABB &a, const AABB &b) {
		return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y &&
			   b.min.y <= a.max.y;
	}

	inline bool overlaps(const Rectangle &a, const Rectangle &b) {
		return overlaps(bounds(a), bounds(b));
	}

	inline bool overlaps(const Circle &a, const Circle &b) {
		return a.radius >= 0 && b.radius >= 0 &&
			   distance(Vec2(a.center), Vec2(b.center)) <= a.radius + b.radius;
	}

	inline bool overlaps(const AABB &box, const Circle &circle) {
		return contains(circle, clamp(Vec2(circle.center), box.min, box.max));
	}

	inline bool overlaps(const Rectangle &rect, const Circle &circle) {
		return overlaps(bounds(rect), circle);
	}

	inline bool overlaps(const OBB &box, const Circle &circle) {
		if (box.half_extents.x < 0 || box.half_extents.y < 0)
			return false;
		const Vec2 center =
			rotate(Vec2(circle.center) - box.center, -box.radians);
		return overlaps(AABB{-box.half_extents, box.half_extents},
						Circle(center, circle.radius));
	}

	inline bool overlaps(const OBB &a, const OBB &b) {
		if (a.half_extents.x < 0 || a.half_extents.y < 0 ||
			b.half_extents.x < 0 || b.half_extents.y < 0)
			return false;
		const Mat2				  basis_a = rotation_basis(a.radians),
								  basis_b = rotation_basis(b.radians);
		const std::array<Vec2, 4> axes{basis_a[0], basis_a[1], basis_b[0],
									   basis_b[1]};
		const Vec2				  delta = b.center - a.center;
		for (Vec2 axis: axes) {
			const auto extent_a =
				dot(glm::abs(transpose(basis_a) * axis), a.half_extents);
			const auto extent_b =
				dot(glm::abs(transpose(basis_b) * axis), b.half_extents);
			if (std::abs(dot(delta, axis)) > extent_a + extent_b)
				return false;
		}
		return true;
	}

	inline bool overlaps(const AABB &a, const OBB &b) {
		const Vec2 half = (a.max - a.min) * .5f;
		return overlaps(OBB{a.min + half, half, 0}, b);
	}

	namespace Detail {
		inline double cross(glm::dvec2 a, glm::dvec2 b) {
			return a.x * b.y - a.y * b.x;
		}

		inline std::optional<glm::dvec2> line_parameters(glm::dvec2 p,
														 glm::dvec2 r,
														 glm::dvec2 q,
														 glm::dvec2 s) {
			const double denominator = cross(r, s);
			if (denominator == 0)
				return std::nullopt;
			return glm::dvec2(cross(q - p, s), cross(q - p, r)) / denominator;
		}
		inline std::optional<Vec2> intersect_box(glm::dvec2	 origin,
												 glm::dvec2	 direction,
												 const AABB &box, double exit) {
			double entry = 0;
			for (glm::length_t axis = 0; axis < 2; ++axis) {
				if (direction[axis] == 0) {
					if (origin[axis] < box.min[axis] ||
						origin[axis] > box.max[axis])
						return std::nullopt;
					continue;
				}
				const auto slab = std::minmax(
					{(box.min[axis] - origin[axis]) / direction[axis],
					 (box.max[axis] - origin[axis]) / direction[axis]});
				entry = std::max(entry, slab.first);
				exit  = std::min(exit, slab.second);
				if (entry > exit)
					return std::nullopt;
			}
			return Vec2(origin + entry * direction);
		}

	} // namespace Detail

	inline bool contains(const Segment &segment, Vec2 point) {
		const glm::dvec2 a(Vec2(segment.a)), b(Vec2(segment.b)), p(point);
		return contains(bounds(segment), point) &&
			   Detail::cross(b - a, p - a) == 0;
	}

	inline Vec2 closest_point(const Segment &segment, Vec2 point) {
		const glm::dvec2 a(Vec2(segment.a)),
			delta			= glm::dvec2(Vec2(segment.b)) - a;
		const double extent = dot(delta, delta);
		if (extent == 0)
			return Vec2(a);
		return Vec2(
			a +
			delta * clamp(dot(glm::dvec2(point) - a, delta) / extent, 0., 1.));
	}

	inline bool overlaps(const Segment &segment, const Circle &circle) {
		return contains(circle, closest_point(segment, circle.center));
	}

	// Coincident and parallel infinite lines have no unique intersection.
	inline std::optional<Vec2> intersect_lines(Vec2 a, Vec2 b, Vec2 c, Vec2 d) {
		const glm::dvec2 p(a), r = glm::dvec2(b) - p, q(c),
							   s = glm::dvec2(d) - q;
		const auto		 t		 = Detail::line_parameters(p, r, q, s);
		if (!t)
			return std::nullopt;
		const Vec2 point(p + t->x * r);
		if (!std::isfinite(point.x) || !std::isfinite(point.y))
			return std::nullopt;
		return point;
	}

	// Collinear overlap returns the first common point along a.
	inline std::optional<Vec2> intersect(const Segment &a, const Segment &b) {
		const glm::dvec2 p(Vec2(a.a)), r = glm::dvec2(Vec2(a.b)) - p;
		const glm::dvec2 q(Vec2(b.a)), s = glm::dvec2(Vec2(b.b)) - q;
		if (const auto t = Detail::line_parameters(p, r, q, s)) {
			if (t->x >= 0 && t->x <= 1 && t->y >= 0 && t->y <= 1)
				return Vec2(p + t->x * r);
			return std::nullopt;
		}
		if (contains(b, a.a))
			return Vec2(a.a);
		const bool start = contains(a, b.a), end = contains(a, b.b);
		if (start && end)
			return dot(q - p, r) <= dot(q + s - p, r) ? Vec2(b.a) : Vec2(b.b);
		if (start)
			return Vec2(b.a);
		if (end)
			return Vec2(b.b);
		return std::nullopt;
	}

	inline std::optional<Vec2> intersect(const Ray	   &ray,
										 const Segment &segment) {
		const glm::dvec2 p(ray.origin), r(ray.direction);
		const glm::dvec2 q(Vec2(segment.a)),
			s = glm::dvec2(Vec2(segment.b)) - q;
		if (const auto t = Detail::line_parameters(p, r, q, s)) {
			if (t->x >= 0 && t->y >= 0 && t->y <= 1)
				return Vec2(p + t->x * r);
			return std::nullopt;
		}
		if (contains(segment, ray.origin))
			return ray.origin;
		if (r == glm::dvec2(0) || Detail::cross(q - p, r) != 0)
			return std::nullopt;
		const double a = dot(q - p, r), b = dot(q + s - p, r);
		if (std::min(a, b) < 0)
			return std::nullopt;
		return a <= b ? Vec2(segment.a) : Vec2(segment.b);
	}

	inline std::optional<Vec2> intersect(const Ray &ray, const AABB &box) {
		return Detail::intersect_box(glm::dvec2(ray.origin),
									 glm::dvec2(ray.direction), box,
									 std::numeric_limits<double>::infinity());
	}

	inline std::optional<Vec2> intersect(const Segment &segment,
										 const AABB	   &box) {
		const glm::dvec2 a(Vec2(segment.a));
		return Detail::intersect_box(a, glm::dvec2(Vec2(segment.b)) - a, box,
									 1);
	}

	inline bool contains(Polygon polygon, Vec2 point) {
		if (polygon.count < 3)
			return false;
		bool inside = false;
		for (std::size_t i = 0, j = polygon.count - 1; i < polygon.count;
			 j = i++) {
			const Vec2 a = polygon.vertices[j], b = polygon.vertices[i];
			if (contains(Segment(a, b), point))
				return true;
			if ((a.y > point.y) != (b.y > point.y)) {
				const double x = a.x + (double(point.y) - a.y) *
										   (double(b.x) - a.x) /
										   (double(b.y) - a.y);
				if (point.x < x)
					inside = !inside;
			}
		}
		return inside;
	}

	inline bool overlaps(Polygon polygon, const Segment &segment) {
		if (polygon.count < 3)
			return false;
		if (contains(polygon, segment.a) || contains(polygon, segment.b))
			return true;
		for (std::size_t i = 0, j = polygon.count - 1; i < polygon.count;
			 j = i++)
			if (intersect(segment,
						  Segment(polygon.vertices[j], polygon.vertices[i])))
				return true;
		return false;
	}

	inline bool overlaps(Polygon a, Polygon b) {
		if (a.count < 3 || b.count < 3)
			return false;
		if (contains(a, b.vertices[0]))
			return true;
		for (std::size_t i = 0, j = a.count - 1; i < a.count; j = i++)
			if (overlaps(b, Segment(a.vertices[j], a.vertices[i])))
				return true;
		return false;
	}

	inline bool overlaps(Polygon polygon, const Circle &circle) {
		if (polygon.count < 3 || circle.radius < 0)
			return false;
		if (contains(polygon, circle.center))
			return true;
		for (std::size_t i = 0, j = polygon.count - 1; i < polygon.count;
			 j = i++)
			if (overlaps(Segment(polygon.vertices[j], polygon.vertices[i]),
						 circle))
				return true;
		return false;
	}
} // namespace Noon::Math
