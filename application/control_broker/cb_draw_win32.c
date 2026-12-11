//============================================================================
#include <windows.h>
#include <string.h>

#include "sst.h"
#include "sm_port.h"
#include "dbc_assert.h"
#include "bsp_keys.h"
#include "bsp_mouse.h"
#include "control_broker.h"
#include "cb_draw.h"

DBC_MODULE_NAME("cb_draw")

//============================================================================
#define CB_DRAW_MAX_SCREENS 8U
#define CB_DRAW_MAX_HINTS 128U
#define CB_DRAW_QUEUE_LEN 64U

#define CB_DRAW_KEY_COLOR RGB(255, 0, 255) // colour key: transparent
#define CB_DRAW_BG_COLOR RGB(16, 16, 16)
#define CB_DRAW_FG_COLOR RGB(255, 255, 255)

#define CB_DRAW_BOX_W 44
#define CB_DRAW_BOX_H 22
#define CB_DRAW_GAP 6

// Two-level keyboard grid: level 1 is a fullscreen grid of two-character
// labels, level 2 refines inside the selected cell with single characters.
static char const s_chars[] = "asdfghjkl;";
#define CB_DRAW_CHARS ((uint8_t)(sizeof s_chars - 1U))
#define CB_DRAW_LEVEL2_GRID 3U

typedef struct {
    int x;
    int y;
    int w;
    int h;
    char label[4];
} CB_DrawHint;

typedef enum {
    CB_DRAW_HIDDEN = 0,
    CB_DRAW_LEVEL1,
    CB_DRAW_LEVEL2
} CB_DrawState;

typedef enum {
    CB_DRAW_SIG_ENTER = 0,
    CB_DRAW_SIG_KEY,
    CB_DRAW_SIG_LEAVE
} CB_DrawSig;

typedef struct {
    uint8_t sig;
    uint8_t code;
    uint8_t pressed;
} CB_DrawCmd;

typedef struct {
    HWND wnd;
    HDC dc;
    int x;
    int y;
    int w;
    int h;
} CB_DrawScreen;

//============================================================================
static CRITICAL_SECTION s_lock;
static HANDLE s_wake;
static HANDLE s_ready;
static HANDLE s_thread;
static volatile LONG s_stop;

static CB_DrawCmd s_queue[CB_DRAW_QUEUE_LEN];
static uint16_t s_head;
static uint16_t s_tail;

static CB_DrawScreen s_screens[CB_DRAW_MAX_SCREENS];
static size_t s_nScreens;

// Draw-side state: the topology never leaves this thread.
static CB_DrawState s_state;
static bool s_visible;
static CB_DrawHint s_hints[CB_DRAW_MAX_HINTS];
static uint16_t s_nHints;
static CB_DrawHint s_matched[CB_DRAW_MAX_HINTS];
static uint16_t s_nMatched;
static char s_prefix[4];
static uint8_t s_prefixLen;

//============================================================================
// ShowWindow invalidates the window, so only touch it when visibility really
// changes; otherwise every drain would kick off another paint round.
static void CB_Draw_setVisible(bool const show) {
    size_t i;

    if (s_visible == show) {
        return;
    }
    s_visible = show;

    for (i = 0; i < s_nScreens; ++i) {
        (void)ShowWindow(s_screens[i].wnd, show ? SW_SHOWNOACTIVATE : SW_HIDE);
    }
}

