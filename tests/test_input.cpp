// Tests the keyboard without SDL: InputState (core/loop/input_state.hpp) on a clock of the test's own, and the script functions
// (core/loop/keyboard_binding.cpp) through a ScriptRuntime on a window part that delivers the events the script itself orders. What SDL
// makes of real keys is in test_window.
#include "script_fixture.hpp"
#include <core/diagnostics.hpp>
#include <core/loop/input_state.hpp>
#include <core/project_file.hpp>
#include <core/script_runtime.hpp>
#include <platform/clock.hpp>
#include <window/window_part.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

// An array takes the memory for its values from realloc (core/types/heap.hpp). glibc lets a program put its own in front, which refuses
// every call here while g_refuse is set. Elsewhere, and under AddressSanitizer, which has its own in front, the tests that need this are left out.
#if defined(__GLIBC__)&&!defined(__SANITIZE_ADDRESS__)&&!__has_feature(address_sanitizer)
#define ZODIAC_TEST_REFUSES_REALLOC 1
namespace {
bool g_refuse=false;
int g_refused=0;
}
extern "C" void* __libc_realloc(void* block,std::size_t size);
extern "C" void* realloc(void* block,std::size_t size) noexcept
{
if(g_refuse){
++g_refused;
return nullptr;
}
return __libc_realloc(block,size);
}

// A string takes its memory from operator new. This one refuses the allocation of that number, counted from 1; 0 refuses none.
namespace {
int g_refuse_new=0;
}
void* operator new(std::size_t size)
{
if(g_refuse_new>0&&--g_refuse_new==0){
++g_refused;
throw std::bad_alloc();
}
if(void* block=std::malloc(size==0?1:size))return block;
throw std::bad_alloc();
}
#endif

namespace {
namespace fs=std::filesystem;
using zodiac::loop::InputState;
using zodiac::window::InputEvent;
using zodiac::window::WindowPart;
using Kind=InputEvent::Kind;

constexpr std::uint16_t key_a=4;
constexpr std::uint16_t key_b=5;
constexpr std::int64_t ms=1000;

// An InputState with the turns of a loop around it. Starts at an arbitrary moment of the clock.
struct Turns{
InputState input;
std::int64_t now_us=5000*ms;
// Goes on to ms_later and takes in what happened, as of then. Ends the turn before, in which a coroutine ran or not.
void next(std::int64_t ms_later,bool ran=true)
{
input.end_turn(ran);
now_us+=ms_later*ms;
input.begin_turn(now_us);
}
void add(Kind kind,std::uint16_t key=0,std::int64_t ms_ago=0){input.add({kind,key,{},now_us-ms_ago*ms});}
void type(std::string text,std::int64_t ms_ago=0){input.add({Kind::text,0,std::move(text),now_us-ms_ago*ms});}
Turns(){input.begin_turn(now_us);}
};
}

TEST_CASE("a tap shorter than the wait is seen once by key_pressed and once by key_released, and key_down is false")
{
Turns turns;
turns.next(5);
turns.add(Kind::key_down,key_a,4);
turns.add(Kind::key_up,key_a,2);
CHECK_FALSE(turns.input.down(key_a));
CHECK(turns.input.take_pressed(key_a));
CHECK_FALSE(turns.input.take_pressed(key_a));
CHECK(turns.input.take_released(key_a));
CHECK_FALSE(turns.input.take_released(key_a));
CHECK_FALSE(turns.input.take_pressed(key_b));
CHECK_FALSE(turns.input.take_released(key_b));
turns.next(5);
CHECK_FALSE(turns.input.take_pressed(key_a));
CHECK_FALSE(turns.input.take_released(key_a));
}

TEST_CASE("a held key is down until it is released")
{
Turns turns;
turns.add(Kind::key_down,key_a);
CHECK(turns.input.down(key_a));
CHECK_FALSE(turns.input.down(key_b));
turns.next(3000);
CHECK(turns.input.down(key_a));
CHECK_FALSE(turns.input.take_released(key_a));
turns.add(Kind::key_up,key_a);
CHECK_FALSE(turns.input.down(key_a));
CHECK(turns.input.take_released(key_a));
}

TEST_CASE("a press is seen in a loop with two waits per pass")
{
// Only the turns behind the first of the two waits look.
Turns turns;
turns.next(5);
turns.add(Kind::key_down,key_a);
turns.add(Kind::key_up,key_a);
turns.next(5);
CHECK(turns.input.take_pressed(key_a));
CHECK(turns.input.take_released(key_a));
}

