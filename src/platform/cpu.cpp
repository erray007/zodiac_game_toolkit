// The processor's features (see platform/cpu.hpp): CPUID and XGETBV through clang's <cpuid.h> and inline assembly, on x86 only.
#include <platform/cpu.hpp>
#if defined(__x86_64__)||defined(__i386__)
#include <cpuid.h>
#endif

namespace zodiac::platform {
bool cpu_runs_avx2() noexcept
{
#if defined(__x86_64__)||defined(__i386__)
unsigned a=0,b=0,c=0,d=0;
if(!__get_cpuid(1,&a,&b,&c,&d))return false;
constexpr unsigned osxsave=1u<<27;
constexpr unsigned avx=1u<<28;
if((c&(osxsave|avx))!=(osxsave|avx))return false;
// XGETBV exists once OSXSAVE is set (checked above), so it cannot fault here.
unsigned xcr0_low=0,xcr0_high=0;
asm volatile("xgetbv":"=a"(xcr0_low),"=d"(xcr0_high):"c"(0));
if((xcr0_low&6u)!=6u)return false;
// __get_cpuid_count checks the highest leaf first, so a CPU without leaf 7 answers false.
if(!__get_cpuid_count(7,0,&a,&b,&c,&d))return false;
return (b&(1u<<5))!=0;
#else
return false;
#endif
}
bool cpu_runs_sse41() noexcept
{
#if defined(__x86_64__)
unsigned a=0,b=0,c=0,d=0;
return __get_cpuid(1,&a,&b,&c,&d)&&(c&(1u<<19))!=0;
#else
return false;
#endif
}
}
