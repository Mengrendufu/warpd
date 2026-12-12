//============================================================================
#include <stdio.h>
#include <string.h>

#include "sst.h"
#include "sm_port.h"
#include "dbc_assert.h"

#include "bsp.h"
#include "bsp_keys.h"
#include "bsp_keys_pump.h"
#include "bsp_mouse.h"
#include "cb_draw.h"
#include "cb_mouse.h"

#include "control_broker.h"

DBC_MODULE_NAME("control_broker")

//============================================================================
// Event handed to the orthogonal machines: a signal plus a two-slot payload.
// The router decodes one key event into these; the machines react to the
// signal and never look at keys or modifiers.
typedef struct {
    SST_Signal sig;
    uint8_t a;
    uint8_t b;
} CB_MouseEvt;

// One key event decoded once: the signal to dispatch and the modifier set that
// came with it (so nobody has to walk the snapshot twice).
typedef struct {
    CB_MouseEvt ev;
    uint8_t mods;
} CB_MouseDecoded;

#define CB_NO_SIG ((SST_Signal)0U)

#define CONTROLBROKER_TICK_MS 10
#define CONTROLBROKER_TICK_TICKS (BSP_TICKS_PER_SEC / 100U)
#define CONTROLBROKER_SPEED_PX_S 300
#define CONTROLBROKER_MILLI 1000

//============================================================================
typedef struct {
    SST_Task super;
    SM_Hsm hsm_;

    SST_TimeEvt mouseTimeEvt;
    CB_Mouse mouse;

    // Orthogonal machines: the tick lifecycle and the button pairing are
    // context, not parameters, so they get their own state.
    SM_Hsm cursorHsm_;
    SM_Hsm clickerHsm_;
} ControlBroker;

// HSM declaration ===========================================================
// TOP-init
static SM_StatePtr ControlBroker_TOP_initial_(SM_Hsm * const me) SM_HSM_RETT;

// inactive
static void ControlBroker_inactive_entry_(SM_Hsm * const me) SM_HSM_RETT;
static void ControlBroker_inactive_exit_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_inactive_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_inactive = {
    (SM_StatePtr)SM_HSM_TOP,              // super
    (SM_InitHandler)NULL,    // init_
    (SM_ActionHandler)ControlBroker_inactive_entry_, // entry_
    (SM_ActionHandler)ControlBroker_inactive_exit_,  // exit_
    (SM_StateHandler)&ControlBroker_inactive_         // handler
};

// active
static SM_StatePtr ControlBroker_active_init_(SM_Hsm * const me) SM_HSM_RETT;
static void ControlBroker_active_entry_(SM_Hsm * const me) SM_HSM_RETT;
static void ControlBroker_active_exit_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_active_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_active = {
    (SM_StatePtr)SM_HSM_TOP,              // super
    (SM_InitHandler)&ControlBroker_active_init_,    // init_
    (SM_ActionHandler)&ControlBroker_active_entry_, // entry_
    (SM_ActionHandler)&ControlBroker_active_exit_,  // exit_
    (SM_StateHandler)&ControlBroker_active_         // handler
};

// active_freeMode
static SM_RetState ControlBroker_active_freeMode_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_active_freeMode = {
    (SM_StatePtr)&ControlBroker_active,              // super
    (SM_InitHandler)NULL,    // init_
    (SM_ActionHandler)NULL, // entry_
    (SM_ActionHandler)NULL,  // exit_
    (SM_StateHandler)&ControlBroker_active_freeMode_         // handler
};

// active_hint
static void ControlBroker_active_hint_entry_(SM_Hsm * const me) SM_HSM_RETT;
static void ControlBroker_active_hint_exit_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_active_hint_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_active_hint = {
    (SM_StatePtr)&ControlBroker_active,              // super
    (SM_InitHandler)NULL,    // init_
    (SM_ActionHandler)&ControlBroker_active_hint_entry_, // entry_
    (SM_ActionHandler)&ControlBroker_active_hint_exit_,  // exit_
    (SM_StateHandler)&ControlBroker_active_hint_         // handler
};

// Mouse::Cursor -- owns the tick lifecycle (idle / moving) ------------------
static SM_StatePtr ControlBroker_cursor_initial_(SM_Hsm * const me) SM_HSM_RETT;

