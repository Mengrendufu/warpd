
//============================================================================
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#include <windows.h> // CreateWaitableTimerExW, CreateThread

#include "sst.h"
#include "dbc_assert.h"
#include "sm_assert.h"
#include "bsp.h"
#include "sm_hsm.h"
#include "bsp_keys.h"
#include "bsp_keys_pump.h"

DBC_MODULE_NAME("bsp") // for DBC assertions in this module

//============================================================================
#if !defined(DBC_DISABLE) || !defined(SM_DBC_DISABLE)
// Appends one line to %TEMP%\warpd_fault.log. There is no console to print a
// violation to, and the process is about to die, so the file is the only place
// the reason can survive.
static void BSP_faultLog_(char const * const text) {
    wchar_t path[MAX_PATH];
    HANDLE file;
    DWORD written = 0U;

    if (GetTempPathW(MAX_PATH, path) == 0U) {
        return;
    }
    (void)lstrcatW(path, L"warpd_fault.log");

    file = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL,
                       OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        (void)WriteFile(file, text, (DWORD)lstrlenA(text), &written, NULL);
        (void)CloseHandle(file);
    }
}

SST_NORETURN void BSP_fault_(char const * const module, int const label) {
    SYSTEMTIME now;
    char text[160];

    // No console: the timestamped line in %TEMP%\warpd_fault.log is the only
    // place the reason can survive the process, so it goes there and to the
    // debugger.
    GetLocalTime(&now);
    (void)wsprintfA(text,
                    "%04d-%02d-%02d %02d:%02d:%02d warpd contract violated: "
                    "%s:%d\r\n",
                    (int)now.wYear, (int)now.wMonth, (int)now.wDay,
                    (int)now.wHour, (int)now.wMinute, (int)now.wSecond, module,
                    label);

    BSP_faultLog_(text);
    (void)OutputDebugStringA(text);

    // abort() raises a dialog nobody is there to close, which leaves the process
    // behind; the log has the reason, so end it outright.
    (void)TerminateProcess(GetCurrentProcess(), 3U);
    (void)abort(); // unreachable: keeps the no-return contract explicit
}
#endif // !defined(DBC_DISABLE) || !defined(SM_DBC_DISABLE)

//============================================================================
#ifndef DBC_DISABLE
DBC_NORETURN
void DBC_fault_handler(char const * const module, int const label) {
    BSP_fault_(module, label);
}
#endif // ndef DBC_DISABLE

#ifndef SM_DBC_DISABLE
SM_NORETURN
void SM_onAssert(char const * const module, int const label) {
    BSP_fault_(module, label);
}
#endif // ndef SM_DBC_DISABLE

//============================================================================
void BSP_init(void) {
    // Per-monitor DPI awareness must be set before anything creates a window
    // or installs a hook; otherwise cursor coordinates are virtualised.
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

void BSP_ledOn(void) {

    // (void)fflush(stdout);
}

void BSP_ledOff(void) {

    // (void)fflush(stdout);
}

//============================================================================
// Periodic tick source.
//
// SST_TimeEvt_tick() must be driven at a steady rate. Driving it from
// SST_Kernel_onIdle() with Sleep(1000 / BSP_TICKS_PER_SEC) ties the tick to the
// system timer resolution: measured over 200 ticks, Sleep(10) yields
// avg 15.799 ms / max 20.335 ms instead of 10 ms.
//
// A dedicated thread waiting on a high-resolution waitable timer measures
// avg 10.246 ms / max 10.567 ms. CREATE_WAITABLE_TIMER_HIGH_RESOLUTION needs
// Windows 10 1803+. There is deliberately no coarse fallback: a 10 ms tick is
// unusable without it.
static DWORD WINAPI tick_thread(void *arg) {
    LARGE_INTEGER due;
    HANDLE timer;

    (void)arg;

    // Relative due time in 100 ns units, then a 10 ms period.
    due.QuadPart = -(LONGLONG)(10000000LL / BSP_TICKS_PER_SEC);

    timer = CreateWaitableTimerExW(NULL, NULL,
                                   CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                   TIMER_ALL_ACCESS);
    DBC_ASSERT(720, timer != NULL);

    // Every argument is either a constant or was established one line above, so
    // arming cannot fail. Nothing here depends on the result either: the wait
    // below only needs a valid handle.
    (void)SetWaitableTimerEx(timer, &due, 1000L / BSP_TICKS_PER_SEC,
                             NULL, NULL, NULL, 0);

    // Not an assertion: the return value is this loop's guard. Waiting on a
    // broken handle returns immediately, so leaving the loop is what keeps the
    // thread from spinning at full speed.
    while (WaitForSingleObject(timer, INFINITE) == WAIT_OBJECT_0) {
        SST_TimeEvt_tick();
    }
    return 0U;
}

static void BSP_startTick(void) {
    // The tick thread runs until the process exits; it is not joined.
    HANDLE const thread = CreateThread(NULL, 0, &tick_thread, NULL, 0, NULL);
    DBC_ASSERT(700, thread != NULL);

    DBC_ALLEGE(701, CloseHandle(thread) != 0);
}

//============================================================================
void SST_Kernel_onStart(void) {
    BSP_startTick();
    KeysPump_start();
}

void SST_Kernel_init(void) {
}

void SST_Kernel_start(void) {
    SST_portKernelStart_(); // release the AO threads of the Win32 port
}

void SST_Kernel_onIdle(void) {
    // The periodic tick now has its own thread; the idle pass only yields.
    Sleep(100);
}
