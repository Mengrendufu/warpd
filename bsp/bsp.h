//============================================================================
#ifndef BSP_H_
#define BSP_H_

//============================================================================
#define BSP_TICKS_PER_SEC 100U

//============================================================================
void BSP_init(void);
void BSP_ledOn(void);
void BSP_ledOff(void);

// Fault reporting ===========================================================
#if !defined(DBC_DISABLE) || !defined(SM_DBC_DISABLE)
void BSP_fault_(char const * const module, int const label);
#endif // !defined(DBC_DISABLE) || !defined(SM_DBC_DISABLE)

#endif // BSP_H_
