#include "WinPerf.h"

#ifdef _WIN32
 #ifndef _WIN32_WINNT
  #define _WIN32_WINNT 0x0A00
 #elif _WIN32_WINNT < 0x0A00
  #undef _WIN32_WINNT
  #define _WIN32_WINNT 0x0A00
 #endif
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <avrt.h>
 #pragma comment (lib, "avrt.lib")

namespace winperf
{
    static void throttling (bool allowed)
    {
       #ifdef PROCESS_POWER_THROTTLING_CURRENT_VERSION
        PROCESS_POWER_THROTTLING_STATE s {};
        s.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        s.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
        s.StateMask = allowed ? PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0;
        SetProcessInformation (GetCurrentProcess(), ProcessPowerThrottling, &s, sizeof (s));
       #else
        (void) allowed;
       #endif
    }

    void boostProcess()
    {
        SetPriorityClass (GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
        throttling (false);
    }

    void backgroundProcess()
    {
        SetPriorityClass (GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
        throttling (true);
    }

    void proAudioThread()
    {
        thread_local bool done = false;
        if (done) return;
        done = true;
        DWORD index = 0;
        if (HANDLE h = AvSetMmThreadCharacteristicsW (L"Pro Audio", &index))
            AvSetMmThreadPriority (h, AVRT_PRIORITY_HIGH);
    }
}
#else
namespace winperf
{
    void boostProcess() {}
    void backgroundProcess() {}
    void proAudioThread() {}
}
#endif
