//============================================================================
#include <windows.h>

#include "sm_port.h"
#include "sst.h"
#include "dbc_assert.h"
#include "bsp_keys.h"
#include "bsp_keys_pump.h"

DBC_MODULE_NAME("bsp_keys_pump")

//============================================================================
enum KeysPump_Signals {
    KEYS_MODIFIER_DOWN_SIG,
    KEYS_MODIFIER_UP_SIG,

    KEYS_NOT_MODIFIER_DOWN_SIG,
    KEYS_NOT_MODIFIER_UP_SIG,

    KEYSPUMP_MAX_SIGNALS
};

typedef struct {
    uint8_t sig;
    uint8_t code;
} KeysPump_KeyEvt;

//============================================================================
static SM_StatePtr KeysPump_TOP_initial_(SM_Hsm * const me) SM_HSM_RETT;

static void KeysPump_spy_entry_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState KeysPump_spy_(SM_Hsm * const me, KeysPump_KeyEvt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM KeysPump_spy = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)&KeysPump_spy_entry_,
    (SM_ActionHandler)NULL,
    (SM_StateHandler)&KeysPump_spy_
};

static void KeysPump_proxy_entry_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState KeysPump_proxy_(SM_Hsm * const me, KeysPump_KeyEvt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM KeysPump_proxy = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)&KeysPump_proxy_entry_,
    (SM_ActionHandler)NULL,
    (SM_StateHandler)&KeysPump_proxy_
};

// helpers ===================================================================
static bool KeyPump_checkIsOnSpy(KeysPump * const me) {
    return (me->isOnSpy == true);
}

// constructor ===============================================================
static KeysPump KeysPump_inst_;

void KeysPump_mountModeKeys(KeysPump_Vtbl_ModeKeys *modeKeys) {
    KeysPump_inst_.modeKeys = *modeKeys;
}

static void KeysPump_init(KeysPump * const me, KeysPump_KeyEvt const * const ie) {
    (void)ie;
    SM_Hsm_init_(&me->hsm_, (SM_InitHandler)&KeysPump_TOP_initial_);
}

static void KeysPump_dispatch(KeysPump * const me, KeysPump_KeyEvt const * const e) {
    SM_Hsm_dispatch_(&me->hsm_, e);
}

void KeysPump_ctor(KeysPump * const me) {
    me->init = (VC_Handler)&KeysPump_init;
    me->dispatch = (VC_Handler)&KeysPump_dispatch;

    me->isOnSpy = true;

    me->keysCache.curCursor = 0U;
    (void)memset(&me->keysCache, 0, sizeof(me->keysCache));
}

// pump thread ===============================================================
static LRESULT CALLBACK WindowHook_keyboard_(int nCode,
                                             WPARAM wParam, LPARAM lParam)
{
    if (nCode < 0) {
        return CallNextHookEx(NULL, nCode, wParam, lParam);
    }

    KBDLLHOOKSTRUCT const * const kb = (KBDLLHOOKSTRUCT const *)lParam;
    // not from keyboard
    if ((kb->flags & (LLKHF_INJECTED | LLKHF_LOWER_IL_INJECTED)) != 0U) {
        return CallNextHookEx(NULL, nCode, wParam, lParam);
    }

    // evt ctor
    KeysPump_KeyEvt keyEvt;
    BSP_Key key;
    bool isPressed;

    switch (wParam) {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            isPressed = true;
            break;

        case WM_KEYUP:
        case WM_SYSKEYUP:
            isPressed = false;
            break;

        default:
            return CallNextHookEx(NULL, nCode, wParam, lParam);
    }

    key = BSP_keyFromNative(kb->vkCode);
    if (key == BSP_KEY_NONE) {
        return CallNextHookEx(NULL, nCode, wParam, lParam);
    }

    keyEvt.sig = BSP_keyIsModifier(key)
               ? (isPressed ? KEYS_MODIFIER_DOWN_SIG : KEYS_MODIFIER_UP_SIG)
               : (isPressed ? KEYS_NOT_MODIFIER_DOWN_SIG : KEYS_NOT_MODIFIER_UP_SIG);
    keyEvt.code = (uint8_t)key;

    (*KeysPump_inst_.dispatch)(&KeysPump_inst_, &keyEvt);

    return KeysPump_inst_.isOnSpy
           ? CallNextHookEx(NULL, nCode, wParam, lParam)
           : 1;
}

//............................................................................
static DWORD WINAPI pump_thread_(void *arg) {
    MSG msg;

    KeysPump * const pKeysPump = (KeysPump * const)arg;

    KeysPump_ctor(pKeysPump);

    (*pKeysPump->init)(&pKeysPump->hsm_, (void *)0);

    DBC_ASSERT(700, SetWindowsHookExW(WH_KEYBOARD_LL, &WindowHook_keyboard_,
                                      GetModuleHandleW(NULL), 0U) != NULL);

    while (GetMessageW(&msg, NULL, 0U, 0U) > 0) {
        (void)TranslateMessage(&msg);
        (void)DispatchMessageW(&msg);
    }
    return 0U;
}

//............................................................................
void KeysPump_start(void) {
    HANDLE thread;

    thread = CreateThread(NULL, 0, &pump_thread_,
                          &KeysPump_inst_, 0, NULL);
    DBC_ASSERT(710, thread != NULL);

    DBC_ALLEGE(720, CloseHandle(thread) != 0);
}

// HSM implementation ========================================================
static SM_StatePtr KeysPump_TOP_initial_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    return _SM_INIT(&KeysPump_spy);
}

static void KeysPump_spy_entry_(SM_Hsm * const me) SM_HSM_RETT {
    KeysPump * const pump = container_of(me, KeysPump, hsm_);
    pump->isOnSpy = true;
}

static SM_RetState KeysPump_spy_(SM_Hsm * const me,
                                 KeysPump_KeyEvt const * const e) SM_HSM_RETT {
    (void)me;
    (void)e;
    return _SM_SUPER();
}

static void KeysPump_proxy_entry_(SM_Hsm * const me) SM_HSM_RETT {
    KeysPump * const pump = container_of(me, KeysPump, hsm_);
    pump->isOnSpy = false;
}

static SM_RetState KeysPump_proxy_(SM_Hsm * const me,
                                   KeysPump_KeyEvt const * const e) SM_HSM_RETT {
    (void)me;
    (void)e;
    return _SM_SUPER();
}
