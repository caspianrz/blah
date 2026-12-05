#pragma once
#include <blah_resource_monitor.h>

namespace Blah::ResourcePlatform {
	using Due = std::array<bool, resource_category_count>;
	inline bool due(const Due &flags, ResourceCategory category) {
		return flags[static_cast<std::size_t>(category)];
	}
	struct Raw {
		ResourceSnapshot snapshot;
		struct Cpu {
			unsigned			  id;
			std::uint64_t		  busy, total;
			std::optional<double> user_seconds{}, kernel_seconds{};
		};
		std::optional<Cpu>									 cpu;
		std::vector<Cpu>									 cores;
		std::vector<std::pair<std::uint64_t, std::uint64_t>> thread_identity;
		std::vector<std::pair<unsigned, double>>			 frequencies_hz;
		std::vector<std::pair<unsigned, std::uint64_t>>		 throttle_counts;
		std::optional<std::uint64_t> read_bytes, write_bytes, read_ops,
			write_ops;
		void set(ResourceMetric metric, std::optional<double> value) {
			snapshot.metrics[static_cast<std::size_t>(metric)].value = value;
		}
	};
	void				  sample(const Due &flags, Raw &raw);
	void				  submit_gpu_time(std::uint64_t nanoseconds);
	std::optional<double> rate(std::optional<std::uint64_t> before,
							   std::optional<std::uint64_t> after,
							   double						seconds);
	ResourceStatistics	  summarize(const std::vector<ResourceSample> &samples,
									bool							   frame_time);
} // namespace Blah::ResourcePlatform
