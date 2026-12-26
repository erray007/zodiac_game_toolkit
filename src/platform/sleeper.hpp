// zodiac::platform::Sleeper: a precise sleep one thread takes and any thread can end, implemented per platform in
// src/platform/<os>/sleeper.cpp.
// - sleep_until(deadline_us) returns once monotonic_us() (platform/clock.hpp) has reached deadline_us, never earlier, or after a wake().
//   A deadline that has passed returns at once and leaves a wake() for the next sleep. One thread at a time.
// - wake(), from any thread, ends the sleep in progress, or the next one when there is none. Several wakes before a sleep end that one
//   sleep only.
// - On an idle machine a sleep ends well under 1 ms after its deadline: Windows uses a high-resolution waitable timer (Windows 10
//   version 1803; an older one gets the system timer's 15.6 ms steps), Linux ppoll, whose timer slack is 50 us. No processor time is
//   spent while asleep.
// - The system's timers stand still while the computer is suspended and monotonic_us() does not, so a sleep looks at the clock at
//   least once a second: a deadline that passed during the suspension ends the sleep within a second of the resume.
// - The constructor never fails: where the system refuses the timer or the event, sleeps are coarser or cannot be woken.
// - SleepEvents names what else ends a sleep, for a loop that has a window: on Windows any message waiting for the calling thread, seen
//   before or not, and elsewhere a file descriptor with something to read. The sleep takes nothing out of either, so the caller must
//   before it sleeps again. A descriptor whose other end is gone counts as none, or every sleep would end at once.
#pragma once
#include <cstdint>

namespace zodiac::platform {
struct SleepEvents{
#ifdef _WIN32
bool messages=false;
#else
int descriptor=-1;
#endif
};
class Sleeper{
public:
Sleeper() noexcept;
~Sleeper();
Sleeper(const Sleeper&)=delete;
Sleeper& operator=(const Sleeper&)=delete;
void sleep_until(std::int64_t deadline_us,SleepEvents events={}) noexcept;
void wake() noexcept;
private:
#ifdef _WIN32
// HANDLEs, null when the system refused them.
void* timer_=nullptr;
void* event_=nullptr;
#else
// An eventfd, -1 when the system refused it.
int event_=-1;
#endif
};
}