TEST_CASE("an unread press and unread text are gone after 500 ms once a turn has offered them")
{
for(const std::int64_t age:{499,500,501}){
CAPTURE(age);
Turns turns;
turns.add(Kind::key_down,key_a);
turns.add(Kind::key_repeat,key_a);
turns.add(Kind::key_up,key_a);
turns.type("a");
turns.next(age);
const bool there=age<=500;
CHECK(turns.input.pressed(key_a)==there);
CHECK(turns.input.repeating(key_a)==there);
CHECK(turns.input.released(key_a)==there);
CHECK(turns.input.take_pressed(key_a)==there);
CHECK(turns.input.take_repeating(key_a)==false);
CHECK(turns.input.take_released(key_a)==there);
CHECK(turns.input.take_text()==(there?"a":""));
}
}

TEST_CASE("the 500 ms count from the event, not from the turn that takes it in")
{
Turns turns;
turns.next(300);
turns.add(Kind::key_down,key_a,300);
turns.add(Kind::key_down,key_b,100);
turns.type("a",300);
turns.type("b",100);
turns.next(300);
CHECK_FALSE(turns.input.take_pressed(key_a));
CHECK(turns.input.take_pressed(key_b));
CHECK(turns.input.take_text()=="b");
}

TEST_CASE("nothing is dropped before a coroutine has run")
{
Turns turns;
turns.next(5);
turns.add(Kind::key_down,key_a);
turns.type("a");
// wait(2000): turns come, for other events, in which nobody runs.
turns.next(1000,false);
turns.add(Kind::key_up,key_a);
turns.next(1000,false);
CHECK(turns.input.pressed(key_a));
CHECK(turns.input.released(key_a));
SUBCASE("the coroutine that runs then can read it")
{
CHECK(turns.input.take_pressed(key_a));
CHECK(turns.input.take_released(key_a));
CHECK(turns.input.take_text()=="a");
}
SUBCASE("behind its turn it is dropped")
{
turns.next(5);
CHECK_FALSE(turns.input.take_pressed(key_a));
CHECK(turns.input.take_text().empty());
// The release happened 1005 ms ago as well.
CHECK_FALSE(turns.input.take_released(key_a));
}
SUBCASE("clear drops it, and the key it holds stays held")
{
turns.add(Kind::key_down,key_b);
turns.input.clear();
CHECK_FALSE(turns.input.take_pressed(key_a));
CHECK_FALSE(turns.input.take_released(key_a));
CHECK_FALSE(turns.input.take_repeating(key_b));
CHECK(turns.input.take_text().empty());
CHECK(turns.input.down(key_b));
turns.next(5);
turns.add(Kind::key_up,key_b);
CHECK(turns.input.take_released(key_b));
}
}

TEST_CASE("a later press lives its own 500 ms")
{
Turns turns;
turns.add(Kind::key_down,key_a);
turns.add(Kind::key_up,key_a);
turns.next(400);
turns.add(Kind::key_down,key_a);
turns.next(400);
CHECK(turns.input.take_pressed(key_a));
CHECK_FALSE(turns.input.take_released(key_a));
}

TEST_CASE("key_repeating reports the press and the repeats, key_pressed only the press")
{
Turns turns;
turns.add(Kind::key_down,key_a);
CHECK(turns.input.take_repeating(key_a));
// It took the press.
CHECK_FALSE(turns.input.take_pressed(key_a));
CHECK_FALSE(turns.input.take_repeating(key_a));
turns.next(5);
turns.add(Kind::key_repeat,key_a);
CHECK_FALSE(turns.input.take_pressed(key_a));
CHECK(turns.input.take_repeating(key_a));
CHECK_FALSE(turns.input.take_repeating(key_a));
turns.add(Kind::key_up,key_a);
// Reading the press takes the repeats that are there with it: they are one hold, which the script has now seen.
turns.next(5);
turns.add(Kind::key_down,key_a);
turns.add(Kind::key_repeat,key_a);
CHECK(turns.input.take_pressed(key_a));
CHECK_FALSE(turns.input.take_repeating(key_a));
// Asking in vain does not.
turns.next(5);
turns.add(Kind::key_repeat,key_a);
CHECK_FALSE(turns.input.take_pressed(key_a));
CHECK(turns.input.take_repeating(key_a));
}

