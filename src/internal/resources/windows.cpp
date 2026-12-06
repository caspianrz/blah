#include "../blah_resource_platform.h"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <algorithm>
#include <pdh.h>
#include <pdhmsg.h>
#include <powrprof.h>
#include <psapi.h>
#include <string>
#include <tlhelp32.h>
#include <windows.h>

namespace Blah::ResourcePlatform {
	namespace {
		using Metric   = ResourceMetric;
		using Category = ResourceCategory;
		std::uint64_t ticks(FILETIME time) {
			return (std::uint64_t(time.dwHighDateTime) << 32) |
				   time.dwLowDateTime;
		}
		class CpuCounters {
		  public:
			~CpuCounters() {
				if (query_)
					PdhCloseQuery(query_);
			}
			void sample(Raw &raw) {
				std::vector<DWORD> topology;
				const auto		   groups = GetActiveProcessorGroupCount();
				for (WORD group = 0; group < groups; ++group)
					topology.push_back(GetActiveProcessorCount(group));
				if (topology != topology_)
					configure(std::move(topology));
				if (!query_ || PdhCollectQueryData(query_) != ERROR_SUCCESS)
					return;
				if (const auto total = value(total_))
					raw.set(ResourceMetric::SystemCpu, total);
				for (unsigned id = 0; id < processors_.size(); ++id)
					raw.snapshot.cores.push_back(
						{id, value(processors_[id]), {}, {}, {}});
			}

		  private:
			static std::optional<double> value(PDH_HCOUNTER counter) {
				PDH_FMT_COUNTERVALUE result{};
				if (!counter ||
					PdhGetFormattedCounterValue(counter, PDH_FMT_DOUBLE,
												nullptr,
												&result) != ERROR_SUCCESS ||
					(result.CStatus != PDH_CSTATUS_VALID_DATA &&
					 result.CStatus != PDH_CSTATUS_NEW_DATA))
					return {};
				return result.doubleValue;
			}
			void configure(std::vector<DWORD> topology) {
				if (query_)
					PdhCloseQuery(query_);
				query_ = nullptr;
				total_ = nullptr;
				processors_.clear();
				topology_ = std::move(topology);
				if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS) {
					query_ = nullptr;
					return;
				}
				PdhAddEnglishCounterW(
					query_,
					L"\\Processor Information(_Total)\\% Processor Time", 0,
					&total_);
				for (std::size_t group = 0; group < topology_.size(); ++group) {
					for (DWORD core = 0; core < topology_[group]; ++core) {
						const auto	 path	 = L"\\Processor Information(" +
											   std::to_wstring(group) + L"," +
											   std::to_wstring(core) +
											   L")\\% Processor Time";
						PDH_HCOUNTER counter = nullptr;
						PdhAddEnglishCounterW(query_, path.c_str(), 0,
											  &counter);
						processors_.push_back(counter);
					}
				}
			}
			PDH_HQUERY				  query_ = nullptr;
			PDH_HCOUNTER			  total_ = nullptr;
			std::vector<PDH_HCOUNTER> processors_;
			std::vector<DWORD>		  topology_;
		};

		std::optional<double> virtual_bytes() {
			SYSTEM_INFO info{};
			GetSystemInfo(&info);
			auto address = reinterpret_cast<std::uintptr_t>(
				info.lpMinimumApplicationAddress);
			const auto maximum = reinterpret_cast<std::uintptr_t>(
				info.lpMaximumApplicationAddress);
			std::uint64_t total = 0;
			while (address < maximum) {
				MEMORY_BASIC_INFORMATION region{};
				if (!VirtualQuery(reinterpret_cast<const void *>(address),
								  &region, sizeof(region)))
					return {};
				const auto end =
					reinterpret_cast<std::uintptr_t>(region.BaseAddress) +
					region.RegionSize;
				if (end <= address)
					return {};
				if (region.State == MEM_COMMIT || region.State == MEM_RESERVE)
					total += end - address;
				address = end;
			}
			return total;
		}

