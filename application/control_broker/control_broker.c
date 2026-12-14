//============================================================================
#include <string.h>

#include "sst.h"
#include "sm_port.h"
#include "dbc_assert.h"

#include "bsp.h"
#include "bsp_keys.h"
#include "bsp_keys_pump.h"
#include "bsp_mouse.h"
#include "draw.h"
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
// Mouse::Cursor -- the motion machine. It owns the model it integrates; the
// tick stays with the broker, because the tick is posted into the broker's own
// queue. Both are one object, so container_of is enough to reach it.
typedef struct {
    SM_Hsm hsm_;
    CB_Mouse mouse;
} CB_Cursor;

// u doubles as the drag release and, with ctrl, as scroll-up. The owner is
// decided when the key goes down and kept until it comes up, so a press and its
// release always reach the same machine.
typedef enum {
    CB_U_UP = 0,
    CB_U_CLICKER,
    CB_U_SCROLL
} CB_UOwner;

// Mouse::Clicker -- the pairing machine. Besides its state it keeps the modifier
// set of the key that started the click: an entry action cannot see the event,
// so the router leaves that context here before it dispatches. uOwner is the
// routing verdict for u, not part of the button model.
typedef struct {
    SM_Hsm hsm_;
    uint8_t mods;
    uint8_t uOwner;
    uint8_t iHeld; // i is down while leftHeld, so its repeat cannot toggle
} CB_Clicker;

//============================================================================
typedef struct {
    SST_Task super;
    SM_Hsm hsm_;

    SST_TimeEvt mouseTimeEvt;

    CB_Cursor cursor;
    CB_Clicker clicker;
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

static void ControlBroker_clickBack_entry_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_clickBack_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_clickBackState = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)&ControlBroker_clickBack_entry_,
    (SM_ActionHandler)NULL,
    (SM_StateHandler)&ControlBroker_clickBack_
};

static void ControlBroker_clickForward_entry_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_clickForward_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_clickForwardState = {
    (SM_StatePtr)SM_HSM_TOP,
    (SM_InitHandler)NULL,
    (SM_ActionHandler)&ControlBroker_clickForward_entry_,
    (SM_ActionHandler)NULL,
    (SM_StateHandler)&ControlBroker_clickForward_
};

// helpers ===================================================================
// Synchronous dispatch inside this AO: the broker feeds its own regions itself,
// the queue is only touched at the AO boundary. The event is a full CB_MouseEvt,
// never a bare SST_Evt, because the region handlers downcast to it.
static void ControlBroker_dispatchSig(SM_Hsm * const hsm, SST_Signal const sig) {
    CB_MouseEvt ev;

    ev.sig = sig;
    ev.a = 0U;
    ev.b = 0U;
    (void)SM_Hsm_dispatch_(hsm, &ev);
}

static void CB_Cursor_idle(CB_Cursor * const me) {
    ControlBroker_dispatchSig(&me->hsm_, CONTROLBROKER_CURSOR_IDLE_SIG);
}

static void CB_Clicker_reset(CB_Clicker * const me) {
    me->uOwner = (uint8_t)CB_U_UP;
    me->iHeld = 0U;
    ControlBroker_dispatchSig(&me->hsm_, CONTROLBROKER_CLICKER_RESET_SIG);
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
    } else if ((mods & CB_MOD_CTRL) != 0U) {
        return CB_MOUSE_TIER_SLOW;
    } else if ((mods & CB_MOD_ALT) != 0U) {
        return CB_MOUSE_TIER_FAST;
    } else {
        return CB_MOUSE_TIER_NORMAL;
    }
}

// u is the drag release and, with ctrl, scroll-up. The verdict is taken once,
// when the key goes down, and kept until it comes up: a press and its release
// (and any repeat) must reach the same machine, or a scroll can outlive its
// key. ctrl selects the scroll reading; alt and shift only set the cursor tier
// and leave the release alone.
static bool CB_Clicker_ownsU(CB_Clicker * const me, uint8_t const mods,
                             bool const pressed) {
    if (pressed) {
        if (me->uOwner == (uint8_t)CB_U_UP) {
            bool const ctrl = (mods & CB_MOD_CTRL) != 0U;
            bool const held = (me->hsm_.curr
                               == &ControlBroker_clickerLeftHeldState);

            me->uOwner = (ctrl || !held) ? (uint8_t)CB_U_SCROLL
                                         : (uint8_t)CB_U_CLICKER;
        }
        return me->uOwner == (uint8_t)CB_U_CLICKER;
    } else {
        bool const owns = (me->uOwner == (uint8_t)CB_U_CLICKER);

        me->uOwner = (uint8_t)CB_U_UP;
        return owns;
    }
}

