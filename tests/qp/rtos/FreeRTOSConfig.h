#include "../../firmware/FreeRTOSConfig.h"
#undef configUSE_IDLE_HOOK
#define configUSE_IDLE_HOOK 1
#define configSTACK_DEPTH_TYPE uint32_t