TEST_CASE("losing the focus: every key is up, unread input is dropped, key_released stays false")
{
Turns turns;
turns.add(Kind::key_down,key_a);
turns.next(5);
CHECK(turns.input.down(key_a));
turns.add(Kind::key_down,key_b);
turns.add(Kind::key_repeat,key_b);
turns.type("b");
SUBCASE("the window's library releases the keys itself first")
{
turns.add(Kind::key_up,key_a);
turns.add(Kind::key_up,key_b);
turns.add(Kind::focus_lost);
}
SUBCASE("or not at all")
{
turns.add(Kind::focus_lost);
}
SUBCASE("or late")
{
turns.add(Kind::focus_lost);
turns.add(Kind::key_up,key_a);
turns.next(5);
turns.add(Kind::key_up,key_b);
}
for(const std::uint16_t key:{key_a,key_b}){
CHECK_FALSE(turns.input.down(key));
CHECK_FALSE(turns.input.take_pressed(key));
CHECK_FALSE(turns.input.take_repeating(key));
CHECK_FALSE(turns.input.take_released(key));
}
CHECK(turns.input.take_text().empty());
// Back again: a repeat of a key pressed elsewhere is no press, and neither is letting go of it.
turns.next(5);
turns.add(Kind::focus_gained);
turns.add(Kind::key_repeat,key_a);
CHECK_FALSE(turns.input.down(key_a));
CHECK_FALSE(turns.input.take_repeating(key_a));
turns.add(Kind::key_up,key_a);
CHECK_FALSE(turns.input.take_released(key_a));
turns.add(Kind::key_down,key_a);
CHECK(turns.input.down(key_a));
CHECK(turns.input.take_pressed(key_a));
}

TEST_CASE("what happens behind the return of the focus in the same turn counts")
{
Turns turns;
turns.add(Kind::key_down,key_a);
turns.add(Kind::focus_lost);
turns.add(Kind::focus_gained);
turns.add(Kind::key_down,key_b);
turns.type("b");
CHECK_FALSE(turns.input.take_pressed(key_a));
CHECK(turns.input.take_pressed(key_b));
CHECK(turns.input.down(key_b));
CHECK(turns.input.take_text()=="b");
}

TEST_CASE("typed text is whole, in order, and gone once read")
{
Turns turns;
turns.type("ğüş");
turns.next(5);
turns.type("ıöçİ");
CHECK(turns.input.take_text()=="ğüşıöçİ");
CHECK(turns.input.take_text().empty());
turns.type("");
CHECK(turns.input.take_text().empty());
}

TEST_CASE("unread text stops at 4096 bytes, at a whole character")
{
Turns turns;
SUBCASE("a stuck key")
{
turns.type("a");
for(int i=0;i<100000;++i)turns.type("ş");
const std::string text=turns.input.take_text();
// "a" and 2047 letters of two bytes: one more does not fit.
CHECK(text.size()==4095);
CHECK(text.ends_with("ş"));
// Room again.
turns.type("b");
CHECK(turns.input.take_text()=="b");
}
SUBCASE("what follows a cut text does not close up to it")
{
turns.type(std::string(4095,'a'));
turns.type("ş");
turns.type("b");
CHECK(turns.input.take_text()==std::string(4095,'a'));
}
SUBCASE("one long text is cut")
{
for(const std::string_view letter:{"ab","ş","\xE2\x82\xAC","\xF0\x9F\x98\x80"}){
CAPTURE(letter.size());
std::string text="x";
while(text.size()<=4096)text.append(letter);
turns.type(text);
const std::string kept=turns.input.take_text();
CHECK(kept.size()<=4096);
CHECK(kept.size()+letter.size()>4096);
CHECK(kept==text.substr(0,kept.size()));
if(letter!="ab")CHECK((kept.size()-1)%letter.size()==0);
}
}
SUBCASE("old text makes room")
{
turns.type(std::string(5000,'a'));
turns.next(501);
turns.type("b");
CHECK(turns.input.take_text()=="b");
}
SUBCASE("while a part of a cut text is there, none is added behind the hole")
{
turns.type(std::string(3000,'a'));
turns.next(300);
turns.type(std::string(2000,'b'));
turns.next(300);
turns.type("c");
SUBCASE("until it is read")
{
CHECK(turns.input.take_text()==std::string(1096,'b'));
}
SUBCASE("or old")
{
turns.next(300);
}
turns.type("d");
CHECK(turns.input.take_text()=="d");
}
SUBCASE("clear makes room")
{
turns.type(std::string(5000,'a'));
turns.input.clear();
turns.type("b");
CHECK(turns.input.take_text()=="b");
}
SUBCASE("in a game that never reads, the latest stay")
{
for(int i=0;i<10000;++i){
turns.type(i%2?"a":"b");
turns.next(10);
}
const std::string text=turns.input.take_text();
CHECK(text.size()==50);
CHECK(text.ends_with("ba"));
}
}