// Mount to BSP_KeysPump .....................................................
// A lone ctrl press is the toggle trigger in both directions.
static bool ControlBroker_isEnterActive(uint8_t * const keysBuff) {
    if (keysBuff[0] == BSP_KEY_LCONTROL && keysBuff[1] == BSP_KEY_NONE) {
        return true;
    }
    return false;
}

static bool ControlBroker_isQuitActive(uint8_t * const keysBuff) {
    if (keysBuff[0] == BSP_KEY_LCONTROL && keysBuff[1] == BSP_KEY_NONE) {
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
    SM_Hsm_init_(&me->cursor.hsm_, (SM_InitHandler)&ControlBroker_cursor_initial_);
    SM_Hsm_init_(&me->clicker.hsm_, (SM_InitHandler)&ControlBroker_clicker_initial_);
}

static void ControlBroker_dispatch(ControlBroker * const me, SST_Evt const * const e) {
    SM_Hsm_dispatch_(&me->hsm_, e);
}

// The draw thread reports a finished selection from itself: it only rings the
// sink, and the broker turns that into an event on its own queue.
static void ControlBroker_drawHintDone(void) {
    SST_Task_post(AO_ControlBroker,
                  SST_NEW(SST_Evt, CONTROLBROKER_HINT_DONE_SIG));
}

void ControlBroker_ctor(void) {
    SST_Task_ctor(&ControlBroker_inst_.super,
                  (SST_Handler)&ControlBroker_init,
                  (SST_Handler)&ControlBroker_dispatch);

    SST_TimeEvt_ctor(&ControlBroker_inst_.mouseTimeEvt,
                     CONTROLBROKER_TICK_SIG, AO_ControlBroker);

    // sink the verb
    Draw_Vtbl drawSinkVtbl = {
        &ControlBroker_drawHintDone
    };
    Draw_mountVtbl(&drawSinkVtbl);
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
}
static void ControlBroker_inactive_exit_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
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

    CB_Mouse_reset(&ao->cursor.mouse);

    CB_Clicker_reset(&ao->clicker); // guarantees no button is left held
    CB_Cursor_idle(&ao->cursor);    // guarantees the tick is not running

    (void)Draw_proxyOn();
}
static void ControlBroker_active_exit_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, hsm_);

    CB_Clicker_reset(&ao->clicker);
    CB_Cursor_idle(&ao->cursor);
    (void)SST_TimeEvt_disarm(&ao->mouseTimeEvt);

    (void)Draw_proxyOff();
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
    ControlBrokerEvt const * const evt, uint8_t const pressed,
    uint8_t const mods, bool const uToClicker)
{
    CB_MouseDecoded out;
    CB_MouseEvt ev;
    BSP_Key const key = (BSP_Key)evt->code;

    ev.sig = CB_NO_SIG;
    ev.a = 0U;
    ev.b = pressed;

    out.mods = mods;

    bool const ctrl = ((mods & CB_MOD_CTRL) != 0U);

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
        // u is the drag release while it is held; the owner for this press was
        // decided before decode. ctrl keeps it on the scroll side.
        case BSP_KEY_U: {
            if (uToClicker) {
                ev.sig = CONTROLBROKER_CLICKER_KEY_SIG;
                ev.a = (uint8_t)key;
            } else {
                ev.sig = CONTROLBROKER_CURSOR_SCROLL_SIG;
                ev.a = CB_MOUSE_SCROLL_V;
                ev.b = ctrl ? (uint8_t)(pressed ? 0xF6U : 0U) : 0U; // -10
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

        // The drag pair is plain: i toggles the button hold, o releases it, no
        // matter which modifiers are held. u releases too unless ctrl turns it
        // into scroll (see its own case above).
        case BSP_KEY_I:
        case BSP_KEY_O: {
            ev.sig = CONTROLBROKER_CLICKER_KEY_SIG;
            ev.a = (uint8_t)key;
            break;
        }

        // The one-shot clicks below do carry the modifiers into the injected
        // press/release pair (see CB_Mouse_click).
        case BSP_KEY_SEMICOLON:
        case BSP_KEY_QUOTE:
        case BSP_KEY_PERIOD:
        case BSP_KEY_BRACKET_LEFT:
        case BSP_KEY_BRACKET_RIGHT: {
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
    uint8_t const mods = ControlBroker_modsOf(evt);
    bool const uToClicker = (evt->code == (uint8_t)BSP_KEY_U)
                            ? CB_Clicker_ownsU(&ao->clicker, mods,
                                               pressed != 0U)
                            : false;
    CB_MouseDecoded const decoded = ControlBroker_decode(evt, pressed, mods,
                                                         uToClicker);
    CB_MouseEvt const ev = decoded.ev;

    // The tier follows the held modifiers; it is part of the cursor model.
    CB_Mouse_setTier(&ao->cursor.mouse, ControlBroker_tierOf(decoded.mods));

    switch (ev.sig) {
        case CONTROLBROKER_CURSOR_AXIS_SIG:
        case CONTROLBROKER_CURSOR_SCROLL_SIG: {
            (void)SM_Hsm_dispatch_(&ao->cursor.hsm_, &ev);
            return;
        }
        case CONTROLBROKER_CLICKER_KEY_SIG: {
            ao->clicker.mods = decoded.mods;
            (void)SM_Hsm_dispatch_(&ao->clicker.hsm_, &ev);
            return;
        }
        default: {
            // No machine owns this key: there is nothing to hand over.
            return;
        }
    }
}

// active_freeMode
static SM_RetState ControlBroker_active_freeMode_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, hsm_);

    switch (e->sig) {
        case CONTROLBROKER_TICK_SIG: {
            // The cursor machine owns the tick: it moves and scrolls.
            (void)SM_Hsm_dispatch_(&ao->cursor.hsm_, e);
            return _SM_HANDLED();
        }
        case CONTROLBROKER_KEY_DOWN_SIG:
        case CONTROLBROKER_KEY_UP_SIG: {
            ControlBrokerEvt const * const evt =
                                        SST_EVT_DOWNCAST(ControlBrokerEvt, e);
            bool const pressed = (e->sig == CONTROLBROKER_KEY_DOWN_SIG);

            if (pressed && (evt->code == (uint8_t)BSP_KEY_F)) {
                return _SM_TRAN(&ControlBroker_active_hint);
            } else {
                ControlBroker_routeKey(ao, evt, (uint8_t)(pressed ? 1U : 0U));
                return _SM_HANDLED();
            }
        }
        default: {
            return _SM_SUPER();
        }
    }
}

// active_hint
static void ControlBroker_active_hint_entry_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, hsm_);

    // Hint forwards every key to the draw side, so a u press/release cannot be
    // paired from here; forget the verdict rather than replay a stale one.
    ao->clicker.uOwner = (uint8_t)CB_U_UP;

    // Stop the cursor, but leave the clicker alone: a held button is exactly a
    // drag in progress, and the jump this mode performs is what extends it.
    CB_Cursor_idle(&ao->cursor);

    (void)Draw_hintEnter();
}
static void ControlBroker_active_hint_exit_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;

    (void)Draw_hintLeave();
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
            } else {
                (void)Draw_hintKey(evt->code,
                                      (uint8_t)((e->sig == CONTROLBROKER_KEY_DOWN_SIG)
                                                    ? 1U
                                                    : 0U));
                return _SM_HANDLED();
            }
        }
        case CONTROLBROKER_HINT_DONE_SIG: {
            // The draw side already moved the cursor: only the mode is left.
            return _SM_TRAN(&ControlBroker_active_freeMode);
        }
        default: {
            return _SM_SUPER();
        }
    }
}

