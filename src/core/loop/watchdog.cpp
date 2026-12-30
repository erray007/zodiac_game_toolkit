// The watchdog of zodiac run (contract in watchdog.hpp).
#include <core/loop/watchdog.hpp>
#include <core/diagnostics.hpp>
#include <core/loop/scheduler.hpp>
#include <platform/clock.hpp>
#include <platform/signals_held.hpp>
#include <angelscript.h>
#include <algorithm>
#include <exception>
#include <iterator>
#include <limits>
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
// When a stretch is checked, in limits, and the grade of each check: 0, or how far beyond the limit it is.
struct Check{
std::int64_t limits;
int grade;
};
constexpr Check checks[]{{1,0},{2,0},{4,0},{10,1},{20,0},{40,0},{100,2},{200,0},{400,0},{1000,0}};
constexpr std::size_t check_count=std::size(checks);
// How long a check of each grade traces, in halves of the limit. After 100 times the limit the script is most likely stuck, so finding a loop
// with long rounds matters more than its speed.
constexpr std::int64_t trace_halves[]{1,8,40};
constexpr int last_grade=2;
// Native code that called the same function this often again is in a loop. Twice can also be f()+f()+f() in one statement, but then the line
// is that statement's, and no wrong one to name.
constexpr std::uint32_t native_rounds=2;
constexpr std::uint32_t no_depth=std::numeric_limits<std::uint32_t>::max();
constexpr std::uint64_t phase_bits=2;
constexpr std::uint64_t check_bits=4;
static_assert(check_count<=1u<<check_bits);

// A check of a stretch, as asked_ and settled_ have it, with the phase left 0. A stretch is odd, so it is never 0.
std::uint64_t key(std::uint64_t stretch,std::size_t check) noexcept
{
return stretch<<(check_bits+phase_bits)|check<<phase_bits;
}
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
check_=0;
}else if(stretch%2==1){
worked_us_+=passed_us;
const std::int64_t limit_us=limit_ms_*std::int64_t{1000};
if(check_<check_count&&settled_.load(std::memory_order_relaxed)==key(stretch,check_))++check_;
// A script that was not to be asked for so long is checked for the longest time that is over.
while(check_+1<check_count&&worked_us_>=checks[check_+1].limits*limit_us)++check_;
if(check_<check_count){
const std::int64_t due_us=checks[check_].limits*limit_us;
if(worked_us_>=due_us-limit_us){
const std::int64_t traced_us=trace_halves[checks[check_].grade]*limit_us/2;
const Phase phase=worked_us_<due_us?Phase::sampling:worked_us_<due_us+traced_us?Phase::tracing:Phase::deciding;
// Before the interrupt, whose callback reads it.
asked_.store(key(stretch,check_)|static_cast<std::uint64_t>(phase));
scheduler_.interrupt_script();
return next_us;
}
}
}
if(stretch%2==1&&scheduler_.stop_requested())scheduler_.interrupt_script();
return next_us;
}

std::size_t Watchdog::read_stack(asIScriptContext& context,asIScriptContext* coroutine,std::array<Frame,most_frames>& frames) noexcept
{
std::size_t count=0;
std::uint32_t outer=0;
const auto read=[&](asIScriptContext& from){
const asUINT size=from.GetCallstackSize();
for(asUINT level=size;level-->0;){
// Between a function and one that native code calls back is a frame that names the native function, or nothing.
const asIScriptFunction* const function=from.GetFunction(level);
if(!function||function->GetFuncType()!=asFUNC_SCRIPT)continue;
if(count<frames.size())++count;
Frame& frame=frames[count-1];
frame.function=function;
frame.section=nullptr;
frame.line=from.GetLineNumber(level,nullptr,&frame.section);
frame.depth=outer+size-level;
}
outer+=size;
};
if(coroutine)read(*coroutine);
read(context);
return count;
}