TEST_CASE("odd clocks: events of the future, of the distant past, and a clock that goes back")
{
Turns turns;
// No later than the turn that takes it in.
turns.add(Kind::key_down,key_a,-1000000);
turns.type("a",-1000000);
turns.next(501);
CHECK_FALSE(turns.input.take_pressed(key_a));
CHECK(turns.input.take_text().empty());
// Older than the turn by any amount: a script that worked for a minute can still read what happened meanwhile, once.
turns.input.add({Kind::key_down,key_a,{},std::numeric_limits<std::int64_t>::min()});
turns.input.add({Kind::text,0,"a",std::numeric_limits<std::int64_t>::min()});
turns.input.add({Kind::text,0,"b",turns.now_us-60000*ms});
CHECK(turns.input.pressed(key_a));
CHECK(turns.input.take_text()=="ab");
turns.next(1);
CHECK_FALSE(turns.input.take_pressed(key_a));
turns.add(Kind::key_down,key_b);
turns.next(-3000);
CHECK(turns.input.take_pressed(key_b));
}

TEST_CASE("events come out of order in time")
{
Turns turns;
turns.type("a",100);
turns.type("b",400);
turns.next(350);
// b came behind a, so it is no older.
CHECK(turns.input.take_text()=="ab");
}

TEST_CASE("numbers that are no key")
{
Turns turns;
for(const std::uint16_t key:{std::uint16_t{0},std::uint16_t{512},std::uint16_t{65535}}){
CAPTURE(key);
turns.add(Kind::key_down,key);
turns.add(Kind::key_repeat,key);
CHECK_FALSE(turns.input.down(key));
turns.add(Kind::key_up,key);
CHECK_FALSE(turns.input.take_pressed(key));
CHECK_FALSE(turns.input.take_repeating(key));
CHECK_FALSE(turns.input.take_released(key));
}
// The last one there is.
turns.add(Kind::key_down,511);
CHECK(turns.input.down(511));
CHECK(turns.input.take_pressed(511));
}

namespace {
class MemorySink final:public zodiac::DiagnosticSink{
public:
explicit MemorySink(std::vector<std::string>& lines):lines_(lines){}
void write(zodiac_log_level,std::string_view line) noexcept override{lines_.emplace_back(line);}
private:
std::vector<std::string>& lines_;
};

std::vector<InputEvent> g_events;
std::string g_notes;
int g_parts=0;
// How many events the list of the last poll had memory for as it came.
std::size_t g_room=0;

// Unless 0, how long a sleep lasts at most, as if something the game does not ask for ended it.
std::int64_t g_longest_sleep_us=0;

// Delivers g_events at the next turn. A sleep ends at its deadline, or after g_longest_sleep_us.
class OrderedPart final:public WindowPart{
public:
OrderedPart(){++g_parts;}
std::expected<void,std::string> show(std::string_view) override
{
open_=true;
return {};
}
void close() noexcept override{open_=false;}
bool is_open() const noexcept override{return open_;}
bool is_active() const noexcept override{return true;}
std::string clipboard_text() override{return {};}
bool set_clipboard_text(const std::string&) override{return true;}
void poll(std::vector<InputEvent>& out) override
{
g_room=out.capacity();
out.insert(out.end(),g_events.begin(),g_events.end());
g_events.clear();
}
void sleep_until(std::int64_t deadline_us) noexcept override
{
if(g_longest_sleep_us!=0)deadline_us=std::min(deadline_us,zodiac::platform::monotonic_us()+g_longest_sleep_us);
sleeper_.sleep_until(deadline_us);
}
void wake() noexcept override{sleeper_.wake();}
private:
zodiac::platform::Sleeper sleeper_;
bool open_=false;
};
std::unique_ptr<WindowPart> make_ordered_part(){return std::make_unique<OrderedPart>();}

void order(Kind kind,int key,std::string text={}){g_events.push_back({kind,static_cast<std::uint16_t>(key),std::move(text),zodiac::platform::monotonic_us()});}
void press(int key){order(Kind::key_down,key);}
void repeat(int key){order(Kind::key_repeat,key);}
void let_go(int key){order(Kind::key_up,key);}
void type(const zodiac::String& text){order(Kind::text,0,std::string(text.bytes()));}
void lose_focus(){order(Kind::focus_lost,0);}
void note(const zodiac::String& text){g_notes.append(text.bytes()).push_back('\n');}

struct Played{
int build=-1;
int run=-1;
std::string lines;
std::string notes;
};
Played play(std::string_view script,const std::vector<std::string>& exclude={},zodiac::window::WindowPartFactory part=make_ordered_part)
{
const fs::path folder=zodiac_test::unique_temp_folder();
fs::create_directories(folder);
{
std::ofstream out(folder/"main.zs",std::ios::binary);
out<<script;
REQUIRE(out.good());
}
Played played;
g_events.clear();
g_notes.clear();
g_parts=0;
g_longest_sleep_us=0;
std::vector<std::string> lines;
{
zodiac::Project project;
project.root=folder;
project.main_script=folder/"main.zs";
project.name="input_test";
project.core_exclude=exclude;
zodiac::Diagnostics diagnostics;
diagnostics.add_sink(std::make_unique<MemorySink>(lines));
zodiac::ScriptRuntime runtime(diagnostics,zodiac::ModuleSearchPaths{});
runtime.set_window_part(part);
asIScriptEngine* const engine=runtime.host().engine();
const auto function=[engine](const char* declaration,const asSFuncPtr& pointer){REQUIRE(engine->RegisterGlobalFunction(declaration,pointer,asCALL_CDECL)>=0);};
function("void press(int key)",asFUNCTION(press));
function("void repeat(int key)",asFUNCTION(repeat));
function("void let_go(int key)",asFUNCTION(let_go));
function("void type(const string&in text)",asFUNCTION(type));
function("void lose_focus()",asFUNCTION(lose_focus));
function("void note(const string&in text)",asFUNCTION(note));
function("void longest_sleep(int ms)",asFUNCTION(+[](int milliseconds){g_longest_sleep_us=milliseconds*ms;}));
#if defined(ZODIAC_TEST_REFUSES_REALLOC)
function("void refuse_memory(bool refuse)",asFUNCTION(+[](bool refuse){g_refuse=refuse;}));
function("void refuse_new(int number)",asFUNCTION(+[](int number){g_refuse_new=number;}));
#endif
played.build=runtime.build(project);
if(played.build==0)played.run=runtime.run();
}
for(const std::string& line:lines)played.lines.append(line).push_back('\n');
played.notes=g_notes;
std::error_code error;
fs::remove_all(folder,error);
return played;
}
// What the scripts below say with: a word for each true answer.
constexpr std::string_view helpers=R"(
string list(array<int>@ keys){string text;foreach(int key:keys)text+=(text==""?"":" ")+key;return "["+text+"]";}
// Uses up what it shows, so the repeats of a key that was pressed are shown as its press alone.
string all(){return list(keys_pressed())+list(keys_repeating())+list(keys_released())+list(keys_down());}
string yes(bool answer){return answer?"yes":"no";}
)";
Played play_with_helpers(std::string_view script,const std::vector<std::string>& exclude={}){return play(std::string(script)+std::string(helpers),exclude);}
}

