// Sleeper on Linux (see platform/sleeper.hpp): ppoll with a nanosecond timeout on an eventfd, whose count wake() raises and the sleep
// it ends takes back to zero.
#include <platform/sleeper.hpp>
#include <platform/clock.hpp>
#include <algorithm>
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
if(::ppoll(&event,1,&timeout,nullptr)>0){
eventfd_t count=0;
::eventfd_read(event_,&count);
return;
}
}
}

void Sleeper::wake() noexcept
{
if(event_>=0)::eventfd_write(event_,1);
}
}
