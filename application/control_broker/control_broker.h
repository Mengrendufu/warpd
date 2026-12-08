//============================================================================
#ifndef CONTROL_BROKER_H_
#define CONTROL_BROKER_H_

#include "application_signals.h"

//============================================================================
enum ControlBroker_Signals {
    CONTROLBROKER_SIGNALS_DUMMY = APPLICATION_PUB_SIG_MAX,

    CONTROLBROKER_ENTER_ACTIVE_SIG,
    CONTROLBROKER_QUIT_ACTIVE_SIG,

    CONTROLBROKER_KEY_DOWN_SIG,
    CONTROLBROKER_KEY_UP_SIG,
    CONTROLBROKER_ALT_KEY_DOWN_SIG,
    CONTROLBROKER_ALT_KEY_UP_SIG,

    CONTROLBROKER_MAX_SIG
};

typedef struct {
    SST_Evt super;
    uint8_t vk;
} ControlBrokerEvt;

//============================================================================
extern SST_Task * const AO_ControlBroker;

void ControlBroker_ctor(void);
void ControlBroker_start(void);

#endif // CONTROL_BROKER_H_
