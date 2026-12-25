// Sleeper on Linux (see platform/sleeper.hpp): ppoll with a nanosecond timeout on an eventfd, whose count wake() raises and the sleep
// it ends takes back to zero.
#include <platform/sleeper.hpp>
#include <platform/clock.hpp>
#include <algorithm>
#include <cerrno>
#include <ctime>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

namespace zodiac::platform {
namespace {
constexpr std::int64_t second_us=1000000;
}

Sleeper::Sleeper() noexcept:event_(::eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK))
{
}

Sleeper::~Sleeper()
{
if(event_>=0)::close(event_);
}

void Sleeper::sleep_until(std::int64_t deadline_us) noexcept
{
for(;;){
const std::int64_t now_us=monotonic_us();
if(now_us>=deadline_us)return;
// now_us is at least 0, so the difference cannot overflow.
const std::int64_t slice_us=std::min(deadline_us-now_us,second_us);
const timespec timeout{static_cast<time_t>(slice_us/second_us),static_cast<long>(slice_us%second_us*1000)};
// ppoll skips a negative descriptor, so without the eventfd this is a plain sleep. A signal (EINTR) only makes it look at the clock.
pollfd event{event_,POLLIN,0};
const int ready=::ppoll(&event,1,&timeout,nullptr);
if(ready>0){
eventfd_t count=0;
::eventfd_read(event_,&count);
return;
}
if(ready<0&&errno!=EINTR){
// An error that lasts must not turn the wait into a busy loop: a plain sleep of a millisecond at most, then ppoll again.
const timespec pause{0,static_cast<long>(std::min<std::int64_t>(slice_us,1000)*1000)};
::clock_nanosleep(CLOCK_MONOTONIC,0,&pause,nullptr);
}
}
}

void Sleeper::wake() noexcept
{
if(event_>=0)::eventfd_write(event_,1);
}
}
