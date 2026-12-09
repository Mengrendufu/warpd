//============================================================================
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>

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
    KEYS_MODIFIER_ALT_DOWN_SIG,
    KEYS_MODIFIER_ALT_UP_SIG,

    KEYS_NOT_MODIFIER_DOWN_SIG,
    KEYS_NOT_MODIFIER_UP_SIG,
    KEYS_NOT_MODIFIER_ALT_DOWN_SIG,
    KEYS_NOT_MODIFIER_ALT_UP_SIG,

    KEYSPUMP_MAX_SIGNALS
};

typedef struct {
    uint8_t sig;
    uint8_t code;
} KeysPump_KeyEvt;

// HSM declaration ===========================================================
// TOP-INIT
static SM_StatePtr KeysPump_TOP_initial_(SM_Hsm * const me) SM_HSM_RETT;

// spy
static SM_RetState KeysPump_spy_(SM_Hsm * const me, KeysPump_KeyEvt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM KeysPump_spy = {
    (SM_StatePtr)SM_HSM_TOP,              // super
    (SM_InitHandler)NULL,    // init_
    (SM_ActionHandler)NULL, // entry_
    (SM_ActionHandler)NULL,  // exit_
    (SM_StateHandler)&KeysPump_spy_         // handler
};

// preProxy
static SM_RetState KeysPump_preProxy_(SM_Hsm * const me, KeysPump_KeyEvt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM KeysPump_preProxy = {
    (SM_StatePtr)&KeysPump_spy,              // super
    (SM_InitHandler)NULL,    // init_
    (SM_ActionHandler)NULL, // entry_
    (SM_ActionHandler)NULL,  // exit_
    (SM_StateHandler)&KeysPump_preProxy_         // handler
};

// helpers ===================================================================
static bool KeyPump_checkIsOnSpy(KeysPump * const me) {
    return (me->isOnSpy == true);
}

// IPub ======================================================================
int16_t KeysPump_KeysCache_find(KeysPump_KeysCache const * const me,
                                uint8_t targetVk)
{
    DBC_REQUIRE(130, me != (KeysPump_KeysCache *)0 &&
                     me->curCursor <= BSP_KEYSPUMP_MAX_CACHE_KEYS);

    for (uint8_t i = 0; i < me->curCursor; ++i) {
        if (me->keysBuff[i] == targetVk) {
            return i;
        }
    }

    return -1;
}

bool KeysPump_KeysCache_tryRelease(KeysPump_KeysCache * const me,
                                   uint8_t targetVk)
{
    DBC_REQUIRE(140, me != (KeysPump_KeysCache *)0 &&
                     me->curCursor <= BSP_KEYSPUMP_MAX_CACHE_KEYS);

    int16_t const targetIdx = KeysPump_KeysCache_find(me, targetVk);
    if (targetIdx < 0) {
        return false;
    }

    for (uint8_t i = (uint8_t)targetIdx; i + 1 < me->curCursor; ++i) {
        me->keysBuff[i] = me->keysBuff[i + 1U];
    }
    --me->curCursor;
    me->keysBuff[me->curCursor] = (uint8_t)BSP_KEY_NONE;

    return true;
}

void KeysPump_KeysCache_append(KeysPump_KeysCache * const me,
                               uint8_t targetVk)
{
    DBC_REQUIRE(160, me != (KeysPump_KeysCache *)0);

    if (KeysPump_KeysCache_find(me, targetVk) >= 0) {
        return;
    }

    if (me->curCursor < BSP_KEYSPUMP_MAX_CACHE_KEYS) {
        me->keysBuff[me->curCursor] = targetVk;
        ++me->curCursor;
    }
}

// constructor ===============================================================
static KeysPump KeysPump_inst_;

void KeysPump_mountVtbl(KeysPump_Vtbl * const vtbl) {
    DBC_REQUIRE(100, vtbl != (KeysPump_Vtbl *)0);
    KeysPump_inst_.vtbl = *vtbl;
}

static void KeysPump_init(KeysPump * const me, KeysPump_KeyEvt const * const ie) {
    (void)ie;
    SM_Hsm_init_(&me->hsm_, (SM_InitHandler)&KeysPump_TOP_initial_);
}

static void KeysPump_dispatch(KeysPump * const me, KeysPump_KeyEvt const * const e) {
    // TRACE-DBG -------------------------------------------------------------
    static char const * const KeysPump_sigName_[KEYSPUMP_MAX_SIGNALS] = {
        "KEYS_MODIFIER_DOWN_SIG",
        "KEYS_MODIFIER_UP_SIG",
        "KEYS_MODIFIER_ALT_DOWN_SIG",
        "KEYS_MODIFIER_ALT_UP_SIG",
        "KEYS_NOT_MODIFIER_DOWN_SIG",
        "KEYS_NOT_MODIFIER_UP_SIG",
        "KEYS_NOT_MODIFIER_ALT_DOWN_SIG",
        "KEYS_NOT_MODIFIER_ALT_UP_SIG"
    };

    (void)printf("keyevt %s code=%u\n",
                 KeysPump_sigName_[e->sig], (unsigned int)e->code);

    SM_Hsm_dispatch_(&me->hsm_, e);
}

static void KeysPump_preFillSnap(KeysPump * const me) {
    for (unsigned int vk = 1U; vk < 256U; ++vk) {
        if ((GetAsyncKeyState((int)vk) & 0x8000) == 0) {
            continue;
        }
        BSP_Key const key = BSP_keyFromNative(vk);
        if (key != BSP_KEY_NONE) {
            KeysPump_KeysCache_append(&me->keysCache, (uint8_t)key);
        }
    }
}

void KeysPump_ctor(KeysPump * const me) {
    me->init = (VC_Handler)&KeysPump_init;
    me->dispatch = (VC_Handler)&KeysPump_dispatch;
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

    BSP_Key key = BSP_keyFromNative(kb->vkCode); // normalize
    if (key == BSP_KEY_NONE) {
        return CallNextHookEx(NULL, nCode, wParam, lParam);
    }

    bool hasAlt;
    bool isPressed;
    switch (wParam) {
        case WM_KEYDOWN:
            isPressed = true;
            hasAlt = false;
            break;

        case WM_KEYUP:
            isPressed = false;
            hasAlt = false;
            break;

        case WM_SYSKEYDOWN:
            isPressed = true;
            hasAlt = true;
            break;

        case WM_SYSKEYUP:
            isPressed = false;
            hasAlt = true;
            break;

        default:
            return CallNextHookEx(NULL, nCode, wParam, lParam);
    }

    bool isModifier = BSP_keyIsModifier(key);

    // evt ctor ...
    KeysPump_KeyEvt keyEvt;

    if (isModifier) {
        if (hasAlt) {
            keyEvt.sig = isPressed ? KEYS_MODIFIER_ALT_DOWN_SIG : KEYS_MODIFIER_ALT_UP_SIG;
        } else {
            keyEvt.sig = isPressed ? KEYS_MODIFIER_DOWN_SIG : KEYS_MODIFIER_UP_SIG;
        }
    } else {
        if (hasAlt) {
            keyEvt.sig = isPressed ? KEYS_NOT_MODIFIER_ALT_DOWN_SIG : KEYS_NOT_MODIFIER_ALT_UP_SIG;
        } else {
            keyEvt.sig = isPressed ? KEYS_NOT_MODIFIER_DOWN_SIG : KEYS_NOT_MODIFIER_UP_SIG;
        }
    }
    keyEvt.code = (uint8_t)key;

    (*KeysPump_inst_.dispatch)(&KeysPump_inst_, &keyEvt);

    return KeyPump_checkIsOnSpy(&KeysPump_inst_)
           ? CallNextHookEx(NULL, nCode, wParam, lParam)
           : 1;
}

//............................................................................
static DWORD WINAPI pump_thread_(void *arg) {
    MSG msg;

    KeysPump * const pKeysPump = (KeysPump * const)arg;

    KeysPump_ctor(pKeysPump);

    (*pKeysPump->init)(pKeysPump, (void *)0);

    DBC_ASSERT(700, SetWindowsHookExW(WH_KEYBOARD_LL, &WindowHook_keyboard_,
                                      GetModuleHandleW(NULL), 0U) != NULL);

    KeysPump_preFillSnap(pKeysPump);

    while (GetMessageW(&msg, NULL, 0U, 0U) > 0) {
        (void)TranslateMessage(&msg);
        (void)DispatchMessageW(&msg);
    }
    return 0U;
}

//............................................................................
void KeysPump_start(void) {
    HANDLE thread;

    thread = CreateThread(NULL, 0, &pump_thread_, &KeysPump_inst_, 0, NULL);
    DBC_ASSERT(710, thread != NULL);

    DBC_ALLEGE(720, CloseHandle(thread) != 0);
}

// HSM implementation ========================================================
// TOP-INIT
static SM_StatePtr KeysPump_TOP_initial_(SM_Hsm * const me) SM_HSM_RETT {
    KeysPump * const ao = container_of(me, KeysPump, hsm_);

    ao->isOnSpy = true;
    ao->keysCache.curCursor = 0U;
    (void)memset(&ao->keysCache, 0, sizeof(ao->keysCache));

    return _SM_INIT(&KeysPump_spy);
}

// spy
static SM_RetState KeysPump_spy_(SM_Hsm * const me, KeysPump_KeyEvt const * const e) SM_HSM_RETT {
    KeysPump * const ao = container_of(me, KeysPump, hsm_);
    switch (e->sig) {
        case KEYS_MODIFIER_DOWN_SIG: {
            if (ao->keysCache.curCursor == 0) {
                // first key sample
                if (BSP_keyFromNative(e->code) == BSP_KEY_LCONTROL) {
                    // left control
                }
            }
            return _SM_HANDLED();
        }
        case KEYS_NOT_MODIFIER_ALT_UP_SIG:
        case KEYS_NOT_MODIFIER_UP_SIG:
        case KEYS_MODIFIER_ALT_UP_SIG:
        case KEYS_MODIFIER_UP_SIG: {
            return _SM_HANDLED();
        }
        default: {
            return _SM_SUPER();
        }
    }
}

// preProxy
static SM_RetState KeysPump_preProxy_(SM_Hsm * const me, KeysPump_KeyEvt const * const e) SM_HSM_RETT {
    (void)me;
    switch (e->sig) {
        case KEYS_MODIFIER_DOWN_SIG:
        case KEYS_MODIFIER_ALT_DOWN_SIG: {
            return _SM_HANDLED();
        }
        default: {
            return _SM_SUPER();
        }
    }
}