void Watchdog::narrow(const std::array<Frame,most_frames>& frames,std::size_t count,std::uint64_t check) noexcept
{
const auto restart=[&]{
place_.frames=frames;
place_.depth=count-1;
place_.first=place_.last=frames[place_.depth].line;
came_back_=false;
};
if(placed_!=check){
placed_=check;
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
came_back_=false;
}
came_back_=came_back_||frames[at].line<place_.frames[at].line;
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
came_back_=false;
}

void Watchdog::start_trace(std::uint32_t inside_known) noexcept
{
tracing_=true;
inside_known_=inside_known;
back_at_known_=false;
call_count_=0;
live_depth_=no_depth;
steps_=0;
has_loop_=false;
has_longest_=false;
}

void Watchdog::trace(asIScriptContext& context,asIScriptContext* coroutine) noexcept
{
const std::uint32_t depth=context.GetCallstackSize()+(coroutine?coroutine->GetCallstackSize():0);
++steps_;
if(depth>live_depth_){
loop_.ended=steps_;
return;
}
if(depth<inside_known_)back_at_known_=true;
asIScriptFunction* function=nullptr;
asDWORD position=0;
context.GetCallStateRegisters(0,nullptr,&function,&position,nullptr,nullptr);
if(!function)return;
bool entered=false;
if(call_count_>0&&calls_[call_count_-1].at_start){
Call& last=calls_[call_count_-1];
last.at_start=false;
entered=depth==last.depth&&function==last.function&&position==0;
if(!entered){
follow(last,0);
last.position=0;
}
}
while(call_count_>0&&calls_[call_count_-1].depth>depth)--call_count_;
// A native loop ends with the next statement of whoever called it, and a loop with the return of its function.
live_depth_=no_depth;
Call* call=call_count_>0&&calls_[call_count_-1].depth==depth?&calls_[call_count_-1]:nullptr;
std::uint32_t again=0;
std::uint64_t begun=steps_;
if(call){
if(call->function!=function)call=nullptr;
else if(position==0&&(call->position>0||call->entries>=2)){
if(!entered&&call->position>0&&*reinterpret_cast<const asBYTE*>(function->GetByteCode())==asBC_SUSPEND){
call->at_start=true;
return;
}
again=call->again+1;
begun=call->begun;
call=nullptr;
}
if(!call){
--call_count_;
if(depth==inside_known_)back_at_known_=true;
}
}
if(!call){
// Those that go are seen anew when the script comes back to them.
if(call_count_==calls_.size())call_count_/=2;
call=&calls_[call_count_++];
*call=Call{.depth=depth,.function=function,.position=position,.entries=0,.at_start=false,.again=again,.begun=begun,.start=position,.jumped_to=0,.jumped_from=0,.head_count=0,.start_step=steps_,.heads={},.first=0,.last=0,.loop_begun=0};
if(again>=native_rounds)found_native_loop(context,coroutine,*call);
}else follow(*call,position);
if(position==0)++call->entries;
call->position=position;
if(call->last>0&&position>=call->first&&position<=call->last){
live_depth_=depth;
found_loop(context,coroutine,*call);
loop_.ended=steps_;
}
}

std::uint64_t Watchdog::jump_back(Call& call,std::uint32_t position) const noexcept
{
const std::uint32_t from=call.position;
std::uint64_t before=0;
// The heads between belong to loops within this one, which begin anew in each round.
std::uint32_t count=0;
for(std::uint32_t at=0;at<call.head_count;++at){
const Head& head=call.heads[at];
if(head.position==position)before=head.step;
else if(head.position<position||head.position>from)call.heads[count++]=head;
}
if(count==call.heads.size()){
// The innermost goes, of those that ended before this one as long as there are any.
const auto further=[&](const Head& a,const Head& b){
const bool a_ended=a.from<position;
const bool b_ended=b.from<position;
return a_ended!=b_ended?b_ended:a.position<b.position;
};
*std::max_element(call.heads.begin(),call.heads.end(),further)=call.heads.back();
--count;
}
call.heads[count++]=Head{.position=position,.from=from,.step=steps_};
call.head_count=count;
return before;
}

