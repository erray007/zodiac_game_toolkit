/*
   AngelCode Scripting Library
   Copyright (c) 2003-2026 Andreas Jonsson

   This software is provided 'as-is', without any express or implied
   warranty. In no event will the authors be held liable for any
   damages arising from the use of this software.

   Permission is granted to anyone to use this software for any
   purpose, including commercial applications, and to alter it and
   redistribute it freely, subject to the following restrictions:

   1. The origin of this software must not be misrepresented; you
      must not claim that you wrote the original software. If you use
      this software in a product, an acknowledgment in the product
      documentation would be appreciated but is not required.

   2. Altered source versions must be plainly marked as such, and
      must not be misrepresented as being the original software.

   3. This notice may not be removed or altered from any source
      distribution.

   The original version of this library can be located at:
   http://www.angelcode.com/angelscript/

   Andreas Jonsson
   andreas@angelcode.com
*/
// ALTERED SOURCE: the native paths of zodiac::ScriptArray (spec 8.2), replacing the add-on's per-element type switch
// (CScriptArray::Less/Equals) and its insertion sort. For bool, integer, floating-point and enum elements sort, find and
// equality work on the element memory as the element's C++ type (std::sort, an SSE2 or AVX2 search, memcmp); for Zodiac's string they
// compare zodiac::String objects directly (find and equality without a memcmp call per element, see
// string_detail::same_bytes). Nothing here calls into the script engine. Floating point: NaN goes last in both sort orders
// (so the order is strict weak) and equals nothing, -0 equals 0.
#include <core/types/array.hpp>
#include <core/types/string.hpp>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string_view>
#include <type_traits>
#if defined(__SSE2__)&&(defined(__x86_64__)||defined(__i386__))
#define ZODIAC_ARRAY_FIND_SIMD 1
#include <platform/cpu.hpp>
#include <bit>
#include <immintrin.h>
#endif

