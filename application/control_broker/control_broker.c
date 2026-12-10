//============================================================================
#include <stdio.h>

#include "sst.h"
#include "sm_port.h"
#include "dbc_assert.h"
#include "control_broker.h"
#include "bsp.h"
#include "bsp_keys.h"
#include "bsp_keys_pump.h"

DBC_MODULE_NAME("control_broker")

//============================================================================
typedef struct {
    SST_Task super;
    SM_Hsm hsm_;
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

// helpers ===================================================================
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

static void ControlBroker_postKeyCode(uint8_t vk, uint8_t state) {
    SST_Signal sig;

    switch (state) {
        case BSP_KEY_STATE_UP:
            sig = CONTROLBROKER_KEY_UP_SIG;
            break;
        case BSP_KEY_STATE_DOWN:
            sig = CONTROLBROKER_KEY_DOWN_SIG;
            break;
        case BSP_KEY_STATE_ALT_UP:
            sig = CONTROLBROKER_ALT_KEY_UP_SIG;
            break;
        case BSP_KEY_STATE_ALT_DOWN:
            sig = CONTROLBROKER_ALT_KEY_DOWN_SIG;
            break;
        default:
            sig = CONTROLBROKER_KEY_DOWN_SIG;
            break;
    }

    ControlBrokerEvt * const evt = SST_NEW(ControlBrokerEvt, sig);
    evt->vk = vk;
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
    (void)me;
    printf("ENTRY::ControlBroker_active\n");
}
static void ControlBroker_active_exit_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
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
static SM_RetState ControlBroker_active_freeMode_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    (void)me;
    switch (e->sig) {
        default: {
            return _SM_SUPER();
        }
    }
}