static void ControlBroker_clickBack_entry_(SM_Hsm * const me) SM_HSM_RETT {
    CB_Clicker * const ck = container_of(me, CB_Clicker, hsm_);

    CB_Mouse_click(CB_MOUSE_BTN_BACK, ck->mods);
}
static SM_RetState ControlBroker_clickBack_(SM_Hsm * const me,
                                            SST_Evt const * const e) SM_HSM_RETT {
    (void)me;

    switch (e->sig) {
        case CONTROLBROKER_CLICKER_RESET_SIG: {
            return _SM_TRAN(&ControlBroker_clickerIdleState);
        }
        case CONTROLBROKER_CLICKER_KEY_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            if ((ev->a == (uint8_t)BSP_KEY_BRACKET_LEFT) && (ev->b == 0U)) {
                return _SM_TRAN(&ControlBroker_clickerIdleState);
            } else {
                return _SM_HANDLED();
            }
        }
        default: {
            return _SM_SUPER();
        }
    }
}

static void ControlBroker_clickForward_entry_(SM_Hsm * const me) SM_HSM_RETT {
    CB_Clicker * const ck = container_of(me, CB_Clicker, hsm_);

    CB_Mouse_click(CB_MOUSE_BTN_FORWARD, ck->mods);
}
static SM_RetState ControlBroker_clickForward_(SM_Hsm * const me,
                                               SST_Evt const * const e) SM_HSM_RETT {
    (void)me;

    switch (e->sig) {
        case CONTROLBROKER_CLICKER_RESET_SIG: {
            return _SM_TRAN(&ControlBroker_clickerIdleState);
        }
        case CONTROLBROKER_CLICKER_KEY_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            if ((ev->a == (uint8_t)BSP_KEY_BRACKET_RIGHT) && (ev->b == 0U)) {
                return _SM_TRAN(&ControlBroker_clickerIdleState);
            } else {
                return _SM_HANDLED();
            }
        }
        default: {
            return _SM_SUPER();
        }
    }
}