static void CB_Draw_paintScreen(CB_DrawScreen const * const scr) {
    RECT full;
    HBRUSH clear;
    HBRUSH bg;
    size_t i;

    full.left = 0;
    full.top = 0;
    full.right = scr->w;
    full.bottom = scr->h;

    clear = CreateSolidBrush(CB_DRAW_KEY_COLOR);
    (void)FillRect(scr->dc, &full, clear);
    (void)DeleteObject(clear);

    if (s_state == CB_DRAW_HIDDEN) {
        return;
    }

    bg = CreateSolidBrush(CB_DRAW_BG_COLOR);
    (void)SetBkMode(scr->dc, TRANSPARENT);
    (void)SetTextColor(scr->dc, CB_DRAW_FG_COLOR);

    for (i = 0; i < s_nMatched; ++i) {
        CB_DrawHint const * const hint = &s_matched[i];
        RECT r;

        r.left = hint->x - scr->x;
        r.top = hint->y - scr->y;
        r.right = r.left + hint->w;
        r.bottom = r.top + hint->h;

        if ((r.right <= 0) || (r.bottom <= 0) || (r.left >= scr->w) ||
            (r.top >= scr->h)) {
            continue; // not on this screen
        }

        (void)FillRect(scr->dc, &r, bg);
        (void)DrawTextA(scr->dc, hint->label, -1, &r,
                        DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    }

    (void)DeleteObject(bg);
}

static void CB_Draw_repaintAll(void) {
    size_t i;

    for (i = 0; i < s_nScreens; ++i) {
        CB_Draw_paintScreen(&s_screens[i]);
    }
}

//............................................................................
static LRESULT CALLBACK CB_Draw_wndProc(HWND wnd, UINT msg, WPARAM wParam,
                                        LPARAM lParam) {
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        size_t i;

        // Without BeginPaint/EndPaint the update region stays invalid and the
        // system keeps posting WM_PAINT, which starves the command queue.
        (void)BeginPaint(wnd, &ps);

        for (i = 0; i < s_nScreens; ++i) {
            if (s_screens[i].wnd == wnd) {
                CB_Draw_paintScreen(&s_screens[i]);
            }
        }

        (void)EndPaint(wnd, &ps);
        return 0;
    }
    return DefWindowProcW(wnd, msg, wParam, lParam);
}

static BOOL CALLBACK CB_Draw_addScreen(HMONITOR mon, HDC hdc, LPRECT rect,
                                       LPARAM data) {
    CB_DrawScreen * scr;
    HINSTANCE const inst = GetModuleHandleW(NULL);

    (void)mon;
    (void)hdc;
    (void)data;

    DBC_ASSERT(100, s_nScreens < CB_DRAW_MAX_SCREENS);

    scr = &s_screens[s_nScreens];
    scr->x = (int)rect->left;
    scr->y = (int)rect->top;
    scr->w = (int)(rect->right - rect->left);
    scr->h = (int)(rect->bottom - rect->top);

    scr->wnd = CreateWindowExW(
        WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED,
        L"warpd_overlay", L"", WS_POPUP, scr->x, scr->y, scr->w, scr->h, NULL,
        NULL, inst, NULL);
    DBC_ASSERT(110, scr->wnd != NULL);

    DBC_ALLEGE(120, SetLayeredWindowAttributes(scr->wnd, CB_DRAW_KEY_COLOR, 0,
                                               LWA_COLORKEY) != 0);
    scr->dc = GetDC(scr->wnd);
    DBC_ASSERT(130, scr->dc != NULL);

    ++s_nScreens;
    return TRUE;
}

//============================================================================
static void CB_Draw_addHint(int const cx, int const cy, char const * const label) {
    CB_DrawHint * hint;

    DBC_ASSERT(200, s_nHints < CB_DRAW_MAX_HINTS);

    hint = &s_hints[s_nHints];
    hint->w = CB_DRAW_BOX_W;
    hint->h = CB_DRAW_BOX_H;
    hint->x = cx - (CB_DRAW_BOX_W / 2);
    hint->y = cy - (CB_DRAW_BOX_H / 2);
    (void)strncpy(hint->label, label, sizeof hint->label - 1U);
    hint->label[sizeof hint->label - 1U] = '\0';

    ++s_nHints;
}

// Fullscreen grid of two-character labels.
static void CB_Draw_buildLevel1(void) {
    int const vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int const vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int const vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int const vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    int const cellW = vw / (int)CB_DRAW_CHARS;
    int const cellH = vh / (int)CB_DRAW_CHARS;
    uint8_t col;
    uint8_t row;

    s_nHints = 0U;

    for (col = 0U; col < CB_DRAW_CHARS; ++col) {
        for (row = 0U; row < CB_DRAW_CHARS; ++row) {
            char label[3];

            label[0] = s_chars[col];
            label[1] = s_chars[row];
            label[2] = '\0';

            CB_Draw_addHint(vx + ((int)col * cellW) + (cellW / 2),
                            vy + ((int)row * cellH) + (cellH / 2), label);
        }
    }
}