		void frequency(Raw &raw) {
			if (GetActiveProcessorGroupCount() != 1)
				return;
			// Buffer layout documented for
			// CallNtPowerInformation(ProcessorInformation).
			struct ProcessorPower {
				ULONG number, maximum_mhz, current_mhz, limit_mhz,
					maximum_idle_state, current_idle_state;
			};
			std::vector<ProcessorPower> processors(GetActiveProcessorCount(0));
			if (processors.empty() ||
				CallNtPowerInformation(
					ProcessorInformation, nullptr, 0, processors.data(),
					static_cast<ULONG>(processors.size() *
									   sizeof(ProcessorPower))) != 0)
				return;
			double total = 0;
			for (const auto &processor: processors) {
				if (processor.current_mhz) {
					const auto hz = double(processor.current_mhz) * 1e6;
					raw.frequencies_hz.emplace_back(processor.number, hz);
					total += hz;
				}
			}
			std::sort(raw.frequencies_hz.begin(), raw.frequencies_hz.end());
			if (!raw.frequencies_hz.empty())
				raw.set(ResourceMetric::Frequency,
						total / raw.frequencies_hz.size());
		}

		void threads(Raw &raw) {
			const auto list = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
			if (list == INVALID_HANDLE_VALUE)
				return;
			THREADENTRY32 entry{};
			entry.dwSize   = sizeof(entry);
			unsigned count = 0;
			if (Thread32First(list, &entry)) {
				do {
					if (entry.th32OwnerProcessID == GetCurrentProcessId()) {
						++count;
						const auto thread =
							OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE,
									   entry.th32ThreadID);
						FILETIME created{}, exited{}, kernel{}, user{};
						if (thread) {
							if (GetThreadTimes(thread, &created, &exited,
											   &kernel, &user)) {
								raw.snapshot.threads.push_back(
									{entry.th32ThreadID,
									 {},
									 ticks(user) / 1e7,
									 ticks(kernel) / 1e7,
									 {}});
								raw.thread_identity.emplace_back(
									entry.th32ThreadID, ticks(created));
							}
							CloseHandle(thread);
						}
					}
					entry.dwSize = sizeof(entry);
				} while (Thread32Next(list, &entry));
				if (GetLastError() == ERROR_NO_MORE_FILES)
					raw.set(Metric::ThreadCount, count);
			}
			CloseHandle(list);
			std::sort(raw.snapshot.threads.begin(), raw.snapshot.threads.end(),
					  [](const auto &a, const auto &b) { return a.id < b.id; });
			std::sort(raw.thread_identity.begin(), raw.thread_identity.end());
		}
	} // namespace
	void sample(const Due &flags, Raw &raw) {
		const auto process = GetCurrentProcess();
		if (due(flags, Category::Cpu)) {
			thread_local CpuCounters counters;
			counters.sample(raw);
			FILETIME idle{}, kernel{}, user{}, created{}, exited{};
			// GetSystemTimes is scoped to the primary processor group on large
			// hosts.
			if (GetActiveProcessorGroupCount() == 1 &&
				GetSystemTimes(&idle, &kernel, &user)) {
				const auto total = ticks(kernel) + ticks(user);
				if (total >= ticks(idle))
					raw.cpu = Raw::Cpu{0, total - ticks(idle), total};
				if (ticks(kernel) >= ticks(idle)) {
					raw.set(Metric::SystemUserTime, ticks(user) / 1e7);
					raw.set(Metric::SystemKernelTime,
							(ticks(kernel) - ticks(idle)) / 1e7);
				}
			}
			if (GetProcessTimes(process, &created, &exited, &kernel, &user)) {
				raw.set(Metric::UserTime, ticks(user) / 1e7);
				raw.set(Metric::KernelTime, ticks(kernel) / 1e7);
			}
		}
		if (due(flags, Category::Threads))
			threads(raw);
		if (due(flags, Category::Power))
			frequency(raw);
		if (due(flags, Category::Memory)) {
			MEMORYSTATUSEX host{};
			host.dwLength = sizeof(host);
			if (GlobalMemoryStatusEx(&host)) {
				raw.set(Metric::RamTotal, host.ullTotalPhys);
				raw.set(Metric::RamAvailable, host.ullAvailPhys);
				raw.set(Metric::RamUsed, host.ullTotalPhys - host.ullAvailPhys);
			}
			raw.set(Metric::Virtual, virtual_bytes());
			PROCESS_MEMORY_COUNTERS_EX memory{};
			memory.cb = sizeof(memory);
			if (GetProcessMemoryInfo(
					process,
					reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory),
					sizeof(memory))) {
				raw.set(Metric::Resident, memory.WorkingSetSize);
				raw.set(Metric::Peak, memory.PeakWorkingSetSize);
				raw.set(Metric::Private, memory.PrivateUsage);
			}
		}
	}
} // namespace Blah::ResourcePlatform
