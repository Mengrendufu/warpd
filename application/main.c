//============================================================================
#include "sst.h"
#include "bsp.h"
#include "blinky.h"

//============================================================================
int main(void) {
    // Bring the kernel/port up before the board and the active objects.
    SST_Kernel_init();
    BSP_init();

    Blinky_ctor();
    Blinky_start();

    return SST_Kernel_run(); // never returns
}