// Single-character grid around the cell picked on level 1.
static void CB_Draw_buildLevel2(int const cx, int const cy) {
    int const stepX = CB_DRAW_BOX_W + CB_DRAW_GAP;
    int const stepY = CB_DRAW_BOX_H + CB_DRAW_GAP;
    int const spanX = ((int)CB_DRAW_LEVEL2_GRID * stepX) - CB_DRAW_GAP;
    int const spanY = ((int)CB_DRAW_LEVEL2_GRID * stepY) - CB_DRAW_GAP;
    int const x0 = cx - (spanX / 2) + (CB_DRAW_BOX_W / 2);
    int const y0 = cy - (spanY / 2) + (CB_DRAW_BOX_H / 2);
    uint8_t col;
    uint8_t row;
    uint8_t n = 0U;

    s_nHints = 0U;

    for (row = 0U; row < CB_DRAW_LEVEL2_GRID; ++row) {
        for (col = 0U; col < CB_DRAW_LEVEL2_GRID; ++col) {
            char label[2];

            label[0] = s_chars[n];
            label[1] = '\0';
            ++n;

            CB_Draw_addHint(x0 + ((int)col * stepX),
                            y0 + ((int)row * stepY), label);
        }
    }
}

static void CB_Draw_filter(void) {
    uint16_t i;

    s_nMatched = 0U;

    for (i = 0U; i < s_nHints; ++i) {
        if (strncmp(s_hints[i].label, s_prefix, (size_t)s_prefixLen) == 0) {
            s_matched[s_nMatched] = s_hints[i];
            ++s_nMatched;
        }
    }
}

static void CB_Draw_restartPrefix(void) {
    s_prefixLen = 0U;
    s_prefix[0] = '\0';
    (void)memcpy(s_matched, s_hints, sizeof s_matched);
    s_nMatched = s_nHints;
}

//............................................................................
// Reports completion to the broker. The jump itself has already happened here:
// the side that owns the coordinates performs the positioning.
static void CB_Draw_reportDone(void) {
    SST_Evt * const evt = SST_NEW(SST_Evt, CONTROLBROKER_HINT_DONE_SIG);
    SST_Task_post(AO_ControlBroker, evt);
}

static void CB_Draw_doEnter(void) {
    CB_Draw_buildLevel1();
    CB_Draw_restartPrefix();
    s_state = CB_DRAW_LEVEL1;
    CB_Draw_setVisible(true);
}

static void CB_Draw_doLeave(void) {
    s_state = CB_DRAW_HIDDEN;
    s_nHints = 0U;
    s_nMatched = 0U;
    s_prefixLen = 0U;
    CB_Draw_setVisible(false);
}

static char CB_Draw_charOf(uint8_t const keyCode) {
    size_t i;

    if ((keyCode >= (uint8_t)BSP_KEY_A) && (keyCode <= (uint8_t)BSP_KEY_Z)) {
        char const c = (char)('a' + (keyCode - (uint8_t)BSP_KEY_A));

        // Only accept characters that can appear in a label; otherwise the grid
        // would contain cells nobody can type.
        for (i = 0U; i < (size_t)CB_DRAW_CHARS; ++i) {
            if (s_chars[i] == c) {
                return c;
            }
        }
        return '\0';
    }
    if (keyCode == (uint8_t)BSP_KEY_SEMICOLON) {
        for (i = 0U; i < (size_t)CB_DRAW_CHARS; ++i) {
            if (s_chars[i] == ';') {
                return ';';
            }
        }
    }
    return '\0';
}

static void CB_Draw_doKey(uint8_t const keyCode, uint8_t const pressed) {
    char const c = CB_Draw_charOf(keyCode);

    if ((pressed == 0U) || (c == '\0') || (s_state == CB_DRAW_HIDDEN)) {
        return;
    }
    if (s_prefixLen >= (uint8_t)(sizeof s_prefix - 1U)) {
        return;
    }

    s_prefix[s_prefixLen] = c;
    ++s_prefixLen;
    s_prefix[s_prefixLen] = '\0';

    CB_Draw_filter();

    if (s_nMatched != 1U) {
        return; // keep waiting; an empty result just shows nothing
    }

    {
        CB_DrawHint const hit = s_matched[0];
        int const cx = hit.x + (hit.w / 2);
        int const cy = hit.y + (hit.h / 2);

        if (s_state == CB_DRAW_LEVEL1) {
            CB_Draw_buildLevel2(cx, cy);
            CB_Draw_restartPrefix();
            s_state = CB_DRAW_LEVEL2;
            return;
        }

        // Level 2: this is the final point.
        BSP_mouseMoveTo(cx, cy);
        CB_Draw_doLeave();
        CB_Draw_reportDone();
    }
}

//............................................................................
static void CB_Draw_apply(CB_DrawCmd const * const cmd) {
    switch ((CB_DrawSig)cmd->sig) {
        case CB_DRAW_SIG_ENTER: {
            CB_Draw_doEnter();
            break;
        }
        case CB_DRAW_SIG_KEY: {
            CB_Draw_doKey(cmd->code, cmd->pressed);
            break;
        }
        case CB_DRAW_SIG_LEAVE: {
            CB_Draw_doLeave();
            break;
        }
        default: {
            break;
        }
    }
}

