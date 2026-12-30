/*
 ==============================================================================

 This file is part of the iPlug 2 library. Copyright (C) the iPlug 2 developers.

 See LICENSE.txt for  more info.

 ==============================================================================
*/

#include "IPlugAPP_clock.h"

#include <chrono>
#include <cstdint>

#if defined _WIN32
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <mmsystem.h>
#elif defined __APPLE__
  #include <mach/mach.h>
  #include <mach/mach_time.h>
  #include <mach/thread_policy.h>
  void* IPlugAPPClockBeginActivity(); // IPlugAPP_clock_mac.mm
  void IPlugAPPClockEndActivity(void* activity);
#endif

static constexpr double kResyncNs = 250e6; // later than this: don't catch up

#if defined _WIN32

namespace
{
/** What makes the thread and its timer precise, for as long as the thread runs */
struct Precise
{
  HANDLE timer = nullptr, task = nullptr;
  HMODULE avrt = nullptr;

  Precise()
  {
    timeBeginPeriod(1);

    // Windows 11 ignores the timer resolution of an app whose window is hidden or minimized, unless told not to
    struct { ULONG version, control, state; } throttling { 1, 0x1 | 0x4, 0 }; // execution speed, ignore timer resolution: both off
    using SetInfo = BOOL (WINAPI*)(HANDLE, int, LPVOID, DWORD);
    if (auto set = reinterpret_cast<SetInfo>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetProcessInformation"))))
      set(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &throttling, sizeof(throttling));

    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED); // no sleep while playing

    timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* high resolution, Windows 10 1803 */, TIMER_ALL_ACCESS);
    if (!timer)
      timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);

    avrt = LoadLibraryExW(L"avrt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    using SetTask = HANDLE (WINAPI*)(LPCWSTR, LPDWORD);
    DWORD index = 0;
    if (auto set = avrt ? reinterpret_cast<SetTask>(reinterpret_cast<void*>(GetProcAddress(avrt, "AvSetMmThreadCharacteristicsW"))) : nullptr)
      task = set(L"Pro Audio", &index);
    if (!task)
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
  }

  ~Precise()
  {
    using Revert = BOOL (WINAPI*)(HANDLE);
    if (task)
      if (auto revert = reinterpret_cast<Revert>(reinterpret_cast<void*>(GetProcAddress(avrt, "AvRevertMmThreadCharacteristics"))))
        revert(task);
    if (avrt) FreeLibrary(avrt);
    if (timer) CloseHandle(timer);
    SetThreadExecutionState(ES_CONTINUOUS);
    timeEndPeriod(1);
  }

  void WaitUntil(double ns)
  {
    for (;;)
    {
      const double left = ns - IPlugAPPClock::Now();
      if (left <= 0.)
        return;
      LARGE_INTEGER due;
      due.QuadPart = -static_cast<LONGLONG>(left / 100.) - 1;
      if (!timer || !SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) || WaitForSingleObject(timer, 1000) != WAIT_OBJECT_0)
        Sleep(1);
    }
  }
};
}

double IPlugAPPClock::Now()
{
  static const double nsPerCount = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1e9 / static_cast<double>(f.QuadPart); }();
  LARGE_INTEGER c;
  QueryPerformanceCounter(&c);
  return static_cast<double>(c.QuadPart) * nsPerCount;
}

#elif defined __APPLE__

static double NsPerTick()
{
  static const double ns = [] { mach_timebase_info_data_t t; mach_timebase_info(&t); return static_cast<double>(t.numer) / t.denom; }();
  return ns;
}

namespace
{
struct Precise
{
  Precise()
  {
    // the priority of an audio thread: some work in every period, done well before its end
    thread_time_constraint_policy_data_t policy;
    policy.period = static_cast<uint32_t>(1.33e6 / NsPerTick());
    policy.computation = static_cast<uint32_t>(0.3e6 / NsPerTick());
    policy.constraint = static_cast<uint32_t>(1.0e6 / NsPerTick());
    policy.preemptible = 1;
    const auto self = mach_thread_self();
    thread_policy_set(self, THREAD_TIME_CONSTRAINT_POLICY, reinterpret_cast<thread_policy_t>(&policy), THREAD_TIME_CONSTRAINT_POLICY_COUNT);
    mach_port_deallocate(mach_task_self(), self);
  }
  void WaitUntil(double ns) { mach_wait_until(static_cast<uint64_t>(ns / NsPerTick())); }
};
}

double IPlugAPPClock::Now() { return static_cast<double>(mach_absolute_time()) * NsPerTick(); }

#else

namespace
{
struct Precise
{
  void WaitUntil(double ns) { std::this_thread::sleep_until(std::chrono::steady_clock::time_point(std::chrono::nanoseconds(static_cast<int64_t>(ns)))); }
};
}

double IPlugAPPClock::Now()
{
  return static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

#endif

void IPlugAPPClock::Start(double periodSeconds, std::function<void()> tick)
{
  Stop();
  mTick = std::move(tick);
  mStop = false;
#if defined __APPLE__
  mActivity = IPlugAPPClockBeginActivity();
#endif
  mThread = std::thread([this, periodSeconds]() { Run(periodSeconds * 1e9); });
}

void IPlugAPPClock::Stop()
{
  mStop = true;
  if (mThread.joinable())
    mThread.join();
#if defined __APPLE__
  if (mActivity)
    IPlugAPPClockEndActivity(mActivity);
  mActivity = nullptr;
#endif
}

void IPlugAPPClock::Run(double periodNs)
{
  Precise precise;
  double start = Now();
  double n = 0.;

  while (!mStop)
  {
    n += 1.;
    const double due = start + n * periodNs; // from the start, so that no error adds up
    precise.WaitUntil(due);
    if (mStop)
      break;
    if (Now() - due > kResyncNs)
    {
      start = Now();
      n = 0.;
    }
    mTick();
  }
}
