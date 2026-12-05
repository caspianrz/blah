#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace Blah {
	using Vec2	= glm::vec<2, float, glm::packed_highp>;
	using IVec2 = glm::vec<2, int, glm::packed_highp>;
	using UVec2 = glm::vec<2, unsigned int, glm::packed_highp>;
	using Vec4	= glm::vec<4, float, glm::packed_highp>;
	using Mat2	= glm::mat<2, 2, float, glm::packed_highp>;
	using Mat3	= glm::mat<3, 3, float, glm::packed_highp>;
	using Mat4	= glm::mat<4, 4, float, glm::packed_highp>;

	static_assert(sizeof(Vec2) == 2 * sizeof(float));
	static_assert(sizeof(Vec4) == 4 * sizeof(float));
	static_assert(sizeof(Mat4) == 16 * sizeof(float));

	namespace Math {
		using glm::clamp;
		using glm::degrees;
		using glm::determinant;
		using glm::distance;
		using glm::dot;
		using glm::length;
		using glm::radians;
		using glm::transpose;

		inline constexpr float pi  = glm::pi<float>();
		inline constexpr float tau = glm::two_pi<float>();

		inline float cross(Vec2 a, Vec2 b) {
			return a.x * b.y - a.y * b.x;
		}
		inline Vec2 perpendicular(Vec2 v) {
			return {-v.y, v.x};
		}

		inline Vec2 normalize(Vec2 v) {
			const float scale = std::max(std::abs(v.x), std::abs(v.y));
			return scale > 0 && std::isfinite(scale) ? glm::normalize(v / scale)
													 : Vec2(0);
		}

		inline Vec2 project(Vec2 v, Vec2 axis) {
			const Vec2 unit = Math::normalize(axis);
			return unit * dot(v, unit);
		}

		inline Vec2 reflect(Vec2 v, Vec2 normal) {
			return glm::reflect(v, Math::normalize(normal));
		}

		inline float angle(Vec2 v) {
			return v == Vec2(0) ? 0.f : std::atan2(v.y, v.x);
		}

		inline float signed_angle(Vec2 from, Vec2 to) {
			const Vec2 a = Math::normalize(from), b = Math::normalize(to);
			return a == Vec2(0) || b == Vec2(0)
					   ? 0.f
					   : std::atan2(cross(a, b), dot(a, b));
		}

		inline Mat2 rotation_basis(float radians) {
			const float c = std::cos(radians), s = std::sin(radians);
			return Mat2(c, s, -s, c);
		}

		inline Vec2 rotate(Vec2 v, float radians) {
			return rotation_basis(radians) * v;
		}

		inline Mat3 translation(Vec2 offset) {
			Mat3 result(1);
			result[2] = {offset.x, offset.y, 1};
			return result;
		}

		inline Mat3 scaling(Vec2 scale) {
			Mat3 result(1);
			result[0][0] = scale.x;
			result[1][1] = scale.y;
			return result;
		}

		inline Mat3 rotation(float radians) {
			return Mat3(rotation_basis(radians));
		}

		inline Mat3 around_pivot(const Mat3 &transform, Vec2 pivot) {
			return translation(pivot) * transform * translation(-pivot);
		}

		inline Mat3 scaling(float scale) {
			return scaling(Vec2(scale));
		}
		inline Mat3 scaling(float x, float y) {
			return scaling(Vec2(x, y));
		}
		inline Mat3 scaling(float scale, Vec2 pivot) {
			return around_pivot(scaling(scale), pivot);
		}

		// The local pivot maps to position.
		inline Mat3 affine(Vec2 position, Vec2 pivot, Vec2 scale,
						   float radians) {
			const Mat2 basis =
				rotation_basis(radians) * Mat2(scale.x, 0, 0, scale.y);
			const Vec2 offset = position - basis * pivot;
			Mat3	   result(basis);
			result[2] = {offset.x, offset.y, 1};
			return result;
		}

		inline Vec2 transform_point(const Mat3 &matrix, Vec2 point) {
			return Vec2(matrix[0]) * point.x + Vec2(matrix[1]) * point.y +
				   Vec2(matrix[2]);
		}

		inline Vec2 transform_direction(const Mat3 &matrix, Vec2 direction) {
			return Mat2(matrix) * direction;
		}

		// GLM performs the inversion in double precision so float determinants
		// do not overflow or underflow before the inverse is formed.
		template<glm::length_t N>
		std::optional<glm::mat<N, N, float, glm::packed_highp>>
		try_inverse(const glm::mat<N, N, float, glm::packed_highp> &matrix) {
			using Wide = glm::mat<N, N, double, glm::packed_highp>;
			const Wide	 wide(matrix);
			const double det = determinant(wide);
			if (!std::isfinite(det) || det == 0)
				return std::nullopt;
			const Wide result = glm::inverse(wide);
			for (glm::length_t col = 0; col < N; ++col)
				for (glm::length_t row = 0; row < N; ++row)
					if (!(std::abs(result[col][row]) <=
						  std::numeric_limits<float>::max()))
						return std::nullopt;
			return glm::mat<N, N, float, glm::packed_highp>(result);
		}

		inline Vec2 local_to_world(Vec2		   local,
								   const Mat3 &local_to_world_matrix) {
			return transform_point(local_to_world_matrix, local);
		}

		inline std::optional<Vec2>
		world_to_local(Vec2 world, const Mat3 &local_to_world_matrix) {
			const auto inverse = try_inverse(local_to_world_matrix);
			if (!inverse)
				return std::nullopt;
			return transform_point(*inverse, world);
		}

		// Bounds are given in screen order. The 2D plane maps to clip z = 0.
		inline std::optional<Mat3> orthographic(Vec2 top_left,
												Vec2 bottom_right) {
			const glm::dvec2 size =
				glm::dvec2(bottom_right) - glm::dvec2(top_left);
			if (size.x == 0 || size.y == 0 || !std::isfinite(size.x) ||
				!std::isfinite(size.y))
				return std::nullopt;
			const glm::dvec2 scale = glm::dvec2(2, -2) / size;
			const glm::dvec2 offset =
				glm::dvec2(-1, 1) - glm::dvec2(top_left) * scale;
			constexpr double limit = std::numeric_limits<float>::max();
			if (std::abs(scale.x) > limit || std::abs(scale.y) > limit ||
				std::abs(offset.x) > limit || std::abs(offset.y) > limit)
				return std::nullopt;
			Mat3 result = scaling(Vec2(scale));
			result[2]	= {float(offset.x), float(offset.y), 1};
			return result;
		}

		inline Mat4 embed_affine(const Mat3 &matrix) {
			return Mat4(matrix[0].x, matrix[0].y, 0, 0, matrix[1].x,
						matrix[1].y, 0, 0, 0, 0, 1, 0, matrix[2].x, matrix[2].y,
						0, 1);
		}

		inline Vec2 viewport_to_screen(Vec2 uv, Vec2 origin, Vec2 size) {
			return origin + uv * size;
		}

		inline std::optional<Vec2> screen_to_viewport(Vec2 screen, Vec2 origin,
													  Vec2 size) {
			if (!(size.x > 0 && size.y > 0) || !std::isfinite(size.x) ||
				!std::isfinite(size.y))
				return std::nullopt;
			return (screen - origin) / size;
		}

		inline Vec2 world_to_screen(Vec2 world, const Mat3 &world_to_clip,
									Vec2 origin, Vec2 size) {
			const Vec2 clip = transform_point(world_to_clip, world);
			return viewport_to_screen(clip * Vec2(.5f, -.5f) + Vec2(.5f),
									  origin, size);
		}

		inline std::optional<Vec2> screen_to_world(Vec2		   screen,
												   const Mat3 &world_to_clip,
												   Vec2 origin, Vec2 size) {
			const auto uv = screen_to_viewport(screen, origin, size);
			if (!uv)
				return std::nullopt;
			return world_to_local((*uv - Vec2(.5f)) * Vec2(2, -2),
								  world_to_clip);
		}

		inline float lerp(float a, float b, float t) {
			return glm::mix(a, b, t);
		}
		inline Vec2 lerp(Vec2 a, Vec2 b, float t) {
			return glm::mix(a, b, t);
		}

		inline float wrap_angle(float radians) {
			const float wrapped = std::remainder(radians, tau);
			return wrapped == pi ? -pi : wrapped;
		}

		inline float lerp_angle(float a, float b, float t) {
			return a + wrap_angle(b - a) * t;
		}

		inline float smoothstep(float low, float high, float value) {
			if (low == high)
				return value < low ? 0.f : 1.f;
			if (high < low)
				return 1.f - glm::smoothstep(high, low, value);
			return glm::smoothstep(low, high, value);
		}

		inline bool nearly_equal(float a, float b, float absolute = 1e-6f,
								 float relative = 1e-6f) {
			return a == b ||
				   (std::isfinite(a) && std::isfinite(b) &&
					std::abs(a - b) <=
						std::max(absolute, relative * std::max(std::abs(a),
															   std::abs(b))));
		}
	} // namespace Math
} // namespace Blah
