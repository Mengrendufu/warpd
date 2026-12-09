//============================================================================
#ifndef BSP_KEYSPUMP_H_
#define BSP_KEYSPUMP_H_

//============================================================================
typedef bool (*KeysPump_Sink_ModeKeyIdentify)(uint8_t * const keysBuff);
typedef void (*KeysPump_Sink_PostControlCommand)(uint8_t active_quit);
typedef void (*KeysPump_Sink_PostKeyCode)(uint8_t vk, uint8_t state);

typedef struct {
    KeysPump_Sink_ModeKeyIdentify isEnterProxy;
    KeysPump_Sink_ModeKeyIdentify isQuitProxy;
    KeysPump_Sink_PostControlCommand tellControlBrokerCmd;
    KeysPump_Sink_PostKeyCode tellControlBrokerKey;
} KeysPump_Vtbl;

//............................................................................
#define BSP_KEYSPUMP_MAX_CACHE_KEYS 8
typedef struct {
    uint8_t keysBuff[BSP_KEYSPUMP_MAX_CACHE_KEYS];
    uint8_t curCursor;
} KeysPump_KeysCache;
int16_t KeysPump_KeysCache_find(KeysPump_KeysCache const * const me,
                                uint8_t targetVk);
bool KeysPump_KeysCache_tryRelease(KeysPump_KeysCache * const me,
                                   uint8_t targetVk);
void KeysPump_KeysCache_append(KeysPump_KeysCache * const me,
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



#endif // BSP_KEYSPUMP_H_