static void CB_Draw_drain(void) {
    for (;;) {
        CB_DrawCmd cmd;

        EnterCriticalSection(&s_lock);
        if (s_head == s_tail) {
            LeaveCriticalSection(&s_lock);
            break;
        }
        cmd = s_queue[s_head];
        s_head = (uint16_t)((s_head + 1U) % CB_DRAW_QUEUE_LEN);
        LeaveCriticalSection(&s_lock);

        CB_Draw_apply(&cmd);
    }
}

//............................................................................
static DWORD WINAPI CB_Draw_thread(void *arg) {
    WNDCLASSW wc;
    MSG msg;

    (void)arg;

    (void)memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = (WNDPROC)&CB_Draw_wndProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"warpd_overlay";
    DBC_ASSERT(140, RegisterClassW(&wc) != 0U);

    (void)EnumDisplayMonitors(NULL, NULL, &CB_Draw_addScreen, 0);
    DBC_ASSERT(150, s_nScreens > 0U);

    s_state = CB_DRAW_HIDDEN;
    (void)SetEvent(s_ready);

    for (;;) {
        DWORD const r = MsgWaitForMultipleObjectsEx(1U, &s_wake, INFINITE,
                                                    QS_ALLINPUT,
                                                    MWMO_INPUTAVAILABLE);

        if (r == WAIT_OBJECT_0) {
            if (s_stop != 0) {
                break;
            }
            CB_Draw_drain();
            CB_Draw_repaintAll();
        } else if (r == (WAIT_OBJECT_0 + 1U)) {
            while (PeekMessageW(&msg, NULL, 0U, 0U, PM_REMOVE) != 0) {
                (void)TranslateMessage(&msg);
                (void)DispatchMessageW(&msg);
            }
        } else {
            DBC_ERROR(160);
            break;
        }
    }

    CB_Draw_setVisible(false);
    (void)UnregisterClassW(L"warpd_overlay", GetModuleHandleW(NULL));
    return 0U;
}

//============================================================================
bool CB_Draw_start(void) {
    s_head = 0U;
    s_tail = 0U;
    s_nScreens = 0U;
    s_nHints = 0U;
    s_nMatched = 0U;
    s_prefixLen = 0U;
    s_state = CB_DRAW_HIDDEN;
    s_stop = 0L;

    InitializeCriticalSection(&s_lock);

    s_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    DBC_ASSERT(170, s_wake != NULL);
    s_ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    DBC_ASSERT(180, s_ready != NULL);

    s_thread = CreateThread(NULL, 0U, &CB_Draw_thread, NULL, 0U, NULL);
    DBC_ASSERT(190, s_thread != NULL);

    (void)WaitForSingleObject(s_ready, INFINITE);
    return true;
}

void CB_Draw_stop(void) {
    (void)InterlockedExchange(&s_stop, 1L);
    (void)SetEvent(s_wake);
    (void)WaitForSingleObject(s_thread, INFINITE);

    (void)CloseHandle(s_thread);
    (void)CloseHandle(s_ready);
    (void)CloseHandle(s_wake);
    DeleteCriticalSection(&s_lock);
}

//............................................................................
static void CB_Draw_post(uint8_t const sig, uint8_t const code,
                         uint8_t const pressed) {
    uint16_t next;

    EnterCriticalSection(&s_lock);

    next = (uint16_t)((s_tail + 1U) % CB_DRAW_QUEUE_LEN);
    DBC_ASSERT(210, next != s_head); // the queue must not overflow

    s_queue[s_tail].sig = sig;
    s_queue[s_tail].code = code;
    s_queue[s_tail].pressed = pressed;
    s_tail = next;

    LeaveCriticalSection(&s_lock);

    (void)SetEvent(s_wake);
}

bool CB_Draw_hintEnter(void) {
    CB_Draw_post(CB_DRAW_SIG_ENTER, 0U, 0U);
    return true;
}

bool CB_Draw_hintKey(uint8_t const keyCode, uint8_t const pressed) {
    CB_Draw_post(CB_DRAW_SIG_KEY, keyCode, pressed);
    return true;
}

bool CB_Draw_hintLeave(void) {
    CB_Draw_post(CB_DRAW_SIG_LEAVE, 0U, 0U);
    return true;
}
