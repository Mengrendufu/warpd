//============================================================================
#ifndef BSP_KEYSPUMP_H_
#define BSP_KEYSPUMP_H_

//============================================================================
typedef bool (*KeysPump_Sink_ModeKeyIdentify)(uint8_t * const keysBuff);

typedef struct {
    KeysPump_Sink_ModeKeyIdentify isEnterSpyKey;
    KeysPump_Sink_ModeKeyIdentify isQuitSpyKey;
} KeysPump_Vtbl_ModeKeys;

//............................................................................
#define BSP_KEYSPUMP_MAX_CACHE_KEYS 8
typedef struct {
    uint8_t keysBuff[BSP_KEYSPUMP_MAX_CACHE_KEYS];
    uint8_t curCursor;
} KeysPump_KeysCache;

//............................................................................
typedef struct {
    SM_Hsm hsm_;
    VC_Handler init;
    VC_Handler dispatch;

    bool isOnSpy;
    KeysPump_KeysCache keysCache;
    KeysPump_Vtbl_ModeKeys modeKeys;
} KeysPump;

//============================================================================
void KeysPump_mountModeKeys(KeysPump_Vtbl_ModeKeys *modeKeys);

void KeysPump_start(void);

#endif // BSP_KEYSPUMP_H_
