#include "blah_hardware_platform.h"
#include <sys/resource.h>

namespace Blah::HardwarePlatform {
	namespace {
		std::optional<std::uint64_t> soft_limit(int resource) {
			rlimit limit{};
			if (getrlimit(resource, &limit) == 0 && limit.rlim_cur != RLIM_INFINITY)
				return limit.rlim_cur;
			return {};
		}
	}

	void detect_posix_limits(ResourceLimitInfo &limits) {
#ifdef RLIMIT_AS
		limits.process_address_space_bytes = soft_limit(RLIMIT_AS);
#endif
		limits.process_data_bytes = soft_limit(RLIMIT_DATA);
#ifdef RLIMIT_RSS
		limits.process_resident_bytes = soft_limit(RLIMIT_RSS);
#endif
		limits.open_files = soft_limit(RLIMIT_NOFILE);
		limits.cpu_time_seconds = soft_limit(RLIMIT_CPU);
#ifdef RLIMIT_NPROC
		limits.user_processes = soft_limit(RLIMIT_NPROC);
#endif
	}
}
