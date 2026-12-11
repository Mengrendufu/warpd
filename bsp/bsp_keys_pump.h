//============================================================================
#ifndef BSP_KEYSPUMP_H_
#define BSP_KEYSPUMP_H_

//============================================================================
typedef bool (*KeysPump_Sink_ModeKeyIdentify)(uint8_t * const keysBuff);
typedef void (*KeysPump_Sink_PostControlCommand)(uint8_t active_quit);
typedef void (*KeysPump_Sink_PostKeyCode)(uint8_t keyCode, uint8_t keyState,
                                          uint8_t fresh, uint8_t len,
                                          uint8_t const * const keysSnap);
typedef struct {
    KeysPump_Sink_ModeKeyIdentify isEnterProxy;
    KeysPump_Sink_ModeKeyIdentify isQuitProxy;
    KeysPump_Sink_PostControlCommand tellControlBrokerCmd;
    KeysPump_Sink_PostKeyCode tellControlBrokerKey;
} KeysPump_Vtbl;

//............................................................................
typedef struct {
    uint8_t keysBuff[BSP_KEYS_MAX_CACHE_KEYS];
    uint8_t curCursor;
} KeysPump_KeysCache;
int16_t KeysPump_KeysCache_find(KeysPump_KeysCache const * const me,
                                uint8_t targetVk);
bool KeysPump_KeysCache_tryRelease(KeysPump_KeysCache * const me,
                                   uint8_t targetVk);
bool KeysPump_KeysCache_append(KeysPump_KeysCache * const me,
                               uint8_t targetVk);

//............................................................................
typedef struct {
    SM_Hsm hsm_;
    VC_Handler init;
    VC_Handler dispatch;

    bool isOnSpy;
    KeysPump_KeysCache keysCache;
    KeysPump_Vtbl vtbl;
} KeysPump;

//============================================================================
void KeysPump_mountVtbl(KeysPump_Vtbl * const vtbl);

void KeysPump_start(void);

// Asks the pump to leave proxy and hand the keyboard back. Safe to call from
// any thread; the pump performs the transition itself.
void KeysPump_requestQuit(void);

#endif // BSP_KEYSPUMP_H_