TEST_CASE("scripts read a tap, a hold and a release")
{
const Played played=play_with_helpers(R"(void main()
{
show_window("t");
press(KEY_LEFT);
let_go(KEY_LEFT);
press(KEY_LSHIFT);
wait(1);
note(yes(key_down(KEY_LEFT))+yes(key_up(KEY_LEFT))+yes(key_pressed(KEY_LEFT))+yes(key_pressed(KEY_LEFT))+yes(key_released(KEY_LEFT))+yes(key_released(KEY_LEFT)));
note(yes(key_down(KEY_LSHIFT))+yes(key_up(KEY_LSHIFT))+yes(key_repeating(KEY_LSHIFT))+yes(key_repeating(KEY_LSHIFT))+yes(key_pressed(KEY_LSHIFT)));
repeat(KEY_LSHIFT);
wait(1);
note(yes(key_pressed(KEY_LSHIFT))+yes(key_repeating(KEY_LSHIFT))+yes(key_repeating(KEY_LSHIFT)));
}
)");
INFO(played.lines);
CHECK(played.run==0);
CHECK(played.notes=="noyesyesnoyesno\nyesnoyesnono\nnoyesno\n");
}

TEST_CASE("reading a press uses it up for every coroutine")
{
const Played played=play_with_helpers(R"(int seen=0;
void look(){while(true){if(key_pressed(KEY_SPACE))seen++;wait(1);}}
void main()
{
show_window("t");
coroutine a(look);
coroutine b(look);
wait(5);
press(KEY_SPACE);
wait(20);
note(seen+"");
}
)");
INFO(played.lines);
CHECK(played.notes=="1\n");
}

TEST_CASE("a press during a long wait is there when it ends, and clear_input drops it")
{
const Played played=play_with_helpers(R"(void main()
{
show_window("t");
for(int i=0;i<2;++i)
{
press(KEY_RETURN);
type("a");
wait(700);
if(i==1)clear_input();
note(yes(key_pressed(KEY_RETURN))+yes(key_down(KEY_RETURN))+get_characters());
let_go(KEY_RETURN);
wait(1);
clear_input();
}
}
)");
INFO(played.lines);
CHECK(played.notes=="yesyesa\nnoyes\n");
}

TEST_CASE("the turns of a long wait in which no coroutine runs do not count as a chance to read")
{
const Played played=play_with_helpers(R"(void main()
{
show_window("t");
longest_sleep(50);
press(KEY_RETURN);
let_go(KEY_RETURN);
type("a");
wait(800);
note(yes(key_pressed(KEY_RETURN))+yes(key_released(KEY_RETURN))+get_characters());
}
)");
INFO(played.lines);
CHECK(played.notes=="yesyesa\n");
}

