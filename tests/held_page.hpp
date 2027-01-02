// Memory with one page in it that holds up whoever writes there first, until release(): a test can so stop a thread in the middle of a function
// that writes a buffer, whatever that function is, and look at what the others do meanwhile. The page is read only, and the handler of the
// fault waits. One at a time, and not for memory the system itself writes (a read of a file would fail instead).
#pragma once
#include <doctest/doctest.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// Macros of 16-bit Windows, which are names in the tests.
#undef near
#undef far
#else
#include <signal.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#endif
#include <atomic>
#include <cstddef>
#include <span>

namespace zodiac_test {
class HeldPage{
public:
// size bytes, held at the page that holds the byte at.
HeldPage(std::size_t size,std::size_t at):size_(size)
{
REQUIRE(at<size);
REQUIRE(current()==nullptr);
#ifdef _WIN32
SYSTEM_INFO system{};
::GetSystemInfo(&system);
page_size_=system.dwPageSize;
memory_=static_cast<std::byte*>(::VirtualAlloc(nullptr,size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
REQUIRE(memory_!=nullptr);
#else
page_size_=static_cast<std::size_t>(::sysconf(_SC_PAGESIZE));
void* const memory=::mmap(nullptr,size,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
REQUIRE(memory!=MAP_FAILED);
memory_=static_cast<std::byte*>(memory);
#endif
page_=memory_+at/page_size_*page_size_;
current()=this;
#ifdef _WIN32
handler_=::AddVectoredExceptionHandler(1,faulted);
REQUIRE(handler_!=nullptr);
DWORD before=0;
REQUIRE(::VirtualProtect(page_,page_size_,PAGE_READONLY,&before));
#else
struct sigaction ours{};
ours.sa_sigaction=faulted;
ours.sa_flags=SA_SIGINFO;
REQUIRE(::sigaction(SIGSEGV,&ours,&before_)==0);
REQUIRE(::mprotect(page_,page_size_,PROT_READ)==0);
#endif
}
// No thread may be in the memory any more.
~HeldPage()
{
#ifdef _WIN32
::RemoveVectoredExceptionHandler(handler_);
::VirtualFree(memory_,0,MEM_RELEASE);
#else
::sigaction(SIGSEGV,&before_,nullptr);
::munmap(memory_,size_);
#endif
current()=nullptr;
}
HeldPage(const HeldPage&)=delete;
HeldPage& operator=(const HeldPage&)=delete;
std::span<std::byte> bytes() const noexcept{return {memory_,size_};}
// Whether a thread has come to the page.
bool held() const noexcept{return held_.load();}
void release() noexcept{released_=true;}
private:
static HeldPage*& current() noexcept
{
static HeldPage* page=nullptr;
return page;
}
bool holds(const void* address) const noexcept
{
const auto* const byte=static_cast<const std::byte*>(address);
return byte>=page_&&byte<page_+page_size_;
}
#ifdef _WIN32
static LONG CALLBACK faulted(EXCEPTION_POINTERS* fault)
{
HeldPage* const page=current();
const EXCEPTION_RECORD& record=*fault->ExceptionRecord;
if(!page||record.ExceptionCode!=EXCEPTION_ACCESS_VIOLATION||!page->holds(reinterpret_cast<const void*>(record.ExceptionInformation[1])))return EXCEPTION_CONTINUE_SEARCH;
page->held_=true;
while(!page->released_.load())::Sleep(1);
DWORD before=0;
return ::VirtualProtect(page->page_,page->page_size_,PAGE_READWRITE,&before)?EXCEPTION_CONTINUE_EXECUTION:EXCEPTION_CONTINUE_SEARCH;
}
#else
static void faulted(int,siginfo_t* fault,void*)
{
HeldPage* const page=current();
if(page->holds(fault->si_addr)){
page->held_=true;
const timespec pause{0,1000000};
while(!page->released_.load())::nanosleep(&pause,nullptr);
if(::mprotect(page->page_,page->page_size_,PROT_READ|PROT_WRITE)==0)return;
}
// A fault of something else: it comes again, for the handler from before.
::sigaction(SIGSEGV,&page->before_,nullptr);
}
#endif
std::size_t size_;
std::size_t page_size_=0;
std::byte* memory_=nullptr;
std::byte* page_=nullptr;
std::atomic<bool> held_{false};
std::atomic<bool> released_{false};
#ifdef _WIN32
void* handler_=nullptr;
#else
struct sigaction before_{};
#endif
};
}
