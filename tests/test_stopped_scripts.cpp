// Tests that a script that ends at any place has destroyed every object it made, each once: aborted, as by exit(), coroutine.cancel or a stop of
// the game, interrupted, as by the watchdog or a signal, or by an exception of a native function or of its own. Every script here is run again
// and again, and each time ends one step later. A step is taken in every function, constructor and destructor. The last time it runs to its end.
// The same with an execution that is suspended there and goes on, which must not change anything.
// - Destructors that run because of an early return, break or continue (cmake/patches/angelscript-early-exit.patch).
// Each script runs from source, from bytecode and from bytecode without debug info, as a release has it, with and without the engine's line cues.
// CI also runs this test under AddressSanitizer (ci.yml), which reports a double destruction, a leak or a freed object used again.
#include "script_fixture.hpp"
#include <new>
#include <string>
#include <string_view>
#include <vector>

using zodiac_test::ScriptFixture;

namespace {
enum class Ending{abort,interrupt,native_exception,thrown,suspend};
constexpr Ending endings[]={Ending::abort,Ending::interrupt,Ending::native_exception,Ending::thrown,Ending::suspend};
struct World{
// How many steps are left until the script ends, and in which way.
int left=0;
Ending ending=Ending::abort;
// How many objects of the native value type mark are alive. Every thing, a class of the script, has one: an interrupt can end the script's
// destructor of a thing before its first statement, so that could not count.
int marks=0;
// What went wrong, such as an object destroyed twice.
std::string wrong;
};
World world;

void interrupted(asIScriptContext*)
{
asInterruptScripts(nullptr);
asAbortScripts();
}
// True when the script has to throw by itself.
bool step()
{
if(--world.left!=0)return false;
asIScriptContext* const context=asGetActiveContext();
if(!context)return false;
switch(world.ending){
case Ending::abort:context->Abort();return false;
case Ending::interrupt:asInterruptScripts(interrupted);return false;
case Ending::native_exception:context->SetException("raised");return false;
case Ending::thrown:return true;
case Ending::suspend:if(!context->IsNested())context->Suspend();return false;
}
return false;
}
// A value type, on the script's stack, that knows whether it is alive.
struct Mark{
static constexpr unsigned alive=0xA11F0E5U;
unsigned state=alive;
int number;
explicit Mark(int which):number(which){++world.marks;}
Mark(const Mark& other):number(other.number)
{
other.verify("copied");
++world.marks;
}
Mark& operator=(const Mark& other)
{
verify("assigned to");
other.verify("assigned");
number=other.number;
return *this;
}
// The last destructor of a clean-up is often this one, so the script can end in it. Native destructors raise no exceptions, though: the engine
// takes a native function that did for one that has not done its work.
~Mark()
{
verify("destroyed");
state=0;
--world.marks;
if(world.ending!=Ending::native_exception&&world.ending!=Ending::thrown)step();
}
void verify(const char* use) const
{
if(state!=alive)world.wrong.append("a dead mark is ").append(use).append("; ");
}
};
constexpr std::string_view prelude=R"(
void tick(){if(step())throw("thrown");}
bool yes(){tick();return true;}
bool no(){tick();return false;}
int number(int n){tick();return n;}
class thing{
int n;
mark counted=mark(9);
thing(){n=0;tick();}
thing(int k){n=k;tick();}
thing(const thing&in o){n=o.n;tick();}
thing& opAssign(const thing&in o){tick();n=o.n;return this;}
~thing(){tick();}
}
thing make_thing(int n){tick();return thing(n);}
mark make_mark(int n){thing a(n);mark b(n);tick();return b;}
string text(int n){thing a(n);tick();return "a text that is long enough that it is on the heap "+n;}
)";
struct Forms{
ScriptFixture fixture;
std::vector<asIScriptModule*> modules;
explicit Forms(bool line_cues)
{
asIScriptEngine* const engine=fixture.engine;
REQUIRE(engine->SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES,!line_cues)>=0);
REQUIRE(engine->RegisterObjectType("mark",sizeof(Mark),asOBJ_VALUE|asOBJ_APP_CLASS_CDAK|asOBJ_APP_CLASS_ALLINTS)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f()",asFUNCTION(+[](void* place){new(place) Mark(0);}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f(int)",asFUNCTION(+[](int number,void* place){new(place) Mark(number);}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f(const mark&in)",asFUNCTION(+[](const Mark& other,void* place){new(place) Mark(other);}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_DESTRUCT,"void f()",asFUNCTION(+[](Mark* object){object->~Mark();}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectMethod("mark","mark &opAssign(const mark&in)",asMETHODPR(Mark,operator=,(const Mark&),Mark&),asCALL_THISCALL)>=0);
REQUIRE(engine->RegisterObjectProperty("mark","const int number",asOFFSET(Mark,number))>=0);
REQUIRE(engine->RegisterGlobalFunction("bool step()",asFUNCTION(step),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void same(const string&in,const string&in)",asFUNCTION(+[](const zodiac::String& a,const zodiac::String& b){if(a!=b)world.wrong.append(a.bytes()).append(" and not ").append(b.bytes()).append("; ");}),asCALL_CDECL)>=0);
}
// Runs every function whose name begins with "t_" to its end, and before that to each of its steps in every way.
void run_all(const std::string& body)
{
modules=zodiac_test::compile_in_every_form(fixture.engine,fixture.messages,std::string(prelude)+body);
for(asIScriptModule* module:modules){
int functions=0;
for(asUINT place=0;place<module->GetFunctionCount();++place){
asIScriptFunction* const function=module->GetFunctionByIndex(place);
if(!std::string_view(function->GetName()).starts_with("t_"))continue;
++functions;
for(const Ending ending:endings)
for(int steps=1;run(function,ending,steps);++steps);
}
CHECK(functions>0);
}
}
// False when the script reached its end before the step.
bool run(asIScriptFunction* function,Ending ending,int steps)
{
// What the script's global variables hold is alive all the time.
const int marks=world.marks;
world.left=steps;
world.ending=ending;
world.wrong.clear();
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(function)>=0);
int result=context->Execute();
const bool reached=world.left<=0;
while(result==asEXECUTION_SUSPENDED)result=context->Execute();
asInterruptScripts(nullptr);
world.left=0;
context->Release();
fixture.engine->GarbageCollect(asGC_FULL_CYCLE);
if(world.marks!=marks||!world.wrong.empty()||(!reached&&result!=asEXECUTION_FINISHED))
FAIL_CHECK(std::string(function->GetModuleName()),": ",std::string(function->GetName())," ended in way ",static_cast<int>(ending)," at step ",steps," with ",result,": ",world.marks-marks," marks too many; ",world.wrong);
world.marks=marks;
return reached;
}
};
// Runs the functions of the script in every form. Where the script says $1, a thing t1 and a mark m1 are declared, in either order, so that each
// is once the last one to be destroyed.
void run_all(const std::string& script)
{
for(const bool line_cues:{true,false})
for(const bool thing_first:{true,false}){
std::string body;
for(std::size_t at=0;at<script.size();++at){
if(script[at]!='$'){
body.append(1,script[at]);
continue;
}
const std::string n(1,script[++at]);
const std::string thing="thing t"+n+"("+n+");";
const std::string mark="mark m"+n+"("+n+");";
body.append(thing_first?thing+mark:mark+thing);
}
Forms(line_cues).run_all(body);
}
}
}

TEST_CASE("a script that ends in a destructor of an early return has destroyed everything once")
{
run_all(R"(
void t_if(){$1string s=text(1);if(yes())return;tick();}
void t_if_with_objects(){$1string s=text(1);$2if(yes()){$3return;}tick();}
void t_last(){$1return;}
void t_last_of_a_block(){$1{$2return;}}
void t_both_branches(){$1if(yes()){$2return;}else{$3return;}}
void t_return_within_blocks(){$1{$2if(no())return;}tick();}
void t_deeper(){$1{$2if(no()){$3return;}}tick();}
void t_else(){$1{$2if(yes()){}else{$3return;}}tick();}
void t_blocks_that_end_together(){$1{$2{$3{$4}}}}
void t_blocks_one_after_the_other(){$1{$2if(no())return;}{$3if(no())return;}{$4if(yes())return;}}
void parameters(thing a,mark b,string c,thing d){$1return;}
void more_parameters(thing a,mark b,string c){$1if(yes())return;$2return;}
void parameters_without_return(thing a,mark b){$1if(no())return;$2}
void t_parameters(){parameters(thing(1),make_mark(1),text(1),make_thing(1));more_parameters(make_thing(1),mark(1),text(2));parameters_without_return(make_thing(1),mark(1));}
void t_try(){$1try{$2tick();if(yes())return;}catch{$3tick();return;}}
class owner{
thing t;
mark m;
owner(){m=make_mark(1);$1if(yes())return;tick();}
mark get(){$1return m;}
int opIndex(int i){$1if(yes())return m1.number;return 0;}
}
void t_constructor_and_methods(){owner a;mark m=a.get();int i=a[1];}
)");
}

TEST_CASE("a script that ends in a destructor of a break or a continue has destroyed everything once")
{
run_all(R"(
void t_for(){$1for(int i=0;i<3;i++){$2string s=text(2);if(number(i)==1)break;$3if(number(i)==0)continue;tick();}tick();}
void t_break_at_the_end(){$1while(yes()){$2break;}$3}
void t_nothing_behind(){while(yes()){$1{$2break;}}}
void t_do(){int i=0;do{$1{$2if(yes())continue;}}while(number(++i)<2);$3}
void t_continue_at_the_end(){for(int i=0;i<2;i++){$1continue;}$2}
void t_every_kind(){$1for(int i=0;i<2;i++){$2if(no())return;if(no())break;if(no())continue;{$3if(no())return;if(no())break;if(no())continue;}}tick();}
void t_switch(){for(int i=0;i<4;i++){$1switch(number(i)){case 0:{$2break;}case 1:{$2tick();}case 2:{$2thing u(1);continue;}default:{$2break;}}}}
void t_foreach(){array<int> a={1,2,3};foreach(int i:a){$1if(number(i)==2)break;if(number(i)==1)continue;tick();}$2}
void t_try(){for(int i=0;i<3;i++){$1try{$2if(number(i)==0)continue;break;}catch{$3tick();continue;}}$4}
)");
}

TEST_CASE("a script that ends in a destructor behind the value it returns has destroyed that as well")
{
run_all(R"(
mark a_mark(){$1if(yes())return m1;return mark(2);}
mark made_mark(){$1if(no())return m1;return make_mark(2);}
string a_text(){$1string s=text(1);return s+text(2);}
int an_int(){$1return make_mark(3).number+number(2);}
int of_a_thing(){$1return make_thing(3).n;}
bool a_bool(){$1return yes()&&make_mark(3).number==3||no();}
thing a_thing(){$1return t1;}
thing@ a_handle(){$1return t1;}
mark out_of_a_loop(){$1for(int i=0;i<3;i++){$2if(i==1){$3if(yes())return m3;}}return mark(8);}
mark out_of_a_try(){$1try{$2if(yes())return mark(1);}catch{tick();}return mark(8);}
void t_kept(){mark a=a_mark();mark b=made_mark();string s=a_text();int i=an_int()+of_a_thing();bool x=a_bool();thing q=a_thing();thing@ h=a_handle();}
void t_dropped(){a_mark();made_mark();a_text();an_int();of_a_thing();a_bool();a_thing();a_handle();}
void t_out_of_blocks(){mark a=out_of_a_loop();a=out_of_a_loop();mark b=out_of_a_try();out_of_a_try();}
)");
}
