// zodiac::SecretString: a std::string for key bytes (GamePayload::pack_key) whose every heap buffer is wiped when it is freed, by
// SecretAllocator: on destruction, on a reallocation that outgrows it (the old buffer) and on a move-assignment over it. The wipe is
// crypto::detail::clear (core/pack/clear.hpp), which the optimizer cannot drop as a dead store. A text short enough for the string's
// own inline room (22 bytes in libc++) never reaches the heap and is not wiped by the allocator; a 32-byte key always does.
#pragma once
#include <core/pack/clear.hpp>
#include <cstddef>
#include <memory>
#include <string>

namespace zodiac {
template<class T>
struct SecretAllocator{
using value_type=T;
SecretAllocator() noexcept=default;
template<class U>
SecretAllocator(const SecretAllocator<U>&) noexcept{}
T* allocate(std::size_t count)
{
return std::allocator<T>().allocate(count);
}
void deallocate(T* bytes,std::size_t count) noexcept
{
crypto::detail::clear(bytes,count*sizeof(T));
std::allocator<T>().deallocate(bytes,count);
}
template<class U>
friend bool operator==(const SecretAllocator&,const SecretAllocator<U>&) noexcept{return true;}
};
// Every two SecretAllocators are equal, so a move-assignment takes the other string's buffer and frees this one's through
// deallocate (which wipes it), never copying byte by byte into a buffer it keeps.
static_assert(std::allocator_traits<SecretAllocator<char>>::is_always_equal::value);
using SecretString=std::basic_string<char,std::char_traits<char>,SecretAllocator<char>>;
}