static SM_RetState ControlBroker_cursorIdle_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_cursorIdleState = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)NULL,
    (SM_ActionHandler)NULL,
    (SM_StateHandler)&ControlBroker_cursorIdle_
};

static void ControlBroker_cursorMoving_entry_(SM_Hsm * const me) SM_HSM_RETT;
static void ControlBroker_cursorMoving_exit_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_cursorMoving_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_cursorMovingState = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)&ControlBroker_cursorMoving_entry_,
    (SM_ActionHandler)&ControlBroker_cursorMoving_exit_,
    (SM_StateHandler)&ControlBroker_cursorMoving_
};

// Mouse::Clicker -- owns button pairing and the one-shot latch states -------
static SM_StatePtr ControlBroker_clicker_initial_(SM_Hsm * const me) SM_HSM_RETT;

static SM_RetState ControlBroker_clickerIdle_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_clickerIdleState = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)NULL,
    (SM_ActionHandler)NULL,
    (SM_StateHandler)&ControlBroker_clickerIdle_
};

static void ControlBroker_clickerLeftHeld_entry_(SM_Hsm * const me) SM_HSM_RETT;
static void ControlBroker_clickerLeftHeld_exit_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_clickerLeftHeld_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_clickerLeftHeldState = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)&ControlBroker_clickerLeftHeld_entry_,
    (SM_ActionHandler)&ControlBroker_clickerLeftHeld_exit_,
    (SM_StateHandler)&ControlBroker_clickerLeftHeld_
};

static void ControlBroker_clickSemicolon_entry_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_clickSemicolon_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_clickSemicolonState = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)&ControlBroker_clickSemicolon_entry_,
    (SM_ActionHandler)NULL,
    (SM_StateHandler)&ControlBroker_clickSemicolon_
};

static void ControlBroker_clickQuote_entry_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_clickQuote_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_clickQuoteState = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)&ControlBroker_clickQuote_entry_,
    (SM_ActionHandler)NULL,
    (SM_StateHandler)&ControlBroker_clickQuote_
};

static void ControlBroker_clickPeriod_entry_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_clickPeriod_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_clickPeriodState = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)&ControlBroker_clickPeriod_entry_,
    (SM_ActionHandler)NULL,
    (SM_StateHandler)&ControlBroker_clickPeriod_
};

// helpers ===================================================================
static void ControlBroker_dispatchSig(SM_Hsm * const hsm, SST_Signal const sig) {
    SST_Evt ev = SST_EVT_INITIALIZER(sig);
    (void)SM_Hsm_dispatch_(hsm, &ev);
}

static void ControlBroker_cursorIdle(ControlBroker * const ao) {
    ControlBroker_dispatchSig(&ao->cursorHsm_, CONTROLBROKER_CURSOR_IDLE_SIG);
}

static void ControlBroker_clickerReset(ControlBroker * const ao) {
    CB_MouseEvt ev;

    ev.sig = CONTROLBROKER_CLICKER_RESET_SIG;
    ev.a = 0U;
    ev.b = 0U;
    (void)SM_Hsm_dispatch_(&ao->clickerHsm_, &ev);
}

#define CB_MOD_SHIFT 0x01U
#define CB_MOD_CTRL 0x02U
#define CB_MOD_ALT 0x04U

// Modifier set derived from the key snapshot that came with the event.
static uint8_t ControlBroker_modsOf(ControlBrokerEvt const * const evt) {
    uint8_t mods = 0U;

    for (uint8_t i = 0; i < evt->len; ++i) {
        switch ((BSP_Key)evt->keysBuff[i]) {
            case BSP_KEY_LSHIFT:
            case BSP_KEY_RSHIFT: {
                mods |= CB_MOD_SHIFT;
                break;
            }
            case BSP_KEY_LCONTROL:
            case BSP_KEY_RCONTROL: {
                mods |= CB_MOD_CTRL;
                break;
            }
            case BSP_KEY_LALT:
            case BSP_KEY_RALT: {
                mods |= CB_MOD_ALT;
                break;
            }
            default: {
                break;
            }
        }
    }

    return mods;
}

