// The watchdog of zodiac run (contract in watchdog.hpp).
#include <core/loop/watchdog.hpp>
#include <core/diagnostics.hpp>
#include <core/loop/scheduler.hpp>
#include <platform/clock.hpp>
#include <platform/signals_held.hpp>
#include <angelscript.h>
#include <algorithm>
#include <exception>
#include <string>

namespace zodiac::loop {
namespace {
// How often a stretch is looked at within the limit, and the shortest and the longest time between two looks. The longest is also how long the
// end of a game can take where the system gave the sleeper nothing to wake it with.
constexpr std::int64_t looks_per_limit=8;
constexpr std::int64_t shortest_period_us=1000;
constexpr std::int64_t longest_period_us=100000;
// How many periods one look counts for at most.
constexpr std::int64_t most_periods=2;
}

Watchdog::Watchdog(Scheduler& scheduler,Diagnostics& diagnostics,int limit_ms) noexcept
:scheduler_(scheduler),diagnostics_(diagnostics),limit_ms_(limit_ms),period_us_(std::clamp(limit_ms*std::int64_t{1000}/looks_per_limit,shortest_period_us,longest_period_us))
{
scheduler_.set_watchdog(this);
}

Watchdog::~Watchdog()
{
scheduler_.set_watchdog(nullptr);
}

std::int64_t Watchdog::look(std::int64_t now_us) noexcept
{
const std::int64_t passed_us=std::min(now_us-last_look_us_,most_periods*period_us_);
last_look_us_=now_us;
const std::uint64_t stretch=stretch_.load(std::memory_order_relaxed);
const std::int64_t next_us=now_us+period_us_;
if(stretch!=seen_){
seen_=stretch;
worked_us_=0;
}else{
worked_us_+=passed_us;
if(stretch%2==1&&settled_.load(std::memory_order_relaxed)!=stretch){
// Before the interrupt, whose callback reads it.
asked_.store(stretch*2+(worked_us_>=limit_ms_*std::int64_t{1000}?1:0));
scheduler_.interrupt_script();
return next_us;
}
}
if(stretch%2==1&&scheduler_.stop_requested())scheduler_.interrupt_script();
return next_us;
}

std::size_t Watchdog::read_stack(asIScriptContext& context,asIScriptContext* coroutine,std::array<Frame,most_frames>& frames) noexcept
{
std::size_t count=0;
const auto read=[&](asIScriptContext& from){
for(asUINT level=from.GetCallstackSize();level-->0&&count<frames.size();){
// Between a function and one that native code calls back is a frame that names the native function, or nothing.
const asIScriptFunction* const function=from.GetFunction(level);
if(!function||function->GetFuncType()!=asFUNC_SCRIPT)continue;
Frame& frame=frames[count++];
frame.function=function;
frame.section=nullptr;
frame.line=from.GetLineNumber(level,nullptr,&frame.section);
}
};
if(coroutine&&coroutine!=&context)read(*coroutine);
read(context);
return count;
}

void Watchdog::narrow(const std::array<Frame,most_frames>& frames,std::size_t count) noexcept
{
const auto restart=[&]{
place_.frames=frames;
place_.depth=count-1;
place_.first=place_.last=frames[place_.depth].line;
};
if(placed_!=stretch_.load(std::memory_order_relaxed)){
placed_=stretch_.load(std::memory_order_relaxed);
restart();
return;
}
const std::size_t most=std::min(count,place_.depth+1);
std::size_t at=0;
while(at<most&&frames[at].function==place_.frames[at].function&&frames[at].line==place_.frames[at].line)++at;
if(at==place_.depth+1)return;
if(at<most&&frames[at].function==place_.frames[at].function){
// The same function at another line: the slow work is in it, or in what it calls from there.
if(at<place_.depth){
place_.depth=at;
place_.first=place_.last=place_.frames[at].line;
}
place_.frames[at]=frames[at];
place_.first=std::min(place_.first,frames[at].line);
place_.last=std::max(place_.last,frames[at].line);
return;
}
// One line calls different functions, or its function runs itself now. Without any function in common, as for the destructors one
// collection runs, the latest counts.
if(at==0){
restart();
return;
}
place_.depth=at-1;
place_.first=place_.last=place_.frames[place_.depth].line;
}

bool Watchdog::within(const Place& a,const Place& b) noexcept
{
const asIScriptFunction* const function=b.frames[b.depth].function;
for(std::size_t at=0;at<=a.depth;++at){
const Frame& frame=a.frames[at];
if(frame.function!=function)continue;
const int first=at==a.depth?a.first:frame.line;
const int last=at==a.depth?a.last:frame.line;
if(first<=b.last&&last>=b.first)return true;
}
return false;
}

bool Watchdog::is_known() noexcept
{
bool known=false;
for(Place& place:known_){
if(place.frames[place.depth].function==place_.frames[place_.depth].function&&place_.first<=place.last&&place_.last>=place.first){
place.first=std::min(place.first,place_.first);
place.last=std::max(place.last,place_.last);
known=true;
}else if(within(place,place_)||within(place_,place)){
known=true;
}
}
return known;
}

void Watchdog::at_statement(asIScriptContext& context,asIScriptContext* coroutine) noexcept
{
const std::uint64_t stretch=stretch_.load(std::memory_order_relaxed);
const std::uint64_t asked=asked_.load();
// Of a stretch that is over, or settled meanwhile.
if(asked/2!=stretch||settled_.load(std::memory_order_relaxed)==stretch)return;
std::array<Frame,most_frames> frames;
const std::size_t count=read_stack(context,coroutine,frames);
if(count==0)return;
narrow(frames,count);
if(asked%2==0)return;
settled_.store(stretch,std::memory_order_relaxed);
if(is_known())return;
const Frame& frame=place_.frames[place_.depth];
try{
known_.push_back(place_);
diagnostics_.report(ZODIAC_LOG_WARNING,std::string(frame.section?frame.section:"")+":"+std::to_string(frame.line)+": warning: the script ran for more than "+std::to_string(limit_ms_)+" ms without wait()");
}
catch(...){
// No memory for it. The next slow stretch tries again.
}
}

WatchdogThread::WatchdogThread(Watchdog& watchdog,Diagnostics& diagnostics) noexcept
{
try{
const platform::SignalsHeld held;
thread_=std::thread([this,&watchdog]{
while(!done_.load())sleeper_.sleep_until(watchdog.look(platform::monotonic_us()));
});
}
catch(const std::exception& error){
try{
diagnostics.report(ZODIAC_LOG_WARNING,std::string("warning: the watchdog cannot start: ")+error.what());
}
catch(...){
}
}
}

WatchdogThread::~WatchdogThread()
{
if(!thread_.joinable())return;
done_=true;
sleeper_.wake();
thread_.join();
}
}
