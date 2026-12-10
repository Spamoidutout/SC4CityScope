#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void* __cdecl memset(void*, int, size_t);
void* __cdecl memcpy(void*, const void*, size_t);
void* __cdecl memmove(void*, const void*, size_t);
size_t __cdecl strlen(const char*);
#ifdef __cplusplus
}
#endif