static CB_MouseTier ControlBroker_tierOf(uint8_t const mods) {
    if ((mods & CB_MOD_SHIFT) != 0U) {
        return CB_MOUSE_TIER_SUPER_SLOW;
    }
    if ((mods & CB_MOD_CTRL) != 0U) {
        return CB_MOUSE_TIER_SLOW;
    }
    if ((mods & CB_MOD_ALT) != 0U) {
        return CB_MOUSE_TIER_FAST;
    }
    return CB_MOUSE_TIER_NORMAL;
}

// Mount to BSP_KeysPump .....................................................
static bool ControlBroker_isEnterActive(uint8_t * const keysBuff) {
    if (keysBuff[0] == BSP_KEY_LCONTROL && keysBuff[1] == BSP_KEY_SPACE) {
        return true;
    }
    return false;
}

static bool ControlBroker_isQuitActive(uint8_t * const keysBuff) {
    if (keysBuff[0] == BSP_KEY_LCONTROL && keysBuff[1] == BSP_KEY_Q) {
        return true;
    }
    return false;
}

static void ControlBroker_postControlBrokerCmd(uint8_t active_quit) {
    SST_Signal sig;

    switch (active_quit) {
        case 0:
            sig = CONTROLBROKER_QUIT_ACTIVE_SIG;
            break;
        case 1:
            sig = CONTROLBROKER_ENTER_ACTIVE_SIG;
            break;
        default:
            DBC_ERROR(110);
            break;
    }

    SST_Evt * const evt = SST_NEW(SST_Evt, sig);
    SST_Task_post(AO_ControlBroker, evt);
}

static void ControlBroker_postKeyCode(uint8_t keyCode, uint8_t keyState,
                                      uint8_t len,
                                      uint8_t const * const keysSnap)
{
    SST_Signal const sig = (keyState != 0U) ? CONTROLBROKER_KEY_DOWN_SIG
                                            : CONTROLBROKER_KEY_UP_SIG;
    ControlBrokerEvt * const evt = SST_NEW(ControlBrokerEvt, sig);

    evt->code = keyCode;
    evt->len = (len < BSP_KEYS_MAX_CACHE_KEYS)
               ? len
               : BSP_KEYS_MAX_CACHE_KEYS;
    (void)memset(evt->keysBuff, 0, sizeof evt->keysBuff);
    (void)memcpy(evt->keysBuff, keysSnap, evt->len);

    SST_Task_post(AO_ControlBroker, &evt->super);
}

// Constructor ===============================================================
static ControlBroker ControlBroker_inst_;

SST_Task * const AO_ControlBroker = &ControlBroker_inst_.super;

static void ControlBroker_init(ControlBroker * const me, SST_Evt const * const ie) {
    (void)ie;
    SM_Hsm_init_(&me->hsm_, (SM_InitHandler)&ControlBroker_TOP_initial_);
    SM_Hsm_init_(&me->cursorHsm_, (SM_InitHandler)&ControlBroker_cursor_initial_);
    SM_Hsm_init_(&me->clickerHsm_, (SM_InitHandler)&ControlBroker_clicker_initial_);
}

static void ControlBroker_dispatch(ControlBroker * const me, SST_Evt const * const e) {
    SM_Hsm_dispatch_(&me->hsm_, e);
}

void ControlBroker_ctor(void) {
    SST_Task_ctor(&ControlBroker_inst_.super,
                  (SST_Handler)&ControlBroker_init,
                  (SST_Handler)&ControlBroker_dispatch);

    SST_TimeEvt_ctor(&ControlBroker_inst_.mouseTimeEvt,
                     CONTROLBROKER_TICK_SIG, AO_ControlBroker);
}

void ControlBroker_start(void) {
    static SST_Evt const *evtQSto[128U];
    SST_Task_start(AO_ControlBroker, (SST_TaskPrio)2U,
                   evtQSto, (uint16_t)ARRAY_NELEM(evtQSto),
                   (SST_Evt const *)0);

    // sink the verb
    KeysPump_Vtbl sinkVtbl = {
        &ControlBroker_isEnterActive,
        &ControlBroker_isQuitActive,
        &ControlBroker_postControlBrokerCmd,
        &ControlBroker_postKeyCode
    };
    KeysPump_mountVtbl(&sinkVtbl);

    (void)CB_Draw_start();
}

// HSM implementation ========================================================
// TOP-init
static SM_StatePtr ControlBroker_TOP_initial_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    return _SM_INIT(&ControlBroker_inactive);
}

