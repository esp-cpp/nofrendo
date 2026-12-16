#pragma once
// The SDK build's stand-in for the firmwares' shared_memory component (which
// ../port/nes_shared_memory.c uses): the SDK's scratch pool (nes_core.cpp).
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void *shared_malloc(size_t size);
void shared_mem_clear(void);
size_t shared_num_bytes_allocated(void);

#ifdef __cplusplus
}
#endif
