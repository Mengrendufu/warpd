//============================================================================
#include "sst.h"
#include "bsp.h"
#include "blinky.h"
#include "draw.h"
#include "control_broker.h"

//============================================================================
int main(void) {
    // Bring the kernel/port up before the board and the active objects.
    SST_Kernel_init();
    BSP_init();

    // small: sized for the largest small event the broker routes
    // (SM_Link_Evt), so application events fit the same pool.
    static SST_MPOOL_EL(ControlBrokerEvt) smallSto[512];
    SST_EvtPool_init(smallSto, sizeof(smallSto), sizeof(smallSto[0]));
    // medium
    // large

    // The draw thread is a peer of the active objects: it is not an SST task, so
    // it comes up on its own and the broker only sinks its completion into it.
    Draw_ctor();
    Draw_start();

    Blinky_ctor();
    Blinky_start();

    ControlBroker_ctor();
    ControlBroker_start();

    return SST_Kernel_run(); // never returns
}
