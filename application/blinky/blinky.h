//============================================================================
#ifndef BLINKY_H_
#define BLINKY_H_

//============================================================================
#include "sst.h"
#include "application_signals.h"

//============================================================================
enum BlinkySignals {
    BLINKY_TIMEOUT_SIG = APPLICATION_PUB_SIG_MAX,
    BLINKY_MAX_SIG
};

extern SST_Task * const AO_Blinky;

void Blinky_ctor(void);
void Blinky_start(void);

#endif // BLINKY_H_