namespace zodiac {
namespace {
using Kind=ScriptArray::Kind;

// Calls f with std::type_identity of the C++ type of a primitive kind.
template<class F>
void with_type(Kind kind,F&& f)
{
switch(kind){
case Kind::boolean:f(std::type_identity<bool>{});break;
case Kind::int8:f(std::type_identity<std::int8_t>{});break;
case Kind::int16:f(std::type_identity<std::int16_t>{});break;
case Kind::int32:f(std::type_identity<std::int32_t>{});break;
case Kind::int64:f(std::type_identity<std::int64_t>{});break;
case Kind::uint8:f(std::type_identity<std::uint8_t>{});break;
case Kind::uint16:f(std::type_identity<std::uint16_t>{});break;
case Kind::uint32:f(std::type_identity<std::uint32_t>{});break;
case Kind::uint64:f(std::type_identity<std::uint64_t>{});break;
case Kind::float32:f(std::type_identity<float>{});break;
case Kind::float64:f(std::type_identity<double>{});break;
default:break;
}
}

template<class T>
void sort_values(T* first,T* last,bool descending) noexcept
{
if constexpr(std::is_same_v<T,bool>){
// Two values: count them.
const auto trues=std::count(first,last,true);
T* split=descending?first+trues:last-trues;
std::fill(first,split,descending);
std::fill(split,last,!descending);
}else{
if constexpr(std::is_floating_point_v<T>){
last=std::partition(first,last,[](T value){return !std::isnan(value);});
}
if(descending)std::sort(first,last,std::greater<T>());
else std::sort(first,last);
}
}

// What find compares an element as: integers and bools by their bits (an unsigned integer of their size, so signed and unsigned
// elements share one search), floating point as itself (NaN equals nothing, -0 equals 0).
template<class T>
using FindBits=std::conditional_t<std::is_floating_point_v<T>,T,
std::conditional_t<sizeof(T)==1,std::uint8_t,std::conditional_t<sizeof(T)==2,std::uint16_t,std::conditional_t<sizeof(T)==4,std::uint32_t,std::uint64_t>>>>;

#if defined(ZODIAC_ARRAY_FIND_SIMD)
// The search of primitive elements in SIMD, 64 bytes per step in SSE2 and 128 in AVX2 (when the CPU runs it): every element of a
// step is compared, the results are or-ed into one test, so a step costs one branch, and only the step that holds a match works out
// where. It replaced std::find, which libc++ vectorizes with its main loop marked [[unlikely]]: LLVM then lays that loop out as cold
// code, unaligned and not rotated (a taken jump back and four tests per 64 bytes), wherever the surrounding code happens to end. Under
// the release code alignment (cmake/ZodiacReleaseFlags.cmake) the padding of the blocks before it put its 106 bytes across three
// 64-byte lines instead of two, which cost array_find_int 11-14 % on the EPYC 9V45 (Zen 5) and nothing elsewhere (gate-replica
// 50252635139 and 50267514482; placement-study 50279187180: 1.137 with the blocks alignment, 0.981 without it). Each search is a function of
// its own on a 64-byte boundary, as find_string, so its loop sits at the same offset of a 64-byte line in every build.
// Loads stay inside the searched elements: a range shorter than one vector is searched element by element, the first vector is loaded
// unaligned, the steps from the next aligned address, and the last part by one unaligned vector ending at the last element (it may
// cover elements already searched, which matched nothing). A match's byte offset is always an element's first byte, since a compare
// sets every byte of an equal element. That needs the elements aligned to their size, so that the lanes of an aligned load are
// whole elements: an array's data is a heap block (aligned to 16 on x86-64, at least 8 on x86), and find_value asserts it.
template<class T>
[[gnu::always_inline]] inline __m128i broadcast128(T value) noexcept
{
if constexpr(std::is_same_v<T,float>)return _mm_castps_si128(_mm_set1_ps(value));
else if constexpr(std::is_same_v<T,double>)return _mm_castpd_si128(_mm_set1_pd(value));
else if constexpr(sizeof(T)==1)return _mm_set1_epi8(static_cast<char>(value));
else if constexpr(sizeof(T)==2)return _mm_set1_epi16(static_cast<short>(value));
else if constexpr(sizeof(T)==4)return _mm_set1_epi32(static_cast<int>(value));
else return _mm_set1_epi64x(static_cast<long long>(value));
}
// Every byte of an element equal to needle set, the others clear.
template<class T>
[[gnu::always_inline]] inline __m128i equal128(const std::byte* at,__m128i needle,bool aligned) noexcept
{
const __m128i block=aligned?_mm_load_si128(reinterpret_cast<const __m128i*>(at)):_mm_loadu_si128(reinterpret_cast<const __m128i*>(at));
if constexpr(std::is_same_v<T,float>)return _mm_castps_si128(_mm_cmpeq_ps(_mm_castsi128_ps(block),_mm_castsi128_ps(needle)));
else if constexpr(std::is_same_v<T,double>)return _mm_castpd_si128(_mm_cmpeq_pd(_mm_castsi128_pd(block),_mm_castsi128_pd(needle)));
else if constexpr(sizeof(T)==1)return _mm_cmpeq_epi8(block,needle);
else if constexpr(sizeof(T)==2)return _mm_cmpeq_epi16(block,needle);
else if constexpr(sizeof(T)==4)return _mm_cmpeq_epi32(block,needle);
else{
// SSE2 has no 64-bit compare: both 32-bit halves equal.
const __m128i halves=_mm_cmpeq_epi32(block,needle);
return _mm_and_si128(halves,_mm_shuffle_epi32(halves,_MM_SHUFFLE(2,3,0,1)));
}
}
[[gnu::always_inline]] inline std::uint32_t mask128(__m128i equal) noexcept
{
return static_cast<std::uint32_t>(_mm_movemask_epi8(equal));
}
template<std::size_t width>
[[gnu::always_inline]] inline const std::byte* next_aligned(const std::byte* at) noexcept
{
return reinterpret_cast<const std::byte*>((reinterpret_cast<std::uintptr_t>(at)&~static_cast<std::uintptr_t>(width-1))+width);
}

template<class T>
[[gnu::noinline,gnu::aligned(64)]] const T* find_sse2(const T* first,const T* last,T needle) noexcept
{
const std::byte* const from=reinterpret_cast<const std::byte*>(first);
const std::byte* const end=reinterpret_cast<const std::byte*>(last);
if(end-from<16){
for(;first!=last;++first){
if(*first==needle)return first;
}
return nullptr;
}
const __m128i wanted=broadcast128(needle);
if(const std::uint32_t mask=mask128(equal128<T>(from,wanted,false)))return reinterpret_cast<const T*>(from+std::countr_zero(mask));
const std::byte* at=next_aligned<16>(from);
// A step that holds a match stops here, and the vector loop below finds it within that step's 64 bytes: the step keeps no compare
// alive past its or, so it needs few vector registers (more would make every call save and restore XMM6, callee-saved on Windows).
// Checked on all twelve bodies (find_sse2 and find_avx2 of the six element types) as the pinned llvm-mingw clang 23.1.5 compiles
// them for x86_64-w64-mingw32 at -O3: none uses a register past XMM4/YMM4, so none saves XMM6. Performance only either way.
const std::byte* const steps_end=at+((end-at)&~std::ptrdiff_t{63});
for(;at!=steps_end;at+=64){
const __m128i any=_mm_or_si128(_mm_or_si128(equal128<T>(at,wanted,true),equal128<T>(at+16,wanted,true)),_mm_or_si128(equal128<T>(at+32,wanted,true),equal128<T>(at+48,wanted,true)));
if(mask128(any))break;
}
for(;end-at>=16;at+=16){
if(const std::uint32_t mask=mask128(equal128<T>(at,wanted,true)))return reinterpret_cast<const T*>(at+std::countr_zero(mask));
}
if(at!=end){
const std::byte* const tail=end-16;
if(const std::uint32_t mask=mask128(equal128<T>(tail,wanted,false)))return reinterpret_cast<const T*>(tail+std::countr_zero(mask));
}
return nullptr;
}

template<class T>
[[gnu::target("avx2"),gnu::always_inline]] inline __m256i broadcast256(T value) noexcept
{
if constexpr(std::is_same_v<T,float>)return _mm256_castps_si256(_mm256_set1_ps(value));
else if constexpr(std::is_same_v<T,double>)return _mm256_castpd_si256(_mm256_set1_pd(value));
else if constexpr(sizeof(T)==1)return _mm256_set1_epi8(static_cast<char>(value));
else if constexpr(sizeof(T)==2)return _mm256_set1_epi16(static_cast<short>(value));
else if constexpr(sizeof(T)==4)return _mm256_set1_epi32(static_cast<int>(value));
else return _mm256_set1_epi64x(static_cast<long long>(value));
}
template<class T>
[[gnu::target("avx2"),gnu::always_inline]] inline __m256i equal256(const std::byte* at,__m256i needle,bool aligned) noexcept
{
const __m256i block=aligned?_mm256_load_si256(reinterpret_cast<const __m256i*>(at)):_mm256_loadu_si256(reinterpret_cast<const __m256i*>(at));
if constexpr(std::is_same_v<T,float>)return _mm256_castps_si256(_mm256_cmp_ps(_mm256_castsi256_ps(block),_mm256_castsi256_ps(needle),_CMP_EQ_OQ));
else if constexpr(std::is_same_v<T,double>)return _mm256_castpd_si256(_mm256_cmp_pd(_mm256_castsi256_pd(block),_mm256_castsi256_pd(needle),_CMP_EQ_OQ));
else if constexpr(sizeof(T)==1)return _mm256_cmpeq_epi8(block,needle);
else if constexpr(sizeof(T)==2)return _mm256_cmpeq_epi16(block,needle);
else if constexpr(sizeof(T)==4)return _mm256_cmpeq_epi32(block,needle);
else return _mm256_cmpeq_epi64(block,needle);
}
[[gnu::target("avx2"),gnu::always_inline]] inline std::uint32_t mask256(__m256i equal) noexcept
{
return static_cast<std::uint32_t>(_mm256_movemask_epi8(equal));
}

template<class T>
[[gnu::target("avx2"),gnu::noinline,gnu::aligned(64)]] const T* find_avx2(const T* first,const T* last,T needle) noexcept
{
const std::byte* const from=reinterpret_cast<const std::byte*>(first);
const std::byte* const end=reinterpret_cast<const std::byte*>(last);
if(end-from<32)return find_sse2(first,last,needle);
const __m256i wanted=broadcast256(needle);
if(const std::uint32_t mask=mask256(equal256<T>(from,wanted,false)))return reinterpret_cast<const T*>(from+std::countr_zero(mask));
const std::byte* at=next_aligned<32>(from);
// As in find_sse2, a step that holds a match stops here and the vector loop below finds it within that step's 128 bytes.
const std::byte* const steps_end=at+((end-at)&~std::ptrdiff_t{127});
for(;at!=steps_end;at+=128){
const __m256i any=_mm256_or_si256(_mm256_or_si256(equal256<T>(at,wanted,true),equal256<T>(at+32,wanted,true)),_mm256_or_si256(equal256<T>(at+64,wanted,true),equal256<T>(at+96,wanted,true)));
if(mask256(any))break;
}
for(;end-at>=32;at+=32){
if(const std::uint32_t mask=mask256(equal256<T>(at,wanted,true)))return reinterpret_cast<const T*>(at+std::countr_zero(mask));
}
if(at!=end){
const std::byte* const tail=end-32;
if(const std::uint32_t mask=mask256(equal256<T>(tail,wanted,false)))return reinterpret_cast<const T*>(tail+std::countr_zero(mask));
}
return nullptr;
}

// AVX2 where the CPU has it and the operating system saves the YMM registers: platform::cpu_runs_avx2 (platform/cpu.cpp), the test
// pack/crypto.cpp's dispatches use too. Asked once, before main, into a constant rather than a function-local static, so a find
// pays no guard check; a find that ran before this initializer (from another file's static constructor) would read false and
// take the SSE2 search, which every x86-64 CPU runs.
const bool find_in_avx2=platform::cpu_runs_avx2();
#else
constexpr bool find_in_avx2=false;
#endif

template<class T>
int find_value(const std::byte* data,std::uint32_t start,std::uint32_t count,const void* value,[[maybe_unused]] bool avx2) noexcept
{
using Bits=FindBits<T>;
static_assert(sizeof(Bits)==sizeof(T));
// The SIMD searches compare whole lanes, which are elements only when the elements are aligned to their size (see above).
assert(reinterpret_cast<std::uintptr_t>(data)%sizeof(T)==0);
Bits needle;
std::memcpy(&needle,value,sizeof needle);
const Bits* first=reinterpret_cast<const Bits*>(data);
#if defined(ZODIAC_ARRAY_FIND_SIMD)
const Bits* hit=avx2?find_avx2(first+start,first+count,needle):find_sse2(first+start,first+count,needle);
return hit?static_cast<int>(hit-first):-1;
#else
const Bits* hit=std::find(first+start,first+count,needle);
return hit==first+count?-1:static_cast<int>(hit-first);
#endif
}

template<class T>
bool equal_values(const std::byte* a,const std::byte* b,std::uint32_t count) noexcept
{
if constexpr(std::is_floating_point_v<T>){
const T* left=reinterpret_cast<const T*>(a);
return std::equal(left,left+count,reinterpret_cast<const T*>(b));
}else{
// Integers and bools are equal exactly when their bytes are.
return count==0||std::memcmp(a,b,static_cast<std::size_t>(count)*sizeof(T))==0;
}
}

// String elements are pointers to the String objects the array owns.
const String* const* strings(const std::byte* data) noexcept
{
return reinterpret_cast<const String* const*>(data);
}
// String elements compare without a C runtime call per element (string_detail::same_bytes, see string.hpp).
using string_detail::load_bytes;
using string_detail::same_bytes;
using string_detail::same_text;
#if defined(ZODIAC_FIND_PLACEMENT_PAD)&&ZODIAC_FIND_PLACEMENT_PAD>0
// Bench placement studies only (placement-study.yml sets ZODIAC_FIND_PLACEMENT_PAD through tests/bench's ZODIAC_BENCH_FIND_PAD; no preset
// does): that many nop bytes in front of find_string's entry, so a no-op relink moves the search against its callers. A function of nops
// before it, as the other pads are, would not do: nothing keeps one in this unnamed namespace, and one outside it is not placed here.
static_assert(ZODIAC_FIND_PLACEMENT_PAD%64==0);
#define ZODIAC_FIND_STRING_PLACE gnu::aligned(64),gnu::patchable_function_entry(ZODIAC_FIND_PLACEMENT_PAD,ZODIAC_FIND_PLACEMENT_PAD)
#else
#define ZODIAC_FIND_STRING_PLACE gnu::aligned(64)
#endif
// element's text is needle, whose last bytes are wanted. Comparing those first settles most elements with one comparison: names of equal
// length that are numbered or share a prefix differ at the end.
template<class Word>
[[gnu::always_inline]] inline bool equals_from_end(const String& element,std::string_view needle,Word wanted) noexcept
{
if(element.byte_length()!=static_cast<int>(needle.size()))[[unlikely]]return false;
const char* const text=element.data();
if(load_bytes<Word>(text+needle.size()-sizeof(Word))==wanted)[[unlikely]]return same_bytes(text,needle.data(),needle.size());
return false;
}
// The first index in [start, count), which must not be empty, whose text is needle, or -1. needle has at least sizeof(Word) bytes.
// Inline: the elements of needle's length are expected in the String object itself rather than in a heap block. Either is found.
// The loop starts on a 64-byte boundary, and all an expected element runs of it lies within those 64 bytes, with one taken jump, the loop's
// own, when the element has needle's length and another text; see find_string for why. The [[unlikely]] marks are what keeps the loop's
// end at its end: without them LLVM puts it first and jumps into the loop, and such a loop gets the 32-byte boundary of every block that is
// jumped to (cmake/ZodiacReleaseFlags.cmake), not this one. tests/check_find_string.cmake reads the result from a Windows release link.
template<class Word,bool Inline>
[[gnu::always_inline]] inline int find_text(const String* const* elements,std::uint32_t start,std::uint32_t count,std::string_view needle) noexcept
{
const Word wanted=load_bytes<Word>(needle.data()+needle.size()-sizeof(Word));
std::uint32_t index=start;
[[clang::code_align(64)]] do{
const String& element=*elements[index];
// Two calls with the same arguments, each with one storage known: a test inside one call would be a second jump for every element.
if(element.is_inline()==Inline)[[likely]]{
if(equals_from_end(element,needle,wanted))[[unlikely]]return static_cast<int>(index);
}else if(equals_from_end(element,needle,wanted))return static_cast<int>(index);
}while(++index!=count);
return -1;
}
// The string search, a loop per needle size. One loop for every size had six jumps per element of 8 to 16 bytes, two of them taken, over two
// 64-byte lines, and on the EPYC 7763 (Zen 3) it got slower twice without a change in its machine code, when other code moved it: by 19 %
// after Task 5b's keys(), which is why the search is a function of its own on a 64-byte boundary, and by 16 % when it moved by 192 bytes with
// the boundary kept (gate-replica 53123309953 and 53153677856). No other processor showed either. What in an address that processor minds
// is not known, and no alignment fixes an address, so the loops are made short, to leave it little to mind.
[[gnu::noinline,ZODIAC_FIND_STRING_PLACE]] int find_string(const String* const* elements,std::uint32_t start,std::uint32_t count,std::string_view needle) noexcept
{
if(start>=count)return -1;
if(needle.size()>static_cast<std::size_t>(String::inline_capacity))return find_text<std::uint64_t,false>(elements,start,count,needle);
if(needle.size()>=8)return find_text<std::uint64_t,true>(elements,start,count,needle);
if(needle.size()>=4)return find_text<std::uint32_t,true>(elements,start,count,needle);
if(needle.size()>=2)return find_text<std::uint16_t,true>(elements,start,count,needle);
if(needle.size()==1)return find_text<std::uint8_t,true>(elements,start,count,needle);
[[clang::code_align(64)]] for(std::uint32_t index=start;index<count;++index){
if(elements[index]->empty())return static_cast<int>(index);
}
return -1;
}
}

void ScriptArray::native_sort(bool descending) noexcept
{
if(count_<2)return;
if(kind_==Kind::string){
auto** first=reinterpret_cast<const String**>(data_);
if(descending)std::sort(first,first+count_,[](const String* a,const String* b){return b->bytes()<a->bytes();});
else std::sort(first,first+count_,[](const String* a,const String* b){return a->bytes()<b->bytes();});
return;
}
with_type(kind_,[this,descending]<class T>(std::type_identity<T>){
T* first=reinterpret_cast<T*>(data_);
sort_values(first,first+count_,descending);
});
}

namespace {
// find_primitive without the clamp: avx2 must be false where the CPU does not run AVX2.
int find_of_kind(Kind kind,const std::byte* data,std::uint32_t start,std::uint32_t count,const void* value,bool avx2) noexcept
{
int found=-1;
with_type(kind,[&]<class T>(std::type_identity<T>){found=find_value<T>(data,start,count,value,avx2);});
return found;
}
}

namespace array_detail {
int find_primitive(ScriptArray::Kind kind,const std::byte* data,std::uint32_t start,std::uint32_t count,const void* value,bool avx2) noexcept
{
// Clamped, so no caller can run AVX2 code on a CPU without it.
return find_of_kind(kind,data,start,count,value,avx2&&find_in_avx2);
}
bool find_runs_avx2() noexcept
{
return find_in_avx2;
}
}

int ScriptArray::native_find(const void* value,std::uint32_t start) const noexcept
{
if(kind_==Kind::string)return find_string(strings(data_),start,count_,static_cast<const String*>(value)->bytes());
return find_of_kind(kind_,data_,start,count_,value,find_in_avx2);
}

bool ScriptArray::native_equals(const ScriptArray& other) const noexcept
{
if(kind_==Kind::string){
const String* const* left=strings(data_);
const String* const* right=strings(other.data_);
for(std::uint32_t index=0;index<count_;++index){
if(!same_text(left[index]->bytes(),right[index]->bytes()))return false;
}
return true;
}
bool equal=false;
with_type(kind_,[&]<class T>(std::type_identity<T>){equal=equal_values<T>(data_,other.data_,count_);});
return equal;
}
}