// Mouse::Cursor =============================================================
static SM_StatePtr ControlBroker_cursor_initial_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    return _SM_INIT(&ControlBroker_cursorIdleState);
}

static void ControlBroker_cursorMoving_entry_(SM_Hsm * const me) SM_HSM_RETT {
    CB_Cursor * const cur = container_of(me, CB_Cursor, hsm_);
    ControlBroker * const ao = container_of(cur, ControlBroker, cursor);

    // The first trigger of the episode belongs to the entrance: without it a tap
    // that ends before the next tick would do nothing at all.
    CB_Mouse_kick(&cur->mouse);
    (void)SST_TimeEvt_arm(&ao->mouseTimeEvt, CONTROLBROKER_TICK_TICKS,
                          CONTROLBROKER_TICK_TICKS);
}

static void ControlBroker_cursorMoving_exit_(SM_Hsm * const me) SM_HSM_RETT {
    CB_Cursor * const cur = container_of(me, CB_Cursor, hsm_);
    ControlBroker * const ao = container_of(cur, ControlBroker, cursor);

    (void)SST_TimeEvt_disarm(&ao->mouseTimeEvt);

    // Leaving the episode means no key is in effect any more. Without this the
    // model keeps an axis that was still held when the mode changed -- hint
    // forwards every key to the draw side, so the release never reaches this
    // machine -- and the next key press would restart motion in a direction
    // nobody is holding.
    CB_Mouse_reset(&cur->mouse);

}

static SM_RetState ControlBroker_cursorIdle_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    CB_Cursor * const cur = container_of(me, CB_Cursor, hsm_);

    // An intent only writes the model; the boundary test decides the exit.
    switch (e->sig) {
        case CONTROLBROKER_CURSOR_AXIS_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            CB_Mouse_setAxis(&cur->mouse, (CB_MouseAxis)ev->a, ev->b != 0U);

            if (CB_Mouse_isMoving(&cur->mouse) ||
                CB_Mouse_isScrolling(&cur->mouse)) {
                return _SM_TRAN(&ControlBroker_cursorMovingState);
            } else {
                return _SM_HANDLED();
            }
        }
        case CONTROLBROKER_CURSOR_SCROLL_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            CB_Mouse_setScroll(&cur->mouse, (CB_MouseScrollAxis)ev->a,
                               (int)(int8_t)ev->b, ev->b != 0U);

            if (CB_Mouse_isMoving(&cur->mouse) ||
                CB_Mouse_isScrolling(&cur->mouse)) {
                return _SM_TRAN(&ControlBroker_cursorMovingState);
            } else {
                return _SM_HANDLED();
            }
        }
        default: {
            return _SM_SUPER();
        }
    }
}