TEST_CASE("a key nobody asked about does not open a menu later")
{
const Played played=play_with_helpers(R"(void main()
{
show_window("t");
press(KEY_RETURN);
type("a");
for(int i=0;i<60;++i)wait(10);
note(yes(key_pressed(KEY_RETURN))+yes(key_down(KEY_RETURN))+"["+get_characters()+"]");
}
)");
INFO(played.lines);
CHECK(played.notes=="noyes[]\n");
}

TEST_CASE("the Enter that closes a menu does nothing in the loop behind it")
{
const Played played=play_with_helpers(R"(void menu()
{
press(KEY_RETURN);
while(true)
{
wait(1);
if(key_pressed(KEY_RETURN))
{
note("chosen");
return;
}
}
}
void main()
{
show_window("t");
menu();
for(int i=0;i<10;++i)
{
if(key_pressed(KEY_RETURN)||key_repeating(KEY_RETURN))note("again");
wait(1);
}
let_go(KEY_RETURN);
wait(1);
note(yes(key_released(KEY_RETURN)));
}
)");
INFO(played.lines);
CHECK(played.notes=="chosen\nyes\n");
}

TEST_CASE("losing the focus reaches the scripts, and so does closing the window")
{
const Played played=play_with_helpers(R"(void main()
{
show_window("t");
press(KEY_A);
type("a");
wait(1);
note(list(keys_down()));
lose_focus();
let_go(KEY_A);
wait(1);
note(all()+get_characters());
press(KEY_B);
type("b");
wait(1);
note(list(keys_down()));
close_window();
note(all()+get_characters()+yes(key_up(KEY_B)));
show_window("u");
note(all()+get_characters());
let_go(KEY_B);
repeat(KEY_B);
wait(1);
note(all()+get_characters());
}
)");
INFO(played.lines);
CHECK(played.notes=="[4]\n[][][][]\n[5]\n[][][][]yes\n[][][][]\n[][][][]\n");
}

TEST_CASE("the keys_ lists use up what they return, and keys_down nothing")
{
const Played played=play_with_helpers(R"(void main()
{
show_window("t");
press(KEY_ENDCALL);
press(KEY_B);
press(KEY_A);
press(KEY_C);
repeat(KEY_A);
let_go(KEY_B);
wait(1);
note(list(keys_down())+list(keys_down()));
note(yes(key_pressed(KEY_C)));
note(list(keys_pressed())+list(keys_pressed()));
note(yes(key_pressed(KEY_A))+yes(key_repeating(KEY_A))+list(keys_repeating()));
note(list(keys_released())+list(keys_released())+yes(key_released(KEY_B)));
repeat(KEY_A);
press(KEY_B);
wait(1);
note(list(keys_repeating())+list(keys_repeating())+yes(key_pressed(KEY_B))+yes(key_repeating(KEY_A)));
note(list(keys_down()));
}
)");
INFO(played.lines);
CHECK(played.notes=="[4 6 290][4 6 290]\nyes\n[4 5 290][]\nnono[]\n[5][]no\n[4 5][]nono\n[4 5 6 290]\n");
}

TEST_CASE("the lists know every key there is, also those without a name")
{
const Played played=play_with_helpers(R"(void main()
{
show_window("t");
press(1);
press(291);
press(511);
wait(1);
note(list(keys_down())+list(keys_pressed()));
repeat(511);
wait(1);
note(list(keys_repeating()));
let_go(1);
let_go(511);
wait(1);
note(list(keys_released())+list(keys_down()));
}
)");
INFO(played.lines);
CHECK(played.notes=="[1 291 511][1 291 511]\n[511]\n[1 511][291]\n");
}

TEST_CASE("a list leaves behind what asking for each of its keys leaves")
{
struct Pair{
std::string list;
std::string one;
};
for(const Pair& pair:{Pair{"keys_pressed","key_pressed"},{"keys_repeating","key_repeating"},{"keys_released","key_released"},{"keys_down","key_down"}}){
CAPTURE(pair.list);
// Every mixture of a press, a repeat and a release that nobody has read.
const std::string before=R"(void main()
{
show_window("t");
press(KEY_A);
press(KEY_B);
repeat(KEY_B);
press(KEY_C);
let_go(KEY_C);
press(KEY_D);
press(KEY_E);
wait(1);
key_pressed(KEY_D);
key_pressed(KEY_E);
repeat(KEY_D);
repeat(KEY_E);
let_go(KEY_E);
wait(1);
)";
const std::string after=R"(for(int key=4;key<9;++key)note(yes(key_pressed(key))+yes(key_repeating(key))+yes(key_released(key))+yes(key_down(key)));
}
)";
const Played list=play_with_helpers(before+pair.list+"();\n"+after);
const Played one=play_with_helpers(before+"for(int key=0;key<512;++key)"+pair.one+"(key);\n"+after);
INFO(list.lines);
CHECK(list.run==0);
CHECK_FALSE(list.notes.empty());
CHECK(list.notes==one.notes);
}
}

