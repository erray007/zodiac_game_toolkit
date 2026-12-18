// Internal to src/core/pack (crypto.cpp; test_crypto checks it): Poly1305 (RFC 8439 2.5) on HACL*'s 4-way AVX2 implementation
// (hacl-packages, MIT; formally verified for functional correctness, memory safety and secret independence; THIRD_PARTY_LICENSES),
// through poly1305_avx2.c. x86-64 with ZODIAC_CRYPTO_SIMD only, and only on a CPU for which platform::cpu_runs_avx2() is true.
// Contract (as Poly1305 of poly1305.hpp, so crypto.cpp's AEAD tag takes either):
// - Poly1305Avx2 holds one computation: the constructor takes the 32-byte one-time key (HACL* clamps r and keeps r^1..r^4 for the
//   4-way loop), blocks takes whole 16-byte blocks (bytes a multiple of 16), each with its 2^128 bit, last_partial the 1 to 15 bytes
//   that end a message (0x01 and zeros, no 2^128 bit: HACL*'s own end of message), and finish writes the 16-byte tag. A message
//   may come in any number of blocks calls (HACL*'s update starts from the accumulator it left: its AEAD feeds it the same way).
// - HACL*'s state is 25 vectors of 256 bits (800 bytes) in the object; finish and the destructor wipe it and the copy of the key
//   (clear.hpp). Registers and spills inside HACL*'s code cannot be wiped portably (crypto.hpp's note).
// - Constant time: HACL*'s code is verified free of branches and memory accesses that depend on secrets.
// - Kept by measurement (Task 13 follow-up, bench-files-study 46396731987, 8 Windows and 8 Linux runners): a 64 KiB Poly1305 takes
//   0.234-0.282 of Monocypher's time (0.30 of donna-64's), and in a same-runner A/B against donna-64 (commit 97b2a53) a sequential
//   pack read takes a median 0.658 of its time on Windows and 0.659 on Linux, random seeks 0.684 and 0.661 (the bar: 10 % faster on
//   both). Poly1305 is then 18-24 % of a sequential read.
#pragma once
#include <cstddef>
#include <cstdint>

#if defined(ZODIAC_CRYPTO_SIMD)
extern "C" {
void zodiac_poly1305_avx2_init(void* context,const std::uint8_t* key);
void zodiac_poly1305_avx2_update(void* context,const std::uint8_t* message,std::uint32_t size);
void zodiac_poly1305_avx2_finish(std::uint8_t* tag,const std::uint8_t* key,void* context);
}

namespace zodiac::crypto::detail {
class Poly1305Avx2{
public:
explicit Poly1305Avx2(const std::uint8_t key[32]) noexcept;
~Poly1305Avx2();
Poly1305Avx2(const Poly1305Avx2&)=delete;
Poly1305Avx2& operator=(const Poly1305Avx2&)=delete;
void blocks(const std::uint8_t* message,std::size_t bytes) noexcept;
void last_partial(const std::uint8_t* message,std::size_t bytes) noexcept;
void finish(std::uint8_t tag[16]) noexcept;
private:
alignas(32) std::uint8_t context_[25*32];
std::uint8_t key_[32];
};
}
#endif
