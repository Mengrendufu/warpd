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
#include "cb_mouse.h"

#include "control_broker.h"

DBC_MODULE_NAME("control_broker")

#define CONTROLBROKER_TICK_MS 10
#define CONTROLBROKER_TICK_TICKS (BSP_TICKS_PER_SEC / 100U)
#define CONTROLBROKER_SPEED_PX_S 300
#define CONTROLBROKER_MILLI 1000

//============================================================================
typedef struct {
    SST_Task super;
    SM_Hsm hsm_;

    SST_TimeEvt mouseMoveTick;
    CB_Mouse mouse;

    uint8_t prevKeys[BSP_KEYS_MAX_CACHE_KEYS];
    uint8_t prevLen;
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
static SM_StatePtr ControlBroker_active_freeMode_init_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState ControlBroker_active_freeMode_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_active_freeMode = {
    (SM_StatePtr)&ControlBroker_active,              // super
    (SM_InitHandler)&ControlBroker_active_freeMode_init_,    // init_
    (SM_ActionHandler)NULL, // entry_
    (SM_ActionHandler)NULL,  // exit_
    (SM_StateHandler)&ControlBroker_active_freeMode_         // handler
};

// active_freeMode_normal
static SM_RetState ControlBroker_active_freeMode_normal_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM ControlBroker_active_freeMode_normal = {
    (SM_StatePtr)&ControlBroker_active_freeMode,              // super
    (SM_InitHandler)NULL,    // init_
    (SM_ActionHandler)NULL, // entry_
    (SM_ActionHandler)NULL,  // exit_
    (SM_StateHandler)&ControlBroker_active_freeMode_normal_         // handler
};

// helpers ===================================================================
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

// A key is fresh when it was not part of the snapshot carried by the previous
// key event. Repeats and missed key-ups both fall out of this comparison, and
// the snapshot inherits the pump cache's healing (prune/re-snapshot).
static bool ControlBroker_isFresh(ControlBroker const * const ao,
                                  ControlBrokerEvt const * const evt) {
    for (uint8_t i = 0; i < ao->prevLen; ++i) {
        if (ao->prevKeys[i] == evt->code) {
            return false;
        }
    }
    return true;
}

static void ControlBroker_rememberKeys(ControlBroker * const ao,
                                       ControlBrokerEvt const * const evt) {
    (void)memset(ao->prevKeys, 0, sizeof ao->prevKeys);
    (void)memcpy(ao->prevKeys, evt->keysBuff, evt->len);
    ao->prevLen = evt->len;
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
}

static void ControlBroker_dispatch(ControlBroker * const me, SST_Evt const * const e) {
    SM_Hsm_dispatch_(&me->hsm_, e);
}

void ControlBroker_ctor(void) {
    SST_Task_ctor(&ControlBroker_inst_.super,
                  (SST_Handler)&ControlBroker_init,
                  (SST_Handler)&ControlBroker_dispatch);

    SST_TimeEvt_ctor(&ControlBroker_inst_.mouseMoveTick,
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
    ao->prevLen = 0U;
    (void)memset(ao->prevKeys, 0, sizeof ao->prevKeys);

    printf("ENTRY::ControlBroker_active\n");
}
static void ControlBroker_active_exit_(SM_Hsm * const me) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, hsm_);

    CB_Mouse_releaseAll(&ao->mouse);
    (void)SST_TimeEvt_disarm(&ao->mouseMoveTick);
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

// active_freeMode
static SM_StatePtr ControlBroker_active_freeMode_init_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    return _SM_INIT(&ControlBroker_active_freeMode_normal);
}
static SM_RetState ControlBroker_active_freeMode_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    (void)me;
    switch (e->sig) {
        default: {
            return _SM_SUPER();
        }
    }
}

