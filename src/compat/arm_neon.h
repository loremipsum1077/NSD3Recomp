#pragma once

// d3_host_prefix.h makes int64_t and uint64_t aliases of long and unsigned
// long for the game's overloads. On Apple silicon, Clang crashes mangling
// NEON poly64 vectors with those aliases. Use the compiler's native types
// inside the intrinsics header only.
#if defined(__APPLE__) && defined(__aarch64__)
#include <stdint.h>
#pragma push_macro("int64_t")
#pragma push_macro("uint64_t")
#define int64_t __INT64_TYPE__
#define uint64_t __UINT64_TYPE__
#include_next <arm_neon.h>
#pragma pop_macro("uint64_t")
#pragma pop_macro("int64_t")
#else
#include_next <arm_neon.h>
#endif