// inactive
static void ControlBroker_inactive_entry_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    printf("ENTRY::ControlBroker_inactive\n");
}
static void ControlBroker_inactive_exit_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    printf("EXIT::ControlBroker_inactive\n");
}
static SM_RetState ControlBroker_inactive_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    (void)me;
    switch (e->sig) {
        case CONTROLBROKER_ENTER_ACTIVE_SIG: {
            return _SM_TRAN(&ControlBroker_active);
        }
        default: {
            return _SM_SUPER();
        }
    }
}

// active
static SM_StatePtr ControlBroker_active_init_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    return _SM_INIT(&ControlBroker_active_freeMode);
}
static void ControlBroker_active_entry_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, hsm_);

    CB_Mouse_reset(&ao->mouse);

    ControlBroker_clickerReset(ao); // guarantees no button is left held
    ControlBroker_cursorIdle(ao);   // guarantees the tick is not running

    printf("ENTRY::ControlBroker_active\n");
}
static void ControlBroker_active_exit_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, hsm_);

    ControlBroker_clickerReset(ao);
    ControlBroker_cursorIdle(ao);
    (void)SST_TimeEvt_disarm(&ao->mouseTimeEvt);
    printf("EXIT::ControlBroker_active\n");
}
static SM_RetState ControlBroker_active_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    (void)me;
    switch (e->sig) {
        case CONTROLBROKER_QUIT_ACTIVE_SIG: {
            return _SM_TRAN(&ControlBroker_inactive);
        }
        default: {
            return _SM_SUPER();
        }
    }
}

// Decodes one key event into the signal the machines consume. The combination
// is derived from the key snapshot carried by the event, so the machines never
// see a key code or a modifier: they only see what happened.
static CB_MouseDecoded ControlBroker_decode(
    ControlBrokerEvt const * const evt, uint8_t const pressed)
{
    CB_MouseDecoded out;
    CB_MouseEvt ev;
    BSP_Key const key = (BSP_Key)evt->code;

    ev.sig = CB_NO_SIG;
    ev.a = 0U;
    ev.b = pressed;

    out.mods = ControlBroker_modsOf(evt);

    bool const ctrl = ((out.mods & CB_MOD_CTRL) != 0U);

    switch (key) {
        case BSP_KEY_H: {
            ev.sig = CONTROLBROKER_CURSOR_AXIS_SIG;
            ev.a = CB_MOUSE_AXIS_LEFT;
            break;
        }
        case BSP_KEY_J: {
            ev.sig = CONTROLBROKER_CURSOR_AXIS_SIG;
            ev.a = CB_MOUSE_AXIS_DOWN;
            break;
        }
        case BSP_KEY_K: {
            ev.sig = CONTROLBROKER_CURSOR_AXIS_SIG;
            ev.a = CB_MOUSE_AXIS_UP;
            break;
        }
        case BSP_KEY_L: {
            ev.sig = CONTROLBROKER_CURSOR_AXIS_SIG;
            ev.a = CB_MOUSE_AXIS_RIGHT;
            break;
        }

        case BSP_KEY_E: {
            ev.sig = CONTROLBROKER_CURSOR_SCROLL_SIG;
            ev.a = CB_MOUSE_SCROLL_V;
            ev.b = ctrl ? (pressed ? 1U : 0U) : 0U;
            break;
        }
        case BSP_KEY_Y: {
            ev.sig = CONTROLBROKER_CURSOR_SCROLL_SIG;
            ev.a = CB_MOUSE_SCROLL_V;
            ev.b = ctrl ? (uint8_t)(pressed ? 0xFFU : 0U) : 0U;
            break;
        }
        case BSP_KEY_D: {
            ev.sig = CONTROLBROKER_CURSOR_SCROLL_SIG;
            ev.a = CB_MOUSE_SCROLL_V;
            ev.b = ctrl ? (pressed ? 10U : 0U) : 0U;
            break;
        }
        case BSP_KEY_U: {
            if (ctrl) {
                ev.sig = CONTROLBROKER_CURSOR_SCROLL_SIG;
                ev.a = CB_MOUSE_SCROLL_V;
                ev.b = (uint8_t)(pressed ? 0xF6U : 0U); // -10
            } else {
                ev.sig = CONTROLBROKER_CLICKER_KEY_SIG;
                ev.a = (uint8_t)key;
            }
            break;
        }
        case BSP_KEY_W: {
            ev.sig = CONTROLBROKER_CURSOR_SCROLL_SIG;
            ev.a = CB_MOUSE_SCROLL_H;
            ev.b = ctrl ? (uint8_t)(pressed ? 0xFFU : 0U) : 0U;
            break;
        }
        case BSP_KEY_R: {
            ev.sig = CONTROLBROKER_CURSOR_SCROLL_SIG;
            ev.a = CB_MOUSE_SCROLL_H;
            ev.b = ctrl ? (pressed ? 1U : 0U) : 0U;
            break;
        }

        case BSP_KEY_SEMICOLON:
        case BSP_KEY_QUOTE:
        case BSP_KEY_PERIOD:
        case BSP_KEY_I: {
            ev.sig = CONTROLBROKER_CLICKER_KEY_SIG;
            ev.a = (uint8_t)key;
            break;
        }

        default: {
            break;
        }
    }

    out.ev = ev;
    return out;
}