static SM_RetState ControlBroker_cursorMoving_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    CB_Cursor * const cur = container_of(me, CB_Cursor, hsm_);

    switch (e->sig) {
        case CONTROLBROKER_TICK_SIG: {
            CB_Mouse_tick(&cur->mouse); // movement and scrolling both happen here
            return _SM_HANDLED();
        }
        case CONTROLBROKER_CURSOR_IDLE_SIG: {
            return _SM_TRAN(&ControlBroker_cursorIdleState);
        }
        case CONTROLBROKER_CURSOR_AXIS_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            CB_Mouse_setAxis(&cur->mouse, (CB_MouseAxis)ev->a, ev->b != 0U);

            if (CB_Mouse_isMoving(&cur->mouse) ||
                CB_Mouse_isScrolling(&cur->mouse)) {
                return _SM_HANDLED();
            } else {
                return _SM_TRAN(&ControlBroker_cursorIdleState);
            }
        }
        case CONTROLBROKER_CURSOR_SCROLL_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            CB_Mouse_setScroll(&cur->mouse, (CB_MouseScrollAxis)ev->a,
                               (int)(int8_t)ev->b, ev->b != 0U);

            if (CB_Mouse_isMoving(&cur->mouse) ||
                CB_Mouse_isScrolling(&cur->mouse)) {
                return _SM_HANDLED();
            } else {
                return _SM_TRAN(&ControlBroker_cursorIdleState);
            }
        }
        default: {
            return _SM_SUPER();
        }
    }
}

// Mouse::Clicker ============================================================
static SM_StatePtr ControlBroker_clicker_initial_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    return _SM_INIT(&ControlBroker_clickerIdleState);
}

static SM_RetState ControlBroker_clickerIdle_(SM_Hsm * const me,
                                              SST_Evt const * const e) SM_HSM_RETT {
    (void)me;

    switch (e->sig) {
        case CONTROLBROKER_CLICKER_KEY_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            if (ev->b == 0U) {
                return _SM_HANDLED();
            } else {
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
                    case BSP_KEY_BRACKET_LEFT: {
                        return _SM_TRAN(&ControlBroker_clickBackState);
                    }
                    case BSP_KEY_BRACKET_RIGHT: {
                        return _SM_TRAN(&ControlBroker_clickForwardState);
                    }
                    case BSP_KEY_I: {
                        return _SM_TRAN(&ControlBroker_clickerLeftHeldState);
                    }
                    default: {
                        return _SM_HANDLED();
                    }
                }
            }
        }
        default: {
            return _SM_SUPER();
        }
    }
}

static void ControlBroker_clickerLeftHeld_entry_(SM_Hsm * const me) SM_HSM_RETT {
    CB_Clicker * const ck = container_of(me, CB_Clicker, hsm_);

    ck->iHeld = 1U;
    CB_Mouse_button(CB_MOUSE_BTN_LEFT, true);
}

static void ControlBroker_clickerLeftHeld_exit_(SM_Hsm * const me) SM_HSM_RETT {
    CB_Clicker * const ck = container_of(me, CB_Clicker, hsm_);

    ck->iHeld = 0U;
    CB_Mouse_button(CB_MOUSE_BTN_LEFT, false);
}