TEST_CASE("calls whose answer nobody takes throw away what is unread")
{
const Played played=play_with_helpers(R"(void main()
{
show_window("t");
press(KEY_A);
repeat(KEY_A);
press(KEY_B);
let_go(KEY_B);
type("ab");
wait(1);
keys_pressed();
keys_released();
get_characters();
note(all()+"["+get_characters()+"]");
}
)");
INFO(played.lines);
CHECK(played.lines.empty());
CHECK(played.notes=="[][][][4][]\n");
}

TEST_CASE("scripts written for NVGT keep keys in int, uint, arrays and dictionaries")
{
const Played played=play_with_helpers(R"(const uint KEY_PRIOR=KEY_PAGEUP;
int[] keylist;
key_code[] choices={KEY_A,KEY_B};
bool kp(int key){return key_pressed(key);}
bool key_repeating(int key,int repeat_delay,int prerepeat_delay){return key_repeating(key)&&repeat_delay<prerepeat_delay;}
void send()
{
press(KEY_PAGEUP);
press(KEY_A);
press(KEY_B);
wait(1);
}
void main()
{
show_window("t");
send();
note(yes(kp(KEY_A))+yes(key_pressed(KEY_PRIOR))+yes(key_repeating(KEY_B,50,500)));
send();
int[] keys=keys_pressed();
note(list(keys));
send();
keylist=keys_pressed();
note(list(keylist));
send();
note(""+keys_pressed()[0]);
send();
int[]@ handle=keys_repeating();
note(list(handle));
send();
for(int i=0;i<choices.length();i++)note(yes(key_pressed(choices[i]))+yes(key_down(choices[i]))+yes(key_up(choices[i])));
uint code=KEY_PAGEUP;
note(yes(key_down(code))+yes(key_pressed(code)));
dictionary names={{"up",KEY_PAGEUP}};
int found;
names.get("up",found);
note(yes(key_down(found))+yes(key_down(int(names["up"]))));
key_code named=KEY_A;
int number=named;
note(yes(key_down(named))+number);
let_go(KEY_A);
wait(1);
note(list(keys_released())+yes(keys_down().length()==2));
}
)");
INFO(played.lines);
CHECK(played.lines.empty());
CHECK(played.run==0);
CHECK(played.notes=="yesyesyes\n[4 5 75]\n[4 5 75]\n4\n[4 5 75]\nyesyesno\nyesyesno\nyesyes\nyesyes\nyes4\n[4]yes\n");
}

#if defined(ZODIAC_TEST_REFUSES_REALLOC)
TEST_CASE("a list that gets no memory uses nothing up")
{
for(const std::string& call:{std::string("keys_pressed"),std::string("keys_repeating"),std::string("keys_released"),std::string("keys_down")}){
CAPTURE(call);
g_refused=0;
const Played played=play_with_helpers("void main(){show_window(\"t\");press(KEY_A);press(KEY_B);repeat(KEY_B);let_go(KEY_B);wait(1);"
"try{refuse_memory(true);"+call+"();refuse_memory(false);note(\"made\");}catch{refuse_memory(false);note(exception_info());}"
"note(yes(key_released(KEY_B))+yes(key_pressed(KEY_A))+yes(key_repeating(KEY_B))+list(keys_down()));}");
INFO(played.lines);
INFO(played.notes);
g_refuse=false;
CHECK(g_refused>0);
CHECK(played.notes.find("out of memory")!=std::string::npos);
CHECK(played.notes.ends_with("\nyesyesyes[4]\n"));
}
}

TEST_CASE("get_characters that gets no memory leaves the text")
{
// Too long for the blocks of up to 4096 bytes that strings keep for the next one, and just within text_limit. The bad byte makes the
// function build the text a second time.
std::string typed;
for(int i=0;i<2045;++i)typed+="ş";
bool made=false;
int refusals=0;
for(int number=1;number<100&&!made;++number){
CAPTURE(number);
g_refused=0;
const Played played=play_with_helpers("void main(){show_window(\"t\");type(\""+typed+"\\xFF\");wait(1);"
"try{refuse_new("+std::to_string(number)+");int length=get_characters().length();refuse_new(0);note(\"made \"+length);}catch{refuse_new(0);note(exception_info());}"
"note(get_characters());}");
g_refuse_new=0;
INFO(played.lines);
INFO(played.notes);
CHECK(played.run==0);
made=g_refused==0;
refusals+=g_refused;
if(made){
CHECK(played.notes=="made 2046\n\n");
}else{
CHECK(played.notes.find("out of memory")!=std::string::npos);
CHECK(played.notes.ends_with("\n"+typed+"\xEF\xBF\xBD\n"));
}
}
CHECK(made);
CHECK(refusals>=2);
}
#endif