static void ControlBroker_routeKey(ControlBroker * const ao,
                                   ControlBrokerEvt const * const evt,
                                   uint8_t const pressed)
{
    CB_MouseDecoded const decoded = ControlBroker_decode(evt, pressed);
    CB_MouseEvt const ev = decoded.ev;

    // The tier follows the held modifiers; it is part of the cursor model.
    CB_Mouse_setTier(&ao->mouse, ControlBroker_tierOf(decoded.mods));

    if ((ev.sig == CONTROLBROKER_CURSOR_AXIS_SIG) ||
        (ev.sig == CONTROLBROKER_CURSOR_SCROLL_SIG)) {
        (void)SM_Hsm_dispatch_(&ao->cursorHsm_, &ev);
    } else if (ev.sig == CONTROLBROKER_CLICKER_KEY_SIG) {
        (void)SM_Hsm_dispatch_(&ao->clickerHsm_, &ev);
    }

    // Movement/scrolling is a condition, not an action: tell the cursor which
    // side of the boundary it is on. The machine ignores a redundant signal.
    ControlBroker_dispatchSig(
        &ao->cursorHsm_,
        (CB_Mouse_isMoving(&ao->mouse) || CB_Mouse_isScrolling(&ao->mouse))
            ? CONTROLBROKER_CURSOR_MOVING_SIG
            : CONTROLBROKER_CURSOR_IDLE_SIG);
}

// active_freeMode
static SM_RetState ControlBroker_active_freeMode_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, hsm_);

    switch (e->sig) {
        case CONTROLBROKER_TICK_SIG: {
            // The cursor machine owns the tick: it moves and scrolls.
            (void)SM_Hsm_dispatch_(&ao->cursorHsm_, e);
            return _SM_HANDLED();
        }
        case CONTROLBROKER_KEY_DOWN_SIG:
        case CONTROLBROKER_KEY_UP_SIG: {
            ControlBrokerEvt const * const evt =
                                        SST_EVT_DOWNCAST(ControlBrokerEvt, e);
            bool const pressed = (e->sig == CONTROLBROKER_KEY_DOWN_SIG);

            if (pressed && (evt->code == (uint8_t)BSP_KEY_F)) {
                return _SM_TRAN(&ControlBroker_active_hint);
            }

            ControlBroker_routeKey(ao, evt, (uint8_t)(pressed ? 1U : 0U));
            return _SM_HANDLED();
        }
        default: {
            return _SM_SUPER();
        }
    }
}

// active_hint
static void ControlBroker_active_hint_entry_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, hsm_);

    // Leaving freeMode must not leave a drag or a running tick behind.
    ControlBroker_cursorIdle(ao);
    ControlBroker_clickerReset(ao);

    (void)CB_Draw_hintEnter();
    printf("ENTRY::ControlBroker_hint\n");
}
static void ControlBroker_active_hint_exit_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;

    (void)CB_Draw_hintLeave();
    printf("EXIT::ControlBroker_hint\n");
}
static SM_RetState ControlBroker_active_hint_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    (void)me;

    switch (e->sig) {
        // The topology lives in the draw thread: forward the key and let it
        // decide what the character means.
        case CONTROLBROKER_KEY_DOWN_SIG:
        case CONTROLBROKER_KEY_UP_SIG: {
            ControlBrokerEvt const * const evt =
                                        SST_EVT_DOWNCAST(ControlBrokerEvt, e);

            if ((e->sig == CONTROLBROKER_KEY_DOWN_SIG) &&
                (evt->code == (uint8_t)BSP_KEY_ESCAPE)) {
                return _SM_TRAN(&ControlBroker_active_freeMode);
            }

            (void)CB_Draw_hintKey(evt->code,
                                  (uint8_t)((e->sig == CONTROLBROKER_KEY_DOWN_SIG)
                                                ? 1U
                                                : 0U));
            return _SM_HANDLED();
        }
        case CONTROLBROKER_HINT_DONE_SIG: {
            // The draw side already moved the cursor: only the mode is left.
            return _SM_TRAN(&ControlBroker_active_freeMode);
        }
        default: {
            return _SM_HANDLED();
        }
    }
}

