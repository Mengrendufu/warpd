//============================================================================
#include "sst.h"
#include "sm_port.h"
#include "blinky.h"
#include "bsp.h"

//============================================================================
#define BLINK_PERIOD (BSP_TICKS_PER_SEC / 2U)

//============================================================================
typedef struct {
    SST_Task super;
    SM_Hsm sm_hsm_;
    SST_TimeEvt timeEvt;
} Blinky;

static Blinky Blinky_inst_;
SST_Task * const AO_Blinky = &Blinky_inst_.super;

// HSM declaration ===========================================================
// TOP-init
static SM_StatePtr Blinky_TOP_initial_(SM_Hsm * const me) SM_HSM_RETT;

// off
static void Blinky_off_entry_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState Blinky_off_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM Blinky_off = {
    (SM_StatePtr)SM_HSM_TOP,              // super
    (SM_InitHandler)NULL,    // init_
    (SM_ActionHandler)&Blinky_off_entry_, // entry_
    (SM_ActionHandler)NULL,  // exit_
    (SM_StateHandler)&Blinky_off_         // handler
};

// on
static void Blinky_on_entry_(SM_Hsm * const me) SM_HSM_RETT;
static SM_RetState Blinky_on_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT;
SM_HsmState SM_HSM_ROM Blinky_on = {
    (SM_StatePtr)SM_HSM_TOP,              // super
    (SM_InitHandler)NULL,    // init_
    (SM_ActionHandler)&Blinky_on_entry_, // entry_
    (SM_ActionHandler)NULL,  // exit_
    (SM_StateHandler)&Blinky_on_         // handler
};

// constructor ===============================================================
static void Blinky_init(SST_Task * const me, SST_Evt const * const e) {
    (void)me;
    (void)e;
    SM_Hsm_init_(&Blinky_inst_.sm_hsm_, (SM_InitHandler)&Blinky_TOP_initial_);
}

static void Blinky_dispatch(SST_Task * const me, SST_Evt const * const e) {
    (void)me;
    SM_Hsm_dispatch_(&Blinky_inst_.sm_hsm_, (void const *)e);
}

void Blinky_ctor(void) {
    SST_Task_ctor(AO_Blinky, &Blinky_init, &Blinky_dispatch);

    SST_TimeEvt_ctor(&Blinky_inst_.timeEvt, BLINKY_TIMEOUT_SIG, AO_Blinky);
}

void Blinky_start(void) {
    static SST_Evt const *l_queue[8U];
    SST_Task_start(AO_Blinky, (SST_TaskPrio)1U,
                   l_queue, (uint16_t)ARRAY_NELEM(l_queue),
                   (SST_Evt const *)0);
}

// HSM implementation ========================================================
// TOP-init
static SM_StatePtr Blinky_TOP_initial_(SM_Hsm * const me) SM_HSM_RETT {
    Blinky * const ao = container_of(me, Blinky, sm_hsm_);
    (void)SST_TimeEvt_arm(&ao->timeEvt, BLINK_PERIOD, BLINK_PERIOD);
    return _SM_INIT(&Blinky_off);
}

// Off
static void Blinky_off_entry_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    BSP_ledOff();
}

static SM_RetState Blinky_off_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    (void)me;
    switch (e->sig) {
        case BLINKY_TIMEOUT_SIG: {
            return _SM_TRAN(&Blinky_on);
        }
        default: {
            return _SM_SUPER();
        }
    }
}

// On
static void Blinky_on_entry_(SM_Hsm * const me) SM_HSM_RETT {
    (void)me;
    BSP_ledOn();
}

static SM_RetState Blinky_on_(SM_Hsm * const me, SST_Evt const * const e) SM_HSM_RETT {
    (void)me;
    switch (e->sig) {
        case BLINKY_TIMEOUT_SIG: {
            return _SM_TRAN(&Blinky_off);
        }
        default: {
            return _SM_SUPER();
        }
    }
}