TEST_CASE("get_characters returns Turkish text whole and then empty")
{
const Played played=play_with_helpers(R"(void main()
{
show_window("t");
type("ğüşı");
type("öçİ");
wait(1);
string text=get_characters();
note(text+text.length());
note("["+get_characters()+"]");
type("a\xFF");
wait(1);
note(get_characters());
}
)");
INFO(played.lines);
CHECK(played.notes=="ğüşıöçİ7\n[]\na\xEF\xBF\xBD\n");
}

TEST_CASE("a key value outside the enum is false, and without a window everything is false or empty")
{
const std::string check="string odd(){string text;array<int> odd={-1,0,512,100000,2147483647,-2147483647-1,65536+4,4-65536};foreach(int key:odd)text+=yes(key_pressed(key))+yes(key_repeating(key))+yes(key_released(key))+yes(key_down(key))+yes(key_up(key));return text;}\n";
std::string answer;
for(int i=0;i<8;++i)answer+="nonononoyes";
const Played played=play_with_helpers(check+"void main(){note(odd()+all()+get_characters()+yes(key_up(KEY_A)));clear_input();show_window(\"t\");press(0);press(512);press(-1);press(4);wait(1);note(odd()+all());}");
INFO(played.lines);
// The last two would be the 4 if only their low 16 bits counted.
CHECK(played.notes==answer+"[][][][]yes\n"+answer+"[4][][][4]\n");
// A global's first value is worked out before main(), and in a build.
const Played early=play_with_helpers("string g_all=all()+yes(key_down(KEY_A)||key_pressed(KEY_A)||key_repeating(KEY_A)||key_released(KEY_A))+get_characters();\nvoid main(){note(g_all);}\n");
INFO(early.lines);
CHECK(early.notes=="[][][][]no\n");
CHECK(g_parts==0);
}

TEST_CASE("a long burst in one turn is taken in whole, and its memory given back")
{
const Played played=play_with_helpers(R"(void main()
{
show_window("t");
for(int i=0;i<70000;++i)
{
press(KEY_A);
let_go(KEY_A);
type("ş");
}
press(KEY_B);
wait(1);
note(all());
note(get_characters().length()+"");
wait(1);
}
)");
INFO(played.lines);
CHECK(played.notes=="[4 5][][4][5]\n2048\n");
CHECK(g_room<=256);
}

TEST_CASE("the keyboard functions are there only in a game that keeps the window and the keyboard")
{
const std::string script="void main(){key_pressed(KEY_A);}";
CHECK(play(script).build==0);
for(const std::vector<std::string>& exclude:{std::vector<std::string>{"keyboard"},{"window"},{"window","keyboard"}}){
CAPTURE(exclude.size());
const Played played=play(script,exclude);
CHECK(played.build==1);
CHECK(played.lines.find("key_pressed")!=std::string::npos);
// The names are free for the script itself then.
CHECK(play("enum key_code{KEY_A}\nbool key_pressed(key_code key){return true;}\nint main(){return key_pressed(KEY_A)?7:0;}",exclude).run==7);
}
CHECK(play(script,{},nullptr).build==1);
// Without the keyboard, the window works, and its keys are nobody's.
const Played window=play("void main(){show_window(\"t\");press(4);type(\"a\");wait(1);note(is_window_active()?\"open\":\"none\");}",{"keyboard"});
INFO(window.lines);
CHECK(window.notes=="open\n");
}

TEST_CASE("the names of the keys a game uses most")
{
const Played played=play(R"(void main()
{
note(int(KEY_LEFT)+" "+int(KEY_RIGHT)+" "+int(KEY_UP)+" "+int(KEY_DOWN)+" "+int(KEY_RETURN)+" "+int(KEY_NUMPAD_ENTER)+" "+int(KEY_ESCAPE)+" "+int(KEY_SPACE));
note(int(KEY_D)+" "+int(KEY_S)+" "+int(KEY_H)+" "+int(KEY_R)+" "+int(KEY_F1)+" "+int(KEY_BACK)+" "+int(KEY_TAB)+" "+int(KEY_LSHIFT)+" "+int(KEY_RALT));
}
)");
INFO(played.lines);
CHECK(played.notes=="80 79 82 81 40 88 41 44\n7 22 11 21 58 42 43 225 230\n");
}