void Watchdog::follow(Call& call,std::uint32_t position) const noexcept
{
// Takes what lies between two statements that were jumped to and from into the loop. It is a part of the one that went round before, or has it
// within itself, or comes behind it.
const auto went_round=[&](std::uint32_t first,std::uint32_t last,std::uint64_t begun){
if(call.last>0&&first<=call.last&&last>=call.first){
call.first=std::min(call.first,first);
call.last=std::max(call.last,last);
call.loop_begun=std::min(call.loop_begun,begun);
}else{
call.first=first;
call.last=last;
call.loop_begun=begun;
}
};
if(position<=call.position){
call.jumped_to=call.jumped_from>0?std::min(call.jumped_to,position):position;
call.jumped_from=std::max(call.jumped_from,call.position);
const std::uint64_t before=jump_back(call,position);
if(before>0)went_round(position,call.position,before);
}
if(position==call.start&&call.jumped_from>0)went_round(call.jumped_to,call.jumped_from,call.start_step);
}

void Watchdog::begin_loop(std::uint64_t begun) noexcept
{
if(has_loop_&&loop_.begun<begun&&(!has_longest_||loop_.steps()>longest_.steps())){
longest_=loop_;
has_longest_=true;
}
has_loop_=true;
loop_.begun=begun;
loop_.before=0;
}

void Watchdog::found_loop(asIScriptContext& context,asIScriptContext* coroutine,const Call& call) noexcept
{
if(has_loop_&&loop_.place.frames[loop_.place.depth].function==call.function&&loop_.first==call.first&&loop_.last==call.last){
// Again in another call: what was between is not the loop's.
if(call.loop_begun>loop_.ended){
loop_.before=loop_.steps();
loop_.begun=call.loop_begun;
}
return;
}
begin_loop(call.loop_begun);
loop_.first=call.first;
loop_.last=call.last;
// The function is on top of the stack, so it is not empty.
Place& place=loop_.place;
place.depth=read_stack(context,coroutine,place.frames)-1;
Frame& frame=place.frames[place.depth];
place.first=place.last=frame.line;
// The lines from that of the first statement, which has the loop's condition, to the last.
const asDWORD* const code=call.function->GetByteCode();
int row=0;
int first=0;
const asDWORD* at=nullptr;
for(asUINT index=0;call.function->GetLineEntry(index,&row,nullptr,nullptr,&at)>=0;++index){
const std::int64_t position=at-code;
if(position<=call.first)first=row;
else if(position<=call.last){
place.first=std::min(place.first,row);
place.last=std::max(place.last,row);
}
}
if(first>0){
place.first=std::min(place.first,first);
place.last=std::max(place.last,first);
}
frame.line=place.first;
}