// Mouse::Cursor =============================================================
static SM_StatePtr ControlBroker_cursor_initial_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    return _SM_INIT(&ControlBroker_cursorIdleState);
}

// Applying an intent is state independent: axis and scroll bits are model data.
static bool ControlBroker_cursorApply(CB_Mouse * const mouse,
                                      CB_MouseEvt const * const ev) {
    switch (ev->sig) {
        case CONTROLBROKER_CURSOR_AXIS_SIG: {
            CB_Mouse_setAxis(mouse, (CB_MouseAxis)ev->a, ev->b != 0U);
            return true;
        }
        case CONTROLBROKER_CURSOR_SCROLL_SIG: {
            CB_Mouse_setScroll(mouse, (CB_MouseScrollAxis)ev->a,
                               (int)(int8_t)ev->b, ev->b != 0U);
            return true;
        }
        default: {
            return false;
        }
    }
}

static void ControlBroker_cursorMoving_entry_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, cursorHsm_);

    // The first trigger of the episode belongs to the entrance: without it a tap
    // that ends before the next tick would do nothing at all.
    CB_Mouse_kick(&ao->mouse);
    (void)SST_TimeEvt_arm(&ao->mouseTimeEvt, CONTROLBROKER_TICK_TICKS,
                          CONTROLBROKER_TICK_TICKS);
    printf("ENTRY::mouseCursorMoving\n");
}

static void ControlBroker_cursorMoving_exit_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, cursorHsm_);

    (void)SST_TimeEvt_disarm(&ao->mouseTimeEvt);
    printf("EXIT::mouseCursorMoving\n");
}

static SM_RetState ControlBroker_cursorIdle_(SM_Hsm * const me,
                                             SST_Evt const * const e) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, cursorHsm_);

    (void)ControlBroker_cursorApply(&ao->mouse, (CB_MouseEvt const *)e);

    if (e->sig == CONTROLBROKER_CURSOR_MOVING_SIG) {
        return _SM_TRAN(&ControlBroker_cursorMovingState);
    }
    return _SM_HANDLED();
}

static SM_RetState ControlBroker_cursorMoving_(SM_Hsm * const me,
                                               SST_Evt const * const e) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, cursorHsm_);

    if (e->sig == CONTROLBROKER_TICK_SIG) {
        CB_Mouse_tick(&ao->mouse); // movement and scrolling both happen here
        return _SM_HANDLED();
    }
    if (e->sig == CONTROLBROKER_CURSOR_IDLE_SIG) {
        return _SM_TRAN(&ControlBroker_cursorIdleState);
    }

    (void)ControlBroker_cursorApply(&ao->mouse, (CB_MouseEvt const *)e);
    return _SM_HANDLED();
}

// Mouse::Clicker ============================================================
static SM_StatePtr ControlBroker_clicker_initial_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    return _SM_INIT(&ControlBroker_clickerIdleState);
}

// A latch holds while its own key is down: a repeated press lands on a state
// that does not react to it, so nothing has to filter repeats.
static SM_RetState ControlBroker_latch_(SM_Hsm * const me,
                                        SST_Evt const * const e,
                                        uint8_t const code,
                                        SM_StatePtr const idle) SM_HSM_RETT {
    CB_MouseEvt const * const ev = (CB_MouseEvt const *)e;

    if (ev->sig == CONTROLBROKER_CLICKER_RESET_SIG) {
        return _SM_TRAN(idle);
    }
    if ((ev->sig == CONTROLBROKER_CLICKER_KEY_SIG) && (ev->a == code) &&
        (ev->b == 0U)) {
        return _SM_TRAN(idle);
    }
    (void)me;
    return _SM_HANDLED();
}

