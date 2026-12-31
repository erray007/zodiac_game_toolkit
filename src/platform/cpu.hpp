// What the processor and the operating system run, asked of the hardware (src/platform/cpu.cpp, the same on every system).
// - cpu_runs_avx2: true when AVX2 code may run here: the CPU has the instructions (CPUID leaf 1 ECX bit 28 AVX, leaf 7 EBX bit 5
//   AVX2) and the operating system saves the YMM registers on a switch (leaf 1 ECX bit 27 OSXSAVE, then XCR0 bits 1 and 2, the
//   XMM and YMM state, read by XGETBV only once OSXSAVE says it exists). Always false off x86. It asks the CPU on every call: its
//   users (the AVX2 dispatches of pack/crypto.cpp and of types/array_fast_paths.cpp) keep the answer themselves, so that no one's
//   static initialization depends on another file's.
// - cpu_runs_sse41: true when the CPU has the SSE4.1 instructions (CPUID leaf 1 ECX bit 19). They use the XMM registers, which every
//   64 bit system saves. Always false off x86-64. Its user is library/round.cpp, when the script functions are registered.
#pragma once

namespace zodiac::platform {
bool cpu_runs_avx2() noexcept;
bool cpu_runs_sse41() noexcept;
}
