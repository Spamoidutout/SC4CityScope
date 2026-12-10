#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
void* STB_Malloc(size_t n);
void* STB_Realloc(void* p, size_t n);
void STB_Free(void* p);
int abs(int);
#ifdef __cplusplus
}
#endif
