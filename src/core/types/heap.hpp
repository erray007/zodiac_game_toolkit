// zodiac::heap: the C heap calls of Zodiac's script types (String's blocks and indexes, ScriptArray's objects and slots, the
// dictionary's objects, segments and indexes), in one place.
// Contract:
// - Every build except a Windows ZODIAC_TEST_HOOKS tree: inline calls of the C runtime and the global operator new, exactly as the
//   call sites made before (malloc, realloc, calloc, free; operator new and delete, aligned or not; new_block and the aligned
//   throwing form throw std::bad_alloc).
// - A Windows ZODIAC_TEST_HOOKS tree (bench diagnosis only, never a release preset or the kit): when the environment variable
//   ZODIAC_PRIVATE_HEAP is "1" at startup, they use a private heap of their own (HeapCreate, with the low-fragmentation heap on,
//   as the process heap has), so a bench can tell whether Zodiac's allocations disturb the add-ons' through the shared C runtime
//   heap. The engine's allocations (asAllocMem, the strings held in arrays) stay on the C runtime heap. The choice is made once,
//   before the first allocation, and never changes, so no block crosses heaps.
// - A ZODIAC_BENCH_MIMALLOC tree (the allocator experiment of Task 5c, top-level ZODIAC_BENCH_ALLOCATOR=mimalloc; never a preset, the
//   kit or a game): every call is mimalloc's (mi_malloc, mi_calloc, mi_realloc, mi_free, the aligned forms; new_block is mi_new, which
//   throws std::bad_alloc), with or without test hooks, so no block of these crosses into the C runtime's heap. bench_types routes the
//   engine (asSetGlobalMemoryFunctions) and its global operator new and delete to mimalloc too. private_heap() is false there.
// - resized() tells the engine's garbage collection how much memory the types hold. They call it for their objects and for the blocks that hold
//   their contents: an array's slots, a string's text, a dictionary's entries and index. Not counted: a string's index of characters, and the
//   String objects in an array or a list (32 bytes each at the most), which the engine allocates.
#pragma once
#include <cstddef>
#include <cstdlib>
#include <new>
#if defined(ZODIAC_BENCH_MIMALLOC)
#include <mimalloc.h>
#endif

namespace zodiac::heap {
// True under AddressSanitizer: String's block cache and ScriptArray's object cache then step aside, so the sanitizer sees every
// allocation and free (the one switch both caches test).
#if defined(__SANITIZE_ADDRESS__)
inline constexpr bool under_address_sanitizer=true;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
inline constexpr bool under_address_sanitizer=true;
#else
inline constexpr bool under_address_sanitizer=false;
#endif
#else
inline constexpr bool under_address_sanitizer=false;
#endif
#if defined(ZODIAC_BENCH_MIMALLOC)
inline void* allocate(std::size_t size) noexcept
{
return mi_malloc(size);
}
inline void* allocate_zeroed(std::size_t count,std::size_t size) noexcept
{
return mi_calloc(count,size);
}
inline void* reallocate(void* block,std::size_t size) noexcept
{
return mi_realloc(block,size);
}
inline void release(void* block) noexcept
{
mi_free(block);
}
inline void* allocate_aligned(std::size_t size,std::size_t alignment) noexcept
{
return mi_malloc_aligned(size,alignment);
}
inline void release_aligned(void* block,std::size_t alignment) noexcept
{
mi_free_aligned(block,alignment);
}
inline bool private_heap() noexcept
{
return false;
}
inline void* new_block(std::size_t size)
{
return mi_new(size);
}
inline void delete_block(void* block) noexcept
{
mi_free(block);
}
#elif defined(ZODIAC_TEST_HOOKS)&&defined(_WIN32)
void* allocate(std::size_t size) noexcept;
void* allocate_zeroed(std::size_t count,std::size_t size) noexcept;
void* reallocate(void* block,std::size_t size) noexcept;
void release(void* block) noexcept;
void* allocate_aligned(std::size_t size,std::size_t alignment) noexcept;
void release_aligned(void* block,std::size_t alignment) noexcept;
// True when the private heap is in use (for the bench's header line).
bool private_heap() noexcept;
#else
inline void* allocate(std::size_t size) noexcept
{
return std::malloc(size);
}
inline void* allocate_zeroed(std::size_t count,std::size_t size) noexcept
{
return std::calloc(count,size);
}
inline void* reallocate(void* block,std::size_t size) noexcept
{
return std::realloc(block,size);
}
inline void release(void* block) noexcept
{
std::free(block);
}
inline void* allocate_aligned(std::size_t size,std::size_t alignment) noexcept
{
return ::operator new(size,std::align_val_t{alignment},std::nothrow);
}
inline void release_aligned(void* block,std::size_t alignment) noexcept
{
::operator delete(block,std::align_val_t{alignment});
}
inline bool private_heap() noexcept
{
return false;
}
#endif
// String's blocks and indexes: the global operator new and delete (so a program's own replacement of them, such as the
// allocation-failure tests', sees every string allocation), or the private heap. new_block throws std::bad_alloc. (mimalloc's are above.)
#if defined(ZODIAC_BENCH_MIMALLOC)
#elif defined(ZODIAC_TEST_HOOKS)&&defined(_WIN32)
void* new_block(std::size_t size);
void delete_block(void* block) noexcept;
#else
inline void* new_block(std::size_t size)
{
return ::operator new(size);
}
inline void delete_block(void* block) noexcept
{
::operator delete(block);
}
#endif
// Tells the garbage collection (asAddHeldMemory, cmake/patches/angelscript-paced-collection.patch), which otherwise knows how many objects
// there are, but not what they hold, that a block of an array, a string or a dictionary was made (before is 0), changed its size or went
// (after is 0). Called where memory comes from the heap or goes back to it, so blocks in the types' caches count as held, and the common small
// ones, which the caches serve, cost nothing.
void resized(std::size_t before,std::size_t after) noexcept;
// Passes on what this thread has gathered (the engine takes small changes together), for the end of a thread.
void settle() noexcept;
inline void* allocate_aligned_or_throw(std::size_t size,std::size_t alignment)
{
if(void* block=allocate_aligned(size?size:1,alignment))return block;
throw std::bad_alloc();
}
}
