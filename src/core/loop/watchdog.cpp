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
// How long a check traces, in halves of the limit.
constexpr std::int64_t trace_halves=1;
constexpr std::int64_t graded_trace_halves=8;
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
const std::int64_t traced_us=(checks[check_].grade>0?graded_trace_halves:trace_halves)*limit_us/2;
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
const auto read=[&](asIScriptContext& from){
for(asUINT level=from.GetCallstackSize();level-->0;){
// Between a function and one that native code calls back is a frame that names the native function, or nothing.
const asIScriptFunction* const function=from.GetFunction(level);
if(!function||function->GetFuncType()!=asFUNC_SCRIPT)continue;
if(count<frames.size())++count;
Frame& frame=frames[count-1];
frame.function=function;
frame.section=nullptr;
frame.line=from.GetLineNumber(level,nullptr,&frame.section);
}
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

void Watchdog::start_trace() noexcept
{
tracing_=true;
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
asIScriptFunction* function=nullptr;
asDWORD position=0;
context.GetCallStateRegisters(0,nullptr,&function,&position,nullptr,nullptr);
if(!function)return;
while(call_count_>0&&calls_[call_count_-1].depth>depth)--call_count_;
// A native loop ends with the next statement of whoever called it, and a loop with the return of its function.
live_depth_=no_depth;
Call* call=call_count_>0&&calls_[call_count_-1].depth==depth?&calls_[call_count_-1]:nullptr;
std::uint32_t again=0;
std::uint64_t begun=steps_;
if(call){
if(call->function!=function)call=nullptr;
else if(position==0&&(call->position>0||call->entries>=2)){
again=call->again+1;
begun=call->begun;
call=nullptr;
}
if(!call)--call_count_;
}
if(!call){
if(call_count_==calls_.size()){
// Deeper than there is room for: the outer half is seen anew when the script comes back to it.
std::copy(calls_.begin()+calls_.size()/2,calls_.end(),calls_.begin());
call_count_-=calls_.size()/2;
}
call=&calls_[call_count_++];
*call=Call{.depth=depth,.function=function,.position=position,.entries=0,.again=again,.begun=begun,.seen={},.steps={},.jump_to=0,.jump_from=0,.first=0,.last=0,.loop_begun=0};
if(again>=native_rounds)found_native_loop(context,coroutine,*call);
}else{
if(position<=call->position){
call->jump_to=position;
call->jump_from=call->position;
}
if(call->jump_from>0&&call->seen[position%call->seen.size()]==position){
// The statement comes again: the jump back is a loop's. It is a part of the one that went round before, or has it within itself, or comes
// behind it.
const std::uint64_t before=call->steps[position%call->steps.size()];
if(call->last>0&&call->jump_to<=call->last&&call->jump_from>=call->first){
call->first=std::min(call->first,call->jump_to);
call->last=std::max(call->last,call->jump_from);
call->loop_begun=std::min(call->loop_begun,before);
}else{
call->first=call->jump_to;
call->last=call->jump_from;
call->loop_begun=before;
}
}
}
if(position==0)++call->entries;
call->position=position;
call->seen[position%call->seen.size()]=position;
call->steps[position%call->steps.size()]=steps_;
if(call->last>0&&position>=call->first&&position<=call->last){
live_depth_=depth;
found_loop(context,coroutine,*call);
loop_.ended=steps_;
}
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

bool Watchdog::is_at_known(const std::array<Frame,most_frames>& frames,std::size_t count,int grade) const noexcept
{
for(const Place& place:known_){
if(place.grade<grade)continue;
// Any function on the stack at a check that reports what is new, the innermost at a graded one.
for(std::size_t at=grade>0?count-1:0;at<count;++at){
if(frames[at].function==place.frames[place.depth].function&&frames[at].line>=place.first&&frames[at].line<=place.last)return true;
}
}
return false;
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
if(is_at_known(frames,count,checks[check&((1u<<check_bits)-1)].grade)){
settled_.store(check<<phase_bits,std::memory_order_relaxed);
return false;
}
start_trace();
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
if(has_loop_&&2*loop.steps()>=steps_&&(loop.place.depth<=place_.depth||!came_back_))place_=loop.place;
else if(came_back_)place_.frames[place_.depth].line=place_.first;
place_.grade=due.grade;
bool known=false;
bool kept=false;
for(Place& place:known_){
if(overlap(place,place_)){
known=known||place.grade>=due.grade;
kept=true;
place.first=std::min(place.first,place_.first);
place.last=std::max(place.last,place_.last);
place.grade=std::max(place.grade,due.grade);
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
