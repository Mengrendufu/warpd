//============================================================================
#include <windows.h>

#include "bsp_mouse.h"

//============================================================================
// Absolute injection is the only movement primitive that both lands on an exact
// pixel and reaches applications as real mouse input (SetCursorPos does not
// generate WM_MOUSEMOVE, so drag selections never follow the cursor). Absolute
// moves are also exempt from pointer acceleration, unlike relative ones.
static LONG BSP_mouseNormalize(int const value, int const origin,
                              int const extent) {
    int const span = (extent > 1) ? (extent - 1) : 1;
    int const rel = value - origin;
    int num = rel * 65535;

    num += (num >= 0) ? (span / 2) : -(span / 2); // round half away from zero
    return (LONG)(num / span);
}

static void BSP_mouseSendAbsolute(int const x, int const y) {
    int const vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int const vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int const vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int const vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    INPUT in;

    (void)memset(&in, 0, sizeof in);
    in.type = INPUT_MOUSE;
    in.mi.dx = BSP_mouseNormalize(x, vx, vw);
    in.mi.dy = BSP_mouseNormalize(y, vy, vh);
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE
                    | MOUSEEVENTF_VIRTUALDESK;
    (void)SendInput(1, &in, sizeof in);
}

//============================================================================
void BSP_mouseGetPosition(int * const x, int * const y) {
    POINT p;

    p.x = 0;
    p.y = 0;
    (void)GetCursorPos(&p);

    if (x != (int *)0) {
        *x = (int)p.x;
    }
    if (y != (int *)0) {
        *y = (int)p.y;
    }
}

//............................................................................
void BSP_mouseMoveTo(int const x, int const y) {
    BSP_mouseSendAbsolute(x, y);
}

//............................................................................
void BSP_mouseMoveRel(int const dx, int const dy) {
    POINT p;

    if (GetCursorPos(&p) == 0) {
        return;
    }
    BSP_mouseSendAbsolute((int)p.x + dx, (int)p.y + dy);
}

//............................................................................
void BSP_mouseButton(BSP_MouseButton const button, bool const pressed) {
    INPUT in;

    (void)memset(&in, 0, sizeof in);
    in.type = INPUT_MOUSE;

    switch (button) {
        case BSP_MOUSE_BTN_RIGHT: {
            in.mi.dwFlags = pressed ? MOUSEEVENTF_RIGHTDOWN
                                    : MOUSEEVENTF_RIGHTUP;
            break;
        }
        case BSP_MOUSE_BTN_BACK: {
            in.mi.dwFlags = pressed ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            in.mi.mouseData = XBUTTON1;
            break;
        }
        case BSP_MOUSE_BTN_FORWARD: {
            in.mi.dwFlags = pressed ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
            in.mi.mouseData = XBUTTON2;
            break;
        }
        default: {
            in.mi.dwFlags = pressed ? MOUSEEVENTF_LEFTDOWN
                                    : MOUSEEVENTF_LEFTUP;
            break;
        }
    }

    (void)SendInput(1, &in, sizeof in);
}

static void BSP_mouseVk(WORD const vk, bool const down) {
    INPUT in;

    (void)memset(&in, 0, sizeof in);
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.dwFlags = down ? 0U : KEYEVENTF_KEYUP;
    (void)SendInput(1, &in, sizeof in);
}

void BSP_mouseClick(BSP_MouseButton const button, uint8_t const mods) {
    bool const shift = (mods & BSP_MOUSE_MOD_SHIFT) != 0U;
    bool const ctrl = (mods & BSP_MOUSE_MOD_CTRL) != 0U;
    bool const alt = (mods & BSP_MOUSE_MOD_ALT) != 0U;

    // Press the modifiers the user is holding, click, lift them again. Their own
    // key events were swallowed, so the application only learns about them here.
    if (shift) {
        BSP_mouseVk(VK_LSHIFT, true);
    }
    if (ctrl) {
        BSP_mouseVk(VK_LCONTROL, true);
    }
    if (alt) {
        BSP_mouseVk(VK_LMENU, true);
    }

    BSP_mouseButton(button, true);
    BSP_mouseButton(button, false);

    if (alt) {
        BSP_mouseVk(VK_LMENU, false);
    }
    if (ctrl) {
        BSP_mouseVk(VK_LCONTROL, false);
    }
    if (shift) {
        BSP_mouseVk(VK_LSHIFT, false);
    }
}

//............................................................................
void BSP_mouseScrollV(int const units) {
    INPUT in;

    (void)memset(&in, 0, sizeof in);
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = MOUSEEVENTF_WHEEL;
    in.mi.mouseData = (DWORD)(-units * WHEEL_DELTA);
    (void)SendInput(1, &in, sizeof in);
}

//............................................................................
void BSP_mouseScrollH(int const units) {
    INPUT in;

    (void)memset(&in, 0, sizeof in);
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = MOUSEEVENTF_HWHEEL;
    in.mi.mouseData = (DWORD)(units * WHEEL_DELTA);
    (void)SendInput(1, &in, sizeof in);
}
