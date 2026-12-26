/* Origins-R -- the C library's declarations for the games' DLLs as the Kit builds them (port/kit/README.md). */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define HUGE_VAL __builtin_huge_val()
#define HUGE_VALF __builtin_huge_valf()
#define M_PI 3.14159265358979323846
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)

#define ORIGINS_MATH(n) __declspec(dllimport) double __cdecl n(double); __declspec(dllimport) float __cdecl n##f(float);
/* The DLL has these two by name, not as imports: port/game_module.h, GAME_MODULE_CRT. */
double __cdecl sqrt(double);
float __cdecl sqrtf(float);
ORIGINS_MATH(fabs) ORIGINS_MATH(floor) ORIGINS_MATH(ceil) ORIGINS_MATH(trunc) ORIGINS_MATH(round) ORIGINS_MATH(rint)
ORIGINS_MATH(nearbyint) ORIGINS_MATH(exp) ORIGINS_MATH(exp2) ORIGINS_MATH(log) ORIGINS_MATH(log2) ORIGINS_MATH(log10) ORIGINS_MATH(sin)
ORIGINS_MATH(cos) ORIGINS_MATH(tan) ORIGINS_MATH(asin) ORIGINS_MATH(acos) ORIGINS_MATH(atan)
#undef ORIGINS_MATH
#define ORIGINS_MATH2(n) __declspec(dllimport) double __cdecl n(double, double); __declspec(dllimport) float __cdecl n##f(float, float);
ORIGINS_MATH2(pow) ORIGINS_MATH2(fmod) ORIGINS_MATH2(fmin) ORIGINS_MATH2(fmax) ORIGINS_MATH2(copysign) ORIGINS_MATH2(atan2)
#undef ORIGINS_MATH2
__declspec(dllimport) double __cdecl fma(double, double, double);
__declspec(dllimport) float __cdecl fmaf(float, float, float);
__declspec(dllimport) double __cdecl ldexp(double, int);
/* Not an export of the 64-bit Universal C Runtime: its header makes it of ldexp, as here. */
__inline float __cdecl ldexpf(float x, int e)
{
    return (float)ldexp(x, e);
}
__declspec(dllimport) double __cdecl frexp(double, int*);
__declspec(dllimport) long __cdecl lrint(double);
__declspec(dllimport) long __cdecl lrintf(float);

#ifdef __cplusplus
}
#endif
