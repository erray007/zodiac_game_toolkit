/* Zodiac's three entry points into HACL*'s 4-way AVX2 Poly1305 (contract in poly1305_avx2.hpp). This file includes HACL*'s
   src/Hacl_MAC_Poly1305_Simd256.c unchanged (hacl-packages at the commit cmake/Dependencies.cmake pins), so its poly1305_update,
   which the library keeps static, is reached here without copying a line of it. It is compiled for AVX2 (src/core/CMakeLists.txt)
   and called only when platform::cpu_runs_avx2() says the CPU and the operating system run AVX2. */
#define HACL_CAN_COMPILE_VEC256 1
#include "Hacl_MAC_Poly1305_Simd256.c"

void zodiac_poly1305_avx2_init(void* context,const uint8_t* key)
{
Hacl_MAC_Poly1305_Simd256_poly1305_init((Lib_IntVector_Intrinsics_vec256*)context,(uint8_t*)key);
}

void zodiac_poly1305_avx2_update(void* context,const uint8_t* message,uint32_t size)
{
poly1305_update((Lib_IntVector_Intrinsics_vec256*)context,size,(uint8_t*)message);
}

void zodiac_poly1305_avx2_finish(uint8_t* tag,const uint8_t* key,void* context)
{
Hacl_MAC_Poly1305_Simd256_poly1305_finish(tag,(uint8_t*)key,(Lib_IntVector_Intrinsics_vec256*)context);
}