static SM_RetState ControlBroker_clickerLeftHeld_(SM_Hsm * const me,
                                                  SST_Evt const * const e) SM_HSM_RETT {
    CB_Clicker * const ck = container_of(me, CB_Clicker, hsm_);

    switch (e->sig) {
        case CONTROLBROKER_CLICKER_RESET_SIG: {
            return _SM_TRAN(&ControlBroker_clickerIdleState);
        }
        case CONTROLBROKER_CLICKER_KEY_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            if (ev->b == 0U) {
                if (ev->a == (uint8_t)BSP_KEY_I) {
                    ck->iHeld = 0U;
                }
                return _SM_HANDLED();
            } else {
                switch (ev->a) {
                    // The quit action outranks the hold: leaving leftHeld
                    // releases the button (its exit action), then the
                    // click-and-quit runs.
                    case BSP_KEY_PERIOD: {
                        return _SM_TRAN(&ControlBroker_clickPeriodState);
                    }
                    // i toggles the hold, but its auto-repeat must not look
                    // like a second press: only a fresh press releases.
                    case BSP_KEY_I: {
                        if (ck->iHeld == 0U) {
                            return _SM_TRAN(&ControlBroker_clickerIdleState);
                        }
                        return _SM_HANDLED();
                    }
                    // o is the modifier-proof release; plain u releases as
                    // well, while ctrl+u stays on the scroll side.
                    case BSP_KEY_O:
                    case BSP_KEY_U: {
                        return _SM_TRAN(&ControlBroker_clickerIdleState);
                    }
                    default: {
                        return _SM_HANDLED();
                    }
                }
            }
        }
        default: {
            return _SM_SUPER();
        }
    }
}

static void ControlBroker_clickSemicolon_entry_(SM_Hsm * const me) SM_HSM_RETT {
    CB_Clicker * const ck = container_of(me, CB_Clicker, hsm_);

    CB_Mouse_click(CB_MOUSE_BTN_LEFT, ck->mods);
}

static SM_RetState ControlBroker_clickSemicolon_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    (void)me;

    switch (e->sig) {
        case CONTROLBROKER_CLICKER_RESET_SIG: {
            return _SM_TRAN(&ControlBroker_clickerIdleState);
        }
        case CONTROLBROKER_CLICKER_KEY_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            // The latch holds while its own key is down: a repeated press lands
            // on a state that does not react to it, so nothing filters repeats.
            if ((ev->a == (uint8_t)BSP_KEY_SEMICOLON) && (ev->b == 0U)) {
                return _SM_TRAN(&ControlBroker_clickerIdleState);
            } else {
                return _SM_HANDLED();
            }
        }
        default: {
            return _SM_SUPER();
        }
    }
}

static void ControlBroker_clickQuote_entry_(SM_Hsm * const me) SM_HSM_RETT {
    CB_Clicker * const ck = container_of(me, CB_Clicker, hsm_);

    CB_Mouse_click(CB_MOUSE_BTN_RIGHT, ck->mods);
}

static SM_RetState ControlBroker_clickQuote_(SM_Hsm * const me,
                                             SST_Evt const * const e) SM_HSM_RETT {
    (void)me;

    switch (e->sig) {
        case CONTROLBROKER_CLICKER_RESET_SIG: {
            return _SM_TRAN(&ControlBroker_clickerIdleState);
        }
        case CONTROLBROKER_CLICKER_KEY_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            // The key's own release is the only thing that leaves this state.
            if ((ev->a == (uint8_t)BSP_KEY_QUOTE) && (ev->b == 0U)) {
                return _SM_TRAN(&ControlBroker_clickerIdleState);
            } else {
                return _SM_HANDLED();
            }
        }
        default: {
            return _SM_SUPER();
        }
    }
}

static void ControlBroker_clickPeriod_entry_(SM_Hsm * const me) SM_HSM_RETT {
    CB_Clicker * const ck = container_of(me, CB_Clicker, hsm_);

    CB_Mouse_click(CB_MOUSE_BTN_LEFT, ck->mods);
    KeysPump_requestQuit();
}

static SM_RetState ControlBroker_clickPeriod_(SM_Hsm * const me,
                                              SST_Evt const * const e) SM_HSM_RETT {
    (void)me;

    switch (e->sig) {
        case CONTROLBROKER_CLICKER_RESET_SIG: {
            return _SM_TRAN(&ControlBroker_clickerIdleState);
        }
        case CONTROLBROKER_CLICKER_KEY_SIG: {
            CB_MouseEvt const * const ev = SST_EVT_DOWNCAST(CB_MouseEvt, e);

            // The pump is already on its way out, so only the release of the
            // quit key is left to wait for.
            if ((ev->a == (uint8_t)BSP_KEY_PERIOD) && (ev->b == 0U)) {
                return _SM_TRAN(&ControlBroker_clickerIdleState);
            } else {
                return _SM_HANDLED();
            }
        }
        default: {
            return _SM_SUPER();
        }
    }
}