// active_freeMode_normal
static SM_RetState ControlBroker_active_freeMode_normal_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    ControlBroker * const ao = container_of(me, ControlBroker, hsm_);

    switch (e->sig) {
        case CONTROLBROKER_TICK_SIG: {
            CB_Mouse_tick(&ao->mouse);
            return _SM_HANDLED();
        }
        case CONTROLBROKER_KEY_DOWN_SIG:
        case CONTROLBROKER_KEY_UP_SIG: {
            ControlBrokerEvt const * const evt =
                                        SST_EVT_DOWNCAST(ControlBrokerEvt, e);
            bool const pressed = (e->sig == CONTROLBROKER_KEY_DOWN_SIG);
            bool const fresh = pressed && ControlBroker_isFresh(ao, evt);
            uint8_t const mods = ControlBroker_modsOf(evt);
            CB_MouseEdge edge = CB_MOUSE_EDGE_NONE;

            switch ((BSP_Key)evt->code) {
                case BSP_KEY_H: {
                    edge = CB_Mouse_setAxis(&ao->mouse, CB_MOUSE_AXIS_LEFT,
                                            pressed);
                    break;
                }
                case BSP_KEY_J: {
                    edge = CB_Mouse_setAxis(&ao->mouse, CB_MOUSE_AXIS_DOWN,
                                            pressed);
                    break;
                }
                case BSP_KEY_K: {
                    edge = CB_Mouse_setAxis(&ao->mouse, CB_MOUSE_AXIS_UP,
                                            pressed);
                    break;
                }
                case BSP_KEY_L: {
                    edge = CB_Mouse_setAxis(&ao->mouse, CB_MOUSE_AXIS_RIGHT,
                                            pressed);
                    break;
                }

                case BSP_KEY_LSHIFT:
                case BSP_KEY_RSHIFT:
                case BSP_KEY_LCONTROL:
                case BSP_KEY_RCONTROL:
                case BSP_KEY_LALT:
                case BSP_KEY_RALT: {
                    CB_Mouse_setTier(&ao->mouse, ControlBroker_tierOf(mods));
                    break;
                }

                case BSP_KEY_SEMICOLON: {
                    if (fresh) {
                        CB_Mouse_click(&ao->mouse, CB_MOUSE_BTN_LEFT);
                    }
                    break;
                }
                case BSP_KEY_QUOTE: {
                    if (fresh) {
                        CB_Mouse_click(&ao->mouse, CB_MOUSE_BTN_RIGHT);
                    }
                    break;
                }
                case BSP_KEY_I: {
                    if (fresh) {
                        CB_Mouse_press(&ao->mouse, CB_MOUSE_BTN_LEFT);
                    }
                    break;
                }
                case BSP_KEY_PERIOD: {
                    if (fresh) {
                        CB_Mouse_click(&ao->mouse, CB_MOUSE_BTN_LEFT);
                        KeysPump_requestQuit();
                    }
                    break;
                }
                case BSP_KEY_U: {
                    if ((mods & CB_MOD_CTRL) != 0U) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_V,
                                                  -10, pressed);
                    } else if (fresh) {
                        CB_Mouse_release(&ao->mouse, CB_MOUSE_BTN_LEFT);
                    }
                    break;
                }

                case BSP_KEY_E: {
                    if (!pressed) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_V,
                                                  0, false);
                    } else if ((mods & CB_MOD_CTRL) != 0U) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_V,
                                                  1, true);
                    }
                    break;
                }
                case BSP_KEY_Y: {
                    if (!pressed) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_V,
                                                  0, false);
                    } else if ((mods & CB_MOD_CTRL) != 0U) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_V,
                                                  -1, true);
                    }
                    break;
                }
                case BSP_KEY_D: {
                    if (!pressed) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_V,
                                                  0, false);
                    } else if ((mods & CB_MOD_CTRL) != 0U) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_V,
                                                  10, true);
                    }
                    break;
                }
                case BSP_KEY_W: {
                    if (!pressed) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_H,
                                                  0, false);
                    } else if ((mods & CB_MOD_CTRL) != 0U) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_H,
                                                  -1, true);
                    }
                    break;
                }
                case BSP_KEY_R: {
                    if (!pressed) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_H,
                                                  0, false);
                    } else if ((mods & CB_MOD_CTRL) != 0U) {
                        edge = CB_Mouse_setScroll(&ao->mouse, CB_MOUSE_SCROLL_H,
                                                  1, true);
                    }
                    break;
                }

                default: {
                    break; // not a key of this mode: swallow it here
                }
            }

            if (edge == CB_MOUSE_EDGE_STARTED) {
                (void)SST_TimeEvt_arm(&ao->mouseMoveTick,
                                      CONTROLBROKER_TICK_TICKS,
                                      CONTROLBROKER_TICK_TICKS);
            } else if (edge == CB_MOUSE_EDGE_STOPPED) {
                (void)SST_TimeEvt_disarm(&ao->mouseMoveTick);
            }

            ControlBroker_rememberKeys(ao, evt);
            return _SM_HANDLED();
        }
        default: {
            return _SM_SUPER();
        }
    }
}
