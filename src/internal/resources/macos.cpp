#include "../blah_resource_platform.h"
#include <algorithm>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/processor_info.h>
#include <sys/resource.h>
#include <sys/sysctl.h>
#include <unistd.h>

namespace Blah::ResourcePlatform {
	namespace {
		using Metric   = ResourceMetric;
		using Category = ResourceCategory;
		double seconds(timeval value) {
			return value.tv_sec + value.tv_usec / 1e6;
		}
		void cpu(Raw &raw, mach_port_t host) {
			processor_info_array_t info	 = nullptr;
			natural_t			   cores = 0;
			mach_msg_type_number_t count = 0;
			if (host_processor_info(host, PROCESSOR_CPU_LOAD_INFO, &cores,
									&info, &count) == KERN_SUCCESS) {
				std::uint64_t busy = 0, total = 0;
				for (unsigned i = 0;
					 i < cores && (i + 1) * CPU_STATE_MAX <= count; ++i) {
					const auto *ticks =
						reinterpret_cast<const natural_t *>(info) +
						i * CPU_STATE_MAX;
					const auto active = std::uint64_t(ticks[CPU_STATE_USER]) +
										ticks[CPU_STATE_SYSTEM] +
										ticks[CPU_STATE_NICE];
					const auto sum	  = active + ticks[CPU_STATE_IDLE];
					raw.cores.push_back({i, active, sum});
					busy += active;
					total += sum;
				}
				raw.cpu = Raw::Cpu{0, busy, total};
				vm_deallocate(mach_task_self(),
							  reinterpret_cast<vm_address_t>(info),
							  count * sizeof(integer_t));
			}
			rusage usage{};
			if (getrusage(RUSAGE_SELF, &usage) == 0) {
				raw.set(Metric::UserTime, seconds(usage.ru_utime));
				raw.set(Metric::KernelTime, seconds(usage.ru_stime));
			}
		}
		void threads(Raw &raw) {
			thread_act_array_t	   list	 = nullptr;
			mach_msg_type_number_t count = 0;
			if (task_threads(mach_task_self(), &list, &count) != KERN_SUCCESS)
				return;
			raw.set(Metric::ThreadCount, count);
			for (unsigned i = 0; i < count; ++i) {
				thread_identifier_info_data_t id{};
				thread_basic_info_data_t	  time{};
				mach_msg_type_number_t id_count = THREAD_IDENTIFIER_INFO_COUNT,
									   time_count = THREAD_BASIC_INFO_COUNT;
				if (thread_info(list[i], THREAD_IDENTIFIER_INFO,
								reinterpret_cast<thread_info_t>(&id),
								&id_count) == KERN_SUCCESS &&
					thread_info(list[i], THREAD_BASIC_INFO,
								reinterpret_cast<thread_info_t>(&time),
								&time_count) == KERN_SUCCESS) {
					const auto key = id.thread_id;
					raw.snapshot.threads.push_back(
						{key,
						 {},
						 time.user_time.seconds +
							 time.user_time.microseconds / 1e6,
						 time.system_time.seconds +
							 time.system_time.microseconds / 1e6,
						 {}});
					raw.thread_identity.emplace_back(key, id.thread_id);
				}
				mach_port_deallocate(mach_task_self(), list[i]);
			}
			vm_deallocate(mach_task_self(),
						  reinterpret_cast<vm_address_t>(list),
						  count * sizeof(thread_t));
			std::sort(raw.snapshot.threads.begin(), raw.snapshot.threads.end(),
					  [](const auto &a, const auto &b) { return a.id < b.id; });
			std::sort(raw.thread_identity.begin(), raw.thread_identity.end());
		}
	} // namespace
	void sample(const Due &flags, Raw &raw) {
		const auto host = mach_host_self();
		if (due(flags, Category::Cpu))
			cpu(raw, host);
		if (due(flags, Category::Threads))
			threads(raw);
		if (due(flags, Category::Memory)) {
			std::uint64_t total	 = 0;
			std::size_t	  length = sizeof(total);
			if (sysctlbyname("hw.memsize", &total, &length, nullptr, 0) == 0)
				raw.set(Metric::RamTotal, total);
			vm_statistics64_data_t vm{};
			mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
			vm_size_t			   page	 = 0;
			if (total && host_page_size(host, &page) == KERN_SUCCESS &&
				host_statistics64(host, HOST_VM_INFO64,
								  reinterpret_cast<host_info64_t>(&vm),
								  &count) == KERN_SUCCESS) {
				const auto available =
					(std::uint64_t(vm.free_count) + vm.inactive_count) * page;
				if (available <= total) {
					raw.set(Metric::RamAvailable, available);
					raw.set(Metric::RamUsed, total - available);
				}
			}
			struct xsw_usage swap{};
			length = sizeof(swap);
			if (sysctlbyname("vm.swapusage", &swap, &length, nullptr, 0) == 0)
				raw.set(Metric::Swap, swap.xsu_used);
			mach_task_basic_info_data_t task{};
			count = MACH_TASK_BASIC_INFO_COUNT;
			if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
						  reinterpret_cast<task_info_t>(&task),
						  &count) == KERN_SUCCESS) {
				raw.set(Metric::Resident, task.resident_size);
				raw.set(Metric::Peak, task.resident_size_max);
				raw.set(Metric::Virtual, task.virtual_size);
			}
		}
		if (due(flags, Category::Storage)) {
			rusage_info_v2 io{};
			if (proc_pid_rusage(getpid(), RUSAGE_INFO_V2,
								reinterpret_cast<rusage_info_t *>(&io)) == 0) {
				raw.read_bytes	= io.ri_diskio_bytesread;
				raw.write_bytes = io.ri_diskio_byteswritten;
			}
		}
		mach_port_deallocate(mach_task_self(), host);
	}
} // namespace Blah::ResourcePlatform