void Watchdog::found_native_loop(asIScriptContext& context,asIScriptContext* coroutine,const Call& call) noexcept
{
std::array<Frame,most_frames> frames;
const std::size_t count=read_stack(context,coroutine,frames);
// Without a caller, as for the destructors one collection runs, the loop is nobody's.
if(count<2||count==frames.size())return;
begin_loop(call.begun);
loop_.first=loop_.last=0;
Place& place=loop_.place;
place.frames=frames;
place.depth=count-2;
place.first=place.last=frames[place.depth].line;
loop_.ended=steps_;
// What the called function does says nothing new until the caller goes on, whose depth is not known.
live_depth_=call.depth-1;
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

bool Watchdog::overlap(const Place& a,const Place& b) noexcept
{
return a.frames[a.depth].function==b.frames[b.depth].function&&a.first<=b.last&&a.last>=b.first;
}

std::size_t Watchdog::known_frame(const std::array<Frame,most_frames>& frames,std::size_t count,int grade) const noexcept
{
for(std::size_t at=count;at-->0;){
for(const Place& place:known_){
if(place.grade>=grade&&frames[at].function==place.frames[place.depth].function&&frames[at].line>=place.first&&frames[at].line<=place.last)return at;
}
}
return count;
}

bool Watchdog::at_statement(asIScriptContext& context,asIScriptContext* coroutine) noexcept
{
const std::uint64_t stretch=stretch_.load(std::memory_order_relaxed);
const std::uint64_t asked=asked_.load();
const std::uint64_t check=asked>>phase_bits;
// Of a stretch that is over, or a check that is done meanwhile.
if(check>>check_bits!=stretch||settled_.load(std::memory_order_relaxed)==check<<phase_bits)return false;
// From here on the one whose native call runs context, if there is one. When AngelScript collects garbage as a coroutine has just come to
// its wait, that one calls nothing.
if(coroutine==&context||(coroutine&&coroutine->GetState()!=asEXECUTION_ACTIVE))coroutine=nullptr;
const Phase phase{asked&((1u<<phase_bits)-1)};
if(tracing_){
trace(context,coroutine);
if(back_at_known_){
// The check that began to trace is done, not a later one that is due by now.
tracing_=false;
settled_.store(placed_<<phase_bits,std::memory_order_relaxed);
return false;
}
if(phase!=Phase::deciding)return true;
// A long native call may have brought the stretch to a later one than the check that began to trace.
placed_=check;
decide();
return false;
}
std::array<Frame,most_frames> frames;
const std::size_t count=read_stack(context,coroutine,frames);
if(count==0)return false;
// The innermost function of a stack that is too deep is another one each time, and says nothing about the time they share.
narrow(frames,count==frames.size()?count-1:count,check);
if(phase==Phase::sampling)return false;
const int grade=checks[check&((1u<<check_bits)-1)].grade;
const std::size_t known=known_frame(frames,count,grade);
if(known<count&&(grade==0||(grade<last_grade&&known==count-1))){
settled_.store(check<<phase_bits,std::memory_order_relaxed);
return false;
}
// Of a stack that is too deep, the frame behind the last but one is not the function it calls.
start_trace(known==count||grade==last_grade?0:known+2==frames.size()?frames[known].depth+1:frames[known+1].depth);
from_known_=known<count&&grade==last_grade;
trace(context,coroutine);
if(phase==Phase::tracing)return true;
decide();
return false;
}

void Watchdog::finish() noexcept
{
if(scheduler_.stop_requested())tracing_=false;
else decide();
}

void Watchdog::decide() noexcept
{
tracing_=false;
settled_.store(placed_<<phase_bits,std::memory_order_relaxed);
const Check& due=checks[placed_&((1u<<check_bits)-1)];
const Loop& loop=has_longest_&&longest_.steps()>loop_.steps()?longest_:loop_;
const bool looped=has_loop_&&2*loop.steps()>=steps_&&(loop.place.depth<=place_.depth||!came_back_);
if(!looped&&from_known_)return;
if(looped)place_=loop.place;
else if(came_back_)place_.frames[place_.depth].line=place_.first;
place_.grade=due.grade;
place_.looped=looped;
bool known=false;
bool kept=false;
for(Place& place:known_){
if(overlap(place,place_)){
if(due.grade==0){
known=true;
// One that was reported for longer stays as it is: what it grew by was not.
if(place.grade>0)continue;
place.first=std::min(place.first,place_.first);
place.last=std::max(place.last,place_.last);
}else if(looped?place.looped&&place.first==place_.first:!place.looped){
known=known||place.grade>=due.grade;
kept=true;
place.first=std::min(place.first,place_.first);
place.last=std::max(place.last,place_.last);
place.grade=std::max(place.grade,due.grade);
}
}else if(due.grade==0&&(within(place,place_)||within(place_,place)))known=true;
}
if(known)return;
const Frame& frame=place_.frames[place_.depth];
try{
if(!kept)known_.push_back(place_);
const platform::BrokenPipeHeld held;
diagnostics_.report(ZODIAC_LOG_WARNING,std::string(frame.section?frame.section:"")+":"+std::to_string(frame.line)+": warning: the script ran for more than "+std::to_string(due.limits*limit_ms_)+" ms without wait()");
}
catch(...){
// No memory for it. The next check that is due tries again.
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
