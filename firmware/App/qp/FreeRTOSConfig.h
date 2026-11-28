#ifndef BENCH_AO_KERNEL_H
#define BENCH_AO_KERNEL_H
#include "/base/firmware/Platform/FreeRTOSConfig.h"
#undef configSUPPORT_STATIC_ALLOCATION
#define configSUPPORT_STATIC_ALLOCATION 1
#undef configSUPPORT_DYNAMIC_ALLOCATION
#define configSUPPORT_DYNAMIC_ALLOCATION 0
#undef configUSE_TICK_HOOK
#define configUSE_TICK_HOOK 1

#endif