static SM_RetState ControlBroker_clickerIdle_(SM_Hsm * const me,
                                              SST_Evt const * const e) SM_HSM_RETT {
    CB_MouseEvt const * const ev = (CB_MouseEvt const *)e;

    (void)me;

    if ((ev->sig != CONTROLBROKER_CLICKER_KEY_SIG) || (ev->b == 0U)) {
        return _SM_HANDLED();
    }

    switch (ev->a) {
        case BSP_KEY_SEMICOLON: {
            return _SM_TRAN(&ControlBroker_clickSemicolonState);
        }
        case BSP_KEY_QUOTE: {
            return _SM_TRAN(&ControlBroker_clickQuoteState);
        }
        case BSP_KEY_PERIOD: {
            return _SM_TRAN(&ControlBroker_clickPeriodState);
        }
        case BSP_KEY_I: {
            return _SM_TRAN(&ControlBroker_clickerLeftHeldState);
        }
        default: {
            return _SM_HANDLED();
        }
    }
}

static void ControlBroker_clickerLeftHeld_entry_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, clickerHsm_);

    printf("ENTRY::mouseClickerLeftHeld\n");
    CB_Mouse_button(&ao->mouse, CB_MOUSE_BTN_LEFT, true);
}

static void ControlBroker_clickerLeftHeld_exit_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, clickerHsm_);

    CB_Mouse_button(&ao->mouse, CB_MOUSE_BTN_LEFT, false);
    printf("EXIT::mouseClickerLeftHeld\n");
}

static SM_RetState ControlBroker_clickerLeftHeld_(SM_Hsm * const me,
                                                  SST_Evt const * const e) SM_HSM_RETT {
    CB_MouseEvt const * const ev = (CB_MouseEvt const *)e;

    (void)me;

    if (ev->sig == CONTROLBROKER_CLICKER_RESET_SIG) {
        return _SM_TRAN(&ControlBroker_clickerIdleState);
    }

    if ((ev->sig == CONTROLBROKER_CLICKER_KEY_SIG) && (ev->b != 0U)) {
        switch (ev->a) {
            // The quit action outranks the hold: leaving leftHeld releases the
            // button (its exit action), then the click-and-quit runs.
            case BSP_KEY_PERIOD: {
                return _SM_TRAN(&ControlBroker_clickPeriodState);
            }
            case BSP_KEY_U: {
                return _SM_TRAN(&ControlBroker_clickerIdleState);
            }
            default: {
                break;
            }
        }
    }

    return _SM_HANDLED();
}

static void ControlBroker_clickSemicolon_entry_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, clickerHsm_);

    printf("ENTRY::mouseClickSemicolon\n");
    CB_Mouse_click(&ao->mouse, CB_MOUSE_BTN_LEFT);
}

static SM_RetState ControlBroker_clickSemicolon_(SM_Hsm * const me,
                                                 SST_Evt const * const e) SM_HSM_RETT {
    return ControlBroker_latch_(me, e, BSP_KEY_SEMICOLON,
                                &ControlBroker_clickerIdleState);
}

static void ControlBroker_clickQuote_entry_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, clickerHsm_);

    printf("ENTRY::mouseClickQuote\n");
    CB_Mouse_click(&ao->mouse, CB_MOUSE_BTN_RIGHT);
}

static SM_RetState ControlBroker_clickQuote_(SM_Hsm * const me,
                                             SST_Evt const * const e) SM_HSM_RETT {
    return ControlBroker_latch_(me, e, BSP_KEY_QUOTE,
                                &ControlBroker_clickerIdleState);
}

static void ControlBroker_clickPeriod_entry_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, clickerHsm_);

    printf("ENTRY::mouseClickPeriod\n");
    CB_Mouse_click(&ao->mouse, CB_MOUSE_BTN_LEFT);
    KeysPump_requestQuit();
}

static SM_RetState ControlBroker_clickPeriod_(SM_Hsm * const me,
                                              SST_Evt const * const e) SM_HSM_RETT {
    return ControlBroker_latch_(me, e, BSP_KEY_PERIOD,
                                &ControlBroker_clickerIdleState);
}
