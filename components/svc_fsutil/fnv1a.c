#include "fnv1a.h"
uint32_t fsutil_fnv1a_str(const char *s)
{
    uint32_t h = 2166136261u;
    if (!s) return h;   // NULL bez <stddef.h> - fnv1a.c includuje jen fnv1a.h
    for (; *s; ++s) { h ^= (uint8_t)*s; h *= 16777619u; }
    return h;
}
