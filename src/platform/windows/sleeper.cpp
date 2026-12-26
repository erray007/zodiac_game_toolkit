// Sleeper on Windows (see platform/sleeper.hpp): a waitable timer and an auto-reset event, waited for together. The high-resolution
// timer (Windows 10 version 1803) ends within about half a millisecond without raising the system's timer frequency for every program,
// as timeBeginPeriod would; before that version an ordinary timer takes its place.
// Windows 10 is Zodiac's minimum (foundation spec); the toolchain's headers default to Windows 7.
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <platform/sleeper.hpp>
#include <platform/clock.hpp>
#include <windows.h>
#include <algorithm>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace zodiac::platform {
namespace {
constexpr std::int64_t second_us=1000000;
constexpr DWORD timer_access=SYNCHRONIZE|TIMER_MODIFY_STATE;
}

// Without CREATE_WAITABLE_TIMER_MANUAL_RESET and with bManualReset false, the wait that a timer or the event ends resets it.
Sleeper::Sleeper() noexcept
:timer_(CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,timer_access)),event_(CreateEventW(nullptr,FALSE,FALSE,nullptr))
{
if(!timer_)timer_=CreateWaitableTimerExW(nullptr,nullptr,0,timer_access);
}

Sleeper::~Sleeper()
{
if(timer_)CloseHandle(timer_);
if(event_)CloseHandle(event_);
}

void Sleeper::sleep_until(std::int64_t deadline_us,SleepEvents events) noexcept
{
for(;;){
const std::int64_t now_us=monotonic_us();
if(now_us>=deadline_us)return;
// now_us is at least 0, so the difference cannot overflow.
const std::int64_t slice_us=std::min(deadline_us-now_us,second_us);
// Negative: relative to now, in steps of 100 ns. Setting the timer also clears what an earlier sleep left of it.
LARGE_INTEGER due;
due.QuadPart=-slice_us*10;
const bool timed=timer_&&SetWaitableTimer(timer_,&due,0,nullptr,nullptr,FALSE);
// Without the timer, whole milliseconds rounded up.
const DWORD timeout_ms=timed?INFINITE:static_cast<DWORD>((slice_us+999)/1000);
// The event first: when both are signalled, the wait takes the first.
HANDLE handles[2];
DWORD count=0;
if(event_)handles[count++]=event_;
if(timed)handles[count++]=timer_;
if(count==0&&!events.messages){
Sleep(timeout_ms);
continue;
}
// MWMO_INPUTAVAILABLE: a message the thread has looked at without taking it counts as well.
const DWORD ended=events.messages?MsgWaitForMultipleObjectsEx(count,handles,timeout_ms,QS_ALLINPUT,MWMO_INPUTAVAILABLE):WaitForMultipleObjects(count,handles,FALSE,timeout_ms);
if(event_&&ended==WAIT_OBJECT_0)return;
if(events.messages&&ended==WAIT_OBJECT_0+count)return;
// A wait the system refuses must not become a busy loop.
if(ended==WAIT_FAILED)Sleep(1);
}
}

void Sleeper::wake() noexcept
{
if(event_)SetEvent(event_);
}
}
