//============================================================================
#ifndef CONTROL_BROKER_H_
#define CONTROL_BROKER_H_

#include "application_signals.h"

//============================================================================
enum ControlBroker_Signals {
    CONTROLBROKER_SIGNALS_DUMMY = APPLICATION_PUB_SIG_MAX,

    CONTROLBROKER_ENTER_ACTIVE_SIG,
    CONTROLBROKER_QUIT_ACTIVE_SIG,
    CONTROLBROKER_TICK_SIG,

    CONTROLBROKER_KEY_DOWN_SIG,
    CONTROLBROKER_KEY_UP_SIG,

    CONTROLBROKER_CURSOR_AXIS_SIG,
    CONTROLBROKER_CURSOR_SCROLL_SIG,
    CONTROLBROKER_CURSOR_MOVING_SIG,
    CONTROLBROKER_CURSOR_IDLE_SIG,
    CONTROLBROKER_CLICKER_RESET_SIG,
    CONTROLBROKER_CLICKER_KEY_SIG,
    CONTROLBROKER_HINT_DONE_SIG,

    CONTROLBROKER_MAX_SIG
};

#include "bsp_keys.h"

typedef struct {
    SST_Evt super;
    uint8_t code;
    uint8_t len;
    uint8_t keysBuff[BSP_KEYS_MAX_CACHE_KEYS];
} ControlBrokerEvt;

//============================================================================
extern SST_Task * const AO_ControlBroker;

void ControlBroker_ctor(void);
void ControlBroker_start(void);

#endif // CONTROL_BROKER_H_
