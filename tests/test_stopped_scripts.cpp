// Tests that a script that ends at any place has destroyed every object it made, each once: aborted, as by exit(), coroutine.cancel or a stop of
// the game, interrupted, as by the watchdog or a signal, or by an exception of a native function or of its own. Every script here is run again
// and again, and each time ends one step later. A step is taken in every function, constructor and destructor. The last time it runs to its end.
// The same with an execution that is suspended there and goes on, which must not change anything.
// - Destructors that run because of an early return, break or continue (cmake/patches/angelscript-early-exit.patch).
// - Native constructors whose arguments have to be cleaned up behind them (cmake/patches/angelscript-constructed-value.patch).
// - Calls with output arguments within each other, which also have to give each its own value (cmake/patches/angelscript-output-arguments.patch).
// - Virtual properties of an object from a handle as output arguments (cmake/patches/angelscript-property-object.patch).
// - Virtual properties with an index, as output arguments and elsewhere (cmake/patches/angelscript-property-index.patch).
// - Methods whose arguments keep something until after the call (cmake/patches/angelscript-method-object.patch).
// - A handle compared with what a call gives (cmake/patches/angelscript-handle-comparison.patch).
// - Constructors of a script's classes that the script ends in before they begin (cmake/patches/angelscript-factory-arguments.patch).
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
// The constructor of a mark that the script can end in: at the end of it, or with an exception instead of a mark.
void construct_and_step(int first,int second,void* place)
{
if(world.ending==Ending::native_exception){
step();
if(world.left==0)return;
}
new(place) Mark(first+second);
if(world.ending!=Ending::native_exception&&world.ending!=Ending::thrown)step();
}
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
int get(){tick();return n;}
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
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f(int,int)",asFUNCTION(construct_and_step),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f(const mark&in)",asFUNCTION(+[](const Mark& other,void* place){new(place) Mark(other);}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_DESTRUCT,"void f()",asFUNCTION(+[](Mark* object){object->~Mark();}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectMethod("mark","mark &opAssign(const mark&in)",asMETHODPR(Mark,operator=,(const Mark&),Mark&),asCALL_THISCALL)>=0);
REQUIRE(engine->RegisterObjectProperty("mark","const int number",asOFFSET(Mark,number))>=0);
REQUIRE(engine->RegisterGlobalFunction("bool step()",asFUNCTION(step),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void same(const string&in,const string&in)",asFUNCTION(+[](const zodiac::String& a,const zodiac::String& b){if(a!=b)world.wrong.append(a.bytes()).append(" and not ").append(b.bytes()).append("; ");}),asCALL_CDECL)>=0);
}
// Runs every function whose name begins with "t_", or with "fails_" when an exception ends it, to its end, and before that to each of its steps
// in every way.
void run_all(const std::string& body)
{
modules=zodiac_test::compile_in_every_form(fixture.engine,fixture.messages,std::string(prelude)+body);
for(asIScriptModule* module:modules){
int functions=0;
for(asUINT place=0;place<module->GetFunctionCount();++place){
asIScriptFunction* const function=module->GetFunctionByIndex(place);
const std::string_view name=function->GetName();
const bool fails=name.starts_with("fails_");
if(!fails&&!name.starts_with("t_"))continue;
++functions;
for(const Ending ending:endings)
for(int steps=1;run(function,ending,steps,fails?asEXECUTION_EXCEPTION:asEXECUTION_FINISHED);++steps);
}
CHECK(functions>0);
}
}
// False when the script reached its end before the step.
bool run(asIScriptFunction* function,Ending ending,int steps,int expected)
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
if(world.marks!=marks||!world.wrong.empty()||((!reached||ending==Ending::suspend)&&result!=expected))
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

namespace {
// Functions with output arguments of several types, and expressions such an argument can be within.
const std::string outputs=R"(
const string INNER="a text that is long enough for the heap, the inner one",OUTER="a text that is long enough for the heap, the outer one";
void same(int a,int b){same(""+a,""+b);}
int inner(string&out a){a=INNER;tick();return 0;}
int inner_mark(mark&out a){a=mark(1);tick();return 0;}
int inner_handle(thing@&out a){@a=thing(4);tick();return 0;}
void outer(string&out a,int&out b){a=OUTER;b=5;tick();}
void outer_swapped(int&out b,string&out a){a=OUTER;b=5;tick();}
void outer_mark(mark&out a,int&out b){a=mark(2);b=5;tick();}
void outer_handle(thing@&out a,string&out b){@a=thing(3);b=OUTER;tick();}
void both(string&out a,string&out b){a=INNER;b=OUTER;tick();}
void copy_out(const string&in a,string&out b){b=a;tick();}
string g_held;
string& hold(const string&in a){tick();g_held=a;return g_held;}
string& hold_out(const string&in a,string&out b){tick();b=a;g_held=a;return g_held;}
int index(const string&in a){tick();return 0;}
class holder{
string s;
int i;
thing t;
array<string> list={"x","y"};
void put(string&out x,int&out y){x=OUTER;y=7;tick();}
string& at(string&out x,int&out y){x=INNER;y=0;tick();return s;}
holder@ me(){tick();return this;}
holder@ me(const string&in a){tick();return this;}
int opIndex(const string&in a){s=a;tick();return 1;}
void take(const string&in a){s=a;tick();}
void put_in(string&out a,const string&in b){a=b;s=b;tick();}
}
holder@ none(){return null;}
)";
}

TEST_CASE("a script that ends in the constructor of a value, or while its arguments are cleaned up, has destroyed that value once")
{
run_all(R"(
int of(mark a){return a.number;}
int of_reference(const mark&in a){return a.number;}
array<mark> g_marks={mark(1)};
class holder{mark m;holder(){m=mark(1,5);}}
class initialized{mark m=mark(1,5);}
void t_declared(){$1mark a(1,5);}
void t_member_of_a_temporary(){$1mark a(thing(28).n,5);}
void t_method_of_a_temporary(){mark a(make_thing(28).get(),5);}
void t_temporary(){mark(thing(28).n,5);of(mark(thing(28).n,5));of_reference(mark(thing(28).n,5));int i=mark(thing(28).n,5).number;}
void t_assigned(){mark a=mark(thing(28).n,5);a=mark(1,make_mark(5).number);}
void t_argument_with_a_value(){mark a(of(mark(1)),5);mark b(make_mark(1).number,5);mark c(g_marks[of_reference(mark(1))-1].number,5);}
void t_members(){holder a;initialized b;}
void t_list(){array<mark> l={mark(thing(1).n,5),mark(2)};array<mark> m={mark(2),mark(1,make_thing(5).n)};}
void t_condition(){mark a=yes()?mark(thing(1).n,5):mark(3);mark b=no()?mark(2):mark(3,thing(1).n);of(yes()?mark(1,5):mark(2));}
void t_text(){string s="x"+make_thing(1).n+mark(thing(1).n,2).number;string u=string("a text that is long enough for the heap ")+thing(3).n;}
void t_copied(){mark a(make_mark(1));mark b(thing(2).counted);mark c=thing(3).counted;thing d(thing(4));thing e=make_thing(5);}
void t_return(){mark a=returned();returned();}
mark returned(){$1return mark(thing(1).n,5);}
void t_early_return(){$1if(yes()){mark a(thing(1).n,5);return;}}
void t_try(){try{$1mark a(thing(1).n,5);mark b(a.number,thing(1).n);}catch{tick();}$2}
)");
}

TEST_CASE("a script that ends as the constructor of an object begins has destroyed the arguments")
{
// The function that makes an object of a class passes its arguments on to the constructor. mark(1,5) ends the script in a native function, so an
// interrupt there comes to pass where the next function of the script begins, before its first instruction.
run_all(R"(
funcdef int call(int);
interface face{}
class sub:thing,face{sub(){super(4);}int held(int i){tick();return i+n;}}
class kept{
int n;
kept(thing@ a,mark m){n=a.n+m.number;tick();}
kept(mark m,thing a,string s){n=a.n+m.number+s.length();tick();}
kept(face@ a,call@ c,array<int>@ l,mark m){n=c(l[0])+m.number;tick();}
kept(const thing&in a,const mark&in m,int i){n=a.n+m.number+i;tick();}
kept(thing@+ a,const thing@ b,string s,mark m){n=a.n+b.n+s.length()+m.number;tick();}
}
class grown:kept{grown(thing@ a,mark m){super(a,mark(1,m.number));}}
class single{int n;single(){}single(mark m){n=m.number;tick();}}
int twice(int i){tick();return i*2;}
void t_handle(){$1kept k(t1,mark(1,5));kept@ h=kept(thing(2),mark(1,5));same(k.n+h.n,15);}
void same(int a,int b){same(""+a,""+b);}
void t_value(){$1kept k(mark(1,5),t1,text(1));kept(m1,make_thing(2),"x"+mark(1,5).number);}
void t_others(){$1sub s;array<int> l={3};kept k(s,twice,l,mark(1,5));kept(sub(),call(s.held),array<int>={1,2},mark(1,5));}
void t_references(){$1kept k(t1,mark(1,5),1);kept(make_thing(1),make_mark(1),mark(1,5).number);}
void t_several(){$1string s=text(1);kept k(t1,thing(3),s,mark(1,5));}
void t_derived(){$1grown g(t1,mark(1,5));grown@ h=grown(thing(1),mark(1,5));}
void t_converted(){single s=mark(1,5);s=single(mark(1,5));}
void t_array(){array<kept@> l={kept(thing(1),mark(1,5)),null,kept(thing(2),mark(1,5))};}
void t_try(){$1try{kept k(t1,mark(1,5));}catch{tick();}$2}
class taken{thing t;taken(){}taken(taken@ o){tick();}}
void t_copied(){$1array<taken> l;taken a;l.insert_at(mark(1,5).number-6,a);l.insert_last(a);}
)");
}

TEST_CASE("output arguments within each other keep apart, and nothing is lost or destroyed twice when the script ends among them")
{
run_all(outputs+R"(
void t_index(){string a,b;array<int> q={1};outer(a,q[inner(b)]);same(a,OUTER);same(b,INNER);same(q[0],5);}
void t_index_first(){string a,b;array<int> q={1};outer_swapped(q[inner(b)],a);same(a,OUTER);same(b,INNER);same(q[0],5);}
void t_value_type(){mark a,b;array<int> q={1};outer_mark(a,q[inner_mark(b)]);same(a.number,2);same(b.number,1);same(q[0],5);}
void t_handles(){thing@ a,b;array<thing@> l(2);array<string> s={""};outer_handle(l[inner_handle(a)],s[inner_handle(b)]);same(l[0].n,3);same(a.n,4);same(b.n,4);same(s[0],OUTER);}
void t_both_arguments(){string s1,s2;array<string> a={"p","q"};array<int> q={1};outer(a[inner(s1)],q[inner(s2)]);same(a[0],OUTER);same(s1,INNER);same(s2,INNER);same(q[0],5);}
void t_deeper(){string s1,s2;array<string> a={"p"},b={"q"};array<int> q={1},r={1};outer(a[r[inner(s1)]-1],q[b[inner(s2)].length()-1]);same(a[0],OUTER);same(s1,INNER);same(s2,INNER);same(q[0],5);}
void t_methods(){holder o;string s;o.me().put(o.me().at(s,o.i),o.me().i);same(o.s,OUTER);same(s,INNER);same(o.i,0);}
void t_methods_and_index(){holder o;string s,t;array<int> q={1};o.me().put(o.me().at(s,q[inner(t)]),o.me().i);same(o.s,OUTER);same(s,INNER);same(t,INNER);same(o.i,7);same(q[0],0);}
void t_in_an_operator(){holder o;string s,t;string r=text(1)+o.at(s,o.i)+text(2)+o.at(t,o.i);same(s,INNER);same(t,INNER);same(r,text(1)+text(2));}
void t_in_a_condition(){holder o;array<int> q={1};string s,t;string r=o.at(s,q[inner(t)])+(yes()?hold_out(text(3),s):text(4));same(s,text(3));same(t,INNER);same(r,text(3));}
void t_one_behind_the_other(){string s,t;both(s,t);same(s,INNER);same(t,OUTER);array<string> a={"",""};both(a[0],a[1]);same(a[0],INNER);same(a[1],OUTER);both(void,s);both(s,void);same(s,INNER);}
void t_in_a_loop(){holder o;for(int i=0;i<2;i++)outer(o.list[i],o.i);same(o.list[1],OUTER);array<string> a={""};string s;int n=0;for(outer(a[inner(s)],n);n<6;outer(a[0],o.i))n+=1;same(a[0],OUTER);}
void t_beside_a_temporary(){string s,t;array<string> a={""},b={""};string r=hold_out(text(1),a[inner(s)]);same(r+a[0]+s,text(1)+text(1)+INNER);r=hold_out(text(2),a[inner(s)])+hold_out(text(3),b[inner(t)]);same(r+a[0]+b[0],text(2)+text(3)+text(2)+text(3));}
void t_beside_an_object(){thing@ x;thing y;array<thing> a(1);string s;y=hold_thing(make_thing(1),a[inner(s)]);same(y.n+a[0].n,2);y=hold_thing(hold_thing(make_thing(3),a[inner(s)]),y);same(y.n+a[0].n,6);}
thing& hold_thing(const thing&in a,thing&out b){b=a;g_thing=a;tick();return g_thing;}
thing g_thing;
void t_with_input(){string s,t;array<string> a={"",""};copy_out(text(1)+text(2),a[inner(s)]);same(a[0],text(1)+text(2));copy_out(a[inner(t)],a[inner(s)]);same(s,INNER);same(t,INNER);same(a[0],text(1)+text(2));}
)");
}

TEST_CASE("temporary values given to nested calls keep apart, in every form of call")
{
run_all(outputs+R"(
array<holder@> listed(holder@ o){array<holder@> l={o};return l;}
funcdef void copies(const string&in,string&out);
void t_methods(){holder o;o.me(text(1)+"a").me(text(2)+"b").take(hold(text(6)+"y")+hold(text(7)));same(o.s,text(6)+"y"+text(7));}
void t_object_in_a_list(){holder o;string z;array<string> a={""};listed(o)[index(text(5))].put_in(a[inner(z)],hold(text(6)));same(o.s,text(6));same(a[0],text(6));same(z,INNER);}
void t_index_operator(){holder o;int i=o.me(text(3))[hold(text(4))]+o.me(text(5))[hold(text(6))];same(o.s,text(6));same(i,2);}
void t_function_handle(){string z;array<copies@> f={copy_out};f[index(text(1))](hold(text(2)),z);same(z,text(2));array<string> q={""};f[index(text(1))](hold_out(text(2),z),q[inner(z)]);same(q[0],text(2));}
void t_three_deep(){string a,b,c;holder o;array<string> l={""};o.me(hold_out(text(1),a)).me(hold_out(text(2),b)).put_in(l[inner(a)],hold_out(text(3),c));same(l[0],text(3));same(b,text(2));same(c,text(3));}
void t_lists_and_dictionaries(){string z;array<string> l={hold_out(text(1),z),text(2),hold_out(z,z)};same(l[0],text(1));dictionary d;d[hold_out(text(1),z)]=hold_out(text(2),z);same(string(d[text(1)]),text(2));}
void t_compound_assignment(){string z;holder o;o.s=text(0);o.me(text(9)).s+=hold_out(text(1),z);same(o.s,text(0)+text(1));same(z,text(1));}
)");
}

namespace {
// Virtual properties and index accessors of every kind, whose index code the engine keeps apart until it reads or writes them.
const std::string accessors=outputs+R"(
class props{
string s;
int n;
thing@ held=thing(1);
props@ other;
props@ me(){tick();return this;}
props@ me(const string&in a){tick();return this;}
int number_of(props&inout a){tick();return a.n;}
string get_plain()const property{return s;}
void set_plain(const string&in v)property{tick();s=v;}
string get_at(int i)const property{return s+i;}
void set_at(int i,const string&in v)property{tick();s=v+i;}
string get_by(const string&in i)const property{tick();return s+i;}
void set_by(const string&in i,const string&in v)property{tick();s=v+i;}
string get_of(thing i)const property{i.n=9;return s;}
void set_of(thing i,const string&in v)property{s=v+i.n;i.n=9;}
int get_count()const property{return n;}
void set_count(int v)property{tick();n=v;}
int get_numbers(int i)const property{return n+i;}
void set_places(int i,int v)property{tick();n=v+i;}
int get_counts(const string&in i)const property{tick();return n;}
void set_counts(const string&in i,int v)property{tick();n=v;}
thing@ get_part()property{return held;}
void set_part(thing@ v)property{tick();@held=v;}
thing@ get_parts(int i)property{return held;}
void set_parts(int i,thing@ v)property{tick();@held=v;}
props@ get_next()property{return other;}
string& get_whole()property{return s;}
props& get_same()property{return this;}
props& get_same_by(const string&in i)property{tick();return this;}
int& get_place()property{return n;}
string get_opIndex(int i)const property{return s+i;}
void set_opIndex(int i,const string&in v)property{tick();s=v+i;}
}
props@ made(int n){props p;p.s=text(n);p.n=n;tick();return p;}
props@ g_props=props();
props@ global(int n){tick();return g_props;}
)";
}

TEST_CASE("a virtual property can be an output argument")
{
run_all(accessors+R"(
void t_plain(){props p,q;outer(p.plain,q.count);same(p.s,OUTER);same(q.n,5);outer_swapped(p.count,q.plain);same(q.s,OUTER);same(p.n,5);}
void t_index(){props p;inner(p.at[index(text(1))]);same(p.s,INNER+0);inner(p[int(text(1).length()-text(2).length())]);same(p.s,INNER+0);inner(p.by[text(1)]);same(p.s,INNER+text(1));}
void t_index_with_an_output(){props p,q;string a,b;outer(p.at[inner(a)],q.counts[hold_out(text(1),b)]);same(p.s,OUTER+0);same(q.n,5);same(a,INNER);same(b,text(1));outer_swapped(q.counts[hold_out(text(2),a)],p[inner(b)]);same(p.s,OUTER+0);same(a,text(2));same(b,INNER);}
void t_objects_by_value(){props p;thing a(3);inner(p.of[a]);same(p.s,INNER+3);same(a.n,3);inner(p.of[make_thing(4)]);same(p.s,INNER+4);inner(p.of[yes()?a:thing(5)]);same(p.s,INNER+3);same(a.n,3);}
void t_nested(){props p,q;string a;q.s="x";inner(p.by[q.by[text(1)]]);same(p.s,INNER+"x"+text(1));inner(p.at[q.counts[hold_out(text(1),a)]]);same(p.s,INNER+0);inner(p.by[q.at[inner(q[inner(a)])]]);same(a,INNER);same(p.s,INNER+INNER+"00");}
void t_beside_an_element(){props p;array<string> a={""};array<int> q={1};string s,t;outer(a[inner(p.at[inner(s)])],q[inner(p.by[hold(text(2))])]);same(a[0],OUTER);same(q[0],5);same(s,INNER);same(p.s,INNER+0);}
void t_beside_an_argument(){props p;string s;copy_out(text(1),p.by[text(2)]);same(p.s,text(1)+text(2));copy_out(text(1),p.at[index(text(2))]);same(p.s,text(1)+0);copy_out(text(1)+text(3),p.at[inner(s)]);same(p.s,text(1)+text(3)+0);copy_out(hold(text(4)),p[index(hold(text(5)))]);same(p.s,text(4)+0);copy_out(p.by[text(6)],p.by[text(7)]);same(p.s,text(4)+0+text(6)+text(7));}
void t_dropped(){props p;both(void,p.at[index(text(1))]);same(p.s,OUTER+0);both(p.by[text(1)],void);same(p.s,INNER+text(1));}
void t_object_from_a_handle(){props p;string s;inner(p.me().plain);same(p.s,INNER);outer(p.me(text(1)).plain,p.me().me().count);same(p.s,OUTER);same(p.n,5);inner(p.me().me(text(1)).by[text(2)]);same(p.s,INNER+text(2));inner(p.me().at[inner(s)]);same(p.s,INNER+0);inner(p.me()[index(text(1))]);same(p.s,INNER+0);inner(made(1).plain);outer(made(1).at[inner(made(2).plain)],made(3).counts[text(1)]);}
void t_objects_from_handles_beside_each_other(){props p,q,r;array<string> a={""};string s=r.me().at[fill(q.me().plain,a[inner_text(p.me()[0],text(1))])];same(p.s,text(1)+0);same(q.s,INNER);same(a[0],OUTER);same(s,"0");fill(q.me().count,a[inner_text(p.me()[0],text(2))]);same(q.n,6);same(p.s,text(2)+0);}
int fill(string&out a,string&out b){a=INNER;b=OUTER;tick();return 0;}
int fill(int&out a,string&out b){a=6;b=OUTER;tick();return 0;}
int inner_text(string&out a,const string&in b){a=b;tick();return 0;}
void t_handles(){props p,q;@p.other=q;thing@ a;inner_handle(p.part);same(p.held.n,4);outer_handle(p.next.parts[inner_handle(a)],p.next.plain);same(q.held.n,3);same(q.s,OUTER);same(a.n,4);inner_handle(p.me().parts[index(text(1))]);same(p.held.n,4);inner(p.me(text(1)).next.me().plain);same(q.s,INNER);}
string returned(props@ p){$1return hold_out(text(2),p.me().by[text(1)]);}
void t_in_a_return(){props p;same(returned(p),text(2));same(p.s,text(2)+text(1));}
)");
}

TEST_CASE("the index of a virtual property keeps its temporary objects apart from those of the rest of the expression")
{
run_all(accessors+R"(
void three(const string&in a,const string&in b,const string&in c,const string&in all){same(a+b+c,all);tick();}
// The first statement of a function has no places of earlier ones to choose from.
void t_behind_a_member(){string r=g_props.s+g_props.at[index(text(1))];same(r,g_props.s+g_props.s+0);}
void t_beside_a_default(){string r=with_default(g_props.at[index(text(1))]);same(r,g_props.s+0+text(5));}
string with_default(const string&in a,const string&in b=text(5)){tick();return a+b;}
void t_operator(){props p;p.s=text(0);same(p.at[index(text(1))]+p.at[index(text(1))],text(0)+0+text(0)+0);same(p[index(text(1))]+p.by[text(2)]+p[index(text(3))],text(0)+0+text(0)+text(2)+text(0)+0);}
void t_comparison(){props p;p.s=text(0);same(p.at[index(text(1))]==p[index(text(2))]?1:0,1);same(p.counts[text(1)]-p.counts[text(2)]+p.counts[text(3)],0);}
void t_arguments(){props p;p.s=text(0);three(p[index(text(1))],p.by[text(2)],p.at[index(text(3))],text(0)+0+text(0)+text(2)+text(0)+0);three(text(1),p[index(text(3))],p.by[p.by[text(1)]],text(1)+text(0)+0+text(0)+text(0)+text(1));}
void t_named_and_default(){props p;p.s=text(0);same(joined(b:p.by[text(1)],a:p.at[index(text(2))]),text(0)+0+text(0)+text(1)+text(5));same(joined(p[index(text(1))],p.at[index(text(2))]),text(0)+0+text(0)+0+text(5));}
void t_compound(){props p,q;p.n=1;q.n=20;p.count+=q.numbers[made(2).n-2];same(p.n,21);p.count-=q.numbers[made(1).n-1]+q.numbers[made(1).n-1];same(p.n,-19);}
string joined(const string&in a,const string&in b,const string&in c=text(5)){tick();return a+b+c;}
void t_assigned(){props p,q;p.s=text(0);q.at[p.counts[text(1)]]=p.at[index(text(1))];same(q.s,text(0)+0+0);q.by[text(3)]=p.by[text(4)];same(q.s,text(0)+text(4)+text(3));q[index(text(3))]=text(1)+p[index(text(4))];same(q.s,text(1)+text(0)+0+0);}
void t_object(){props p;p.s=text(0);array<props@> l={p};l[index(text(1))].by[text(2)]=l[index(text(3))].by[text(4)];same(p.s,text(0)+text(4)+text(2));same(l[index(text(1))].me(text(2)).at[index(text(3))],p.s+0);}
void t_by_value(){props p;thing a(1),b(2);p.s="x";same(length(p.of[yes()?a:b])+length(p.of[no()?a:b]),2);same(a.n+b.n,3);p.of[yes()?a:b]=text(1);same(p.s,text(1)+1);same(a.n,1);}
int length(string s){tick();return s.length();}
void t_handles(){props p,q;same(p.part is q.held?1:0,0);same(p.part is chosen(same_thing(q.held),same_thing(p.held))?1:0,1);same(p.parts[index(text(1))] is p.parts[index(text(2))]?1:0,1);}
void t_handle_beside_a_call(){props p,q;@p.other=q;same(p.next is second(same_props(p),same_props(q))?1:0,1);same(p.next is second(same_props(q),same_props(p))?1:0,0);}
props@ same_props(props@ a){tick();return a;}
props@ second(props@ a,props@ b){tick();return b;}
thing@ same_thing(thing@ a){tick();return a;}
thing@ chosen(thing@ a,thing@ b){tick();return b;}
)");
}

TEST_CASE("what an argument keeps until after the call stays apart from the object of the method and from the other arguments")
{
run_all(accessors+R"(
int g_number=0;
int& kept(const string&in a){tick();g_number=a.length();return g_number;}
int& kept_number(int&out a){a=77;tick();return g_number;}
int zero(int a){tick();return a-a;}
void number_out(int a,int&out b){b=a+7;tick();}
void t_object(){int length=text(1).length();global(index(text(1))).set_count(kept(text(2)));same(g_props.n,length);g_props.me(text(1)).set_counts(text(2),kept(text(3)));same(g_props.n,length);}
void t_object_with_a_property(){int length=text(1).length();global(index(text(1))).counts[text(3)]=kept(text(2));same(g_props.n,length);inner(global(index(text(1))).at[kept(text(2))]);same(g_props.s,INNER+length);}
void t_element(){array<int> q={1,2,3};int length=text(1).length();number_out(kept(text(1)),q[text(2).length()-text(4).length()]);same(q[0],length+7);}
void t_number(){array<int> q={1,2,3};int k=0;g_number=1;number_out(kept_number(k),q[zero(q[1])+zero(q[2])]);same(k,77);same(q[0],8);}
void t_object_and_number(){int k=0;g_number=1;global(zero(2)+zero(3)).set_count(kept_number(k));same(k,77);same(g_props.n,1);}
void t_number_beside_an_index(){props p;array<int> q={1,2,3};int k=0;g_number=1;number_out(kept_number(k),p.places[zero(q[1])+zero(q[2])]);same(k,77);same(p.n,8);}
void t_handle_kept(){string s;props p;p.s=text(1);three(made(1).whole,p.at[index(text(1))],made(2).whole);keep_whole(made(3).whole,made(4).plain);keep_place(made(3).whole,made(4).me().plain,made(5).place);}
void three(const string&in a,const string&in b,const string&in c){tick();same(a+b+c,text(1)+text(1)+0+text(2));}
void keep_whole(const string&in a,string&out b){tick();same(a,text(3));b=a;}
void keep_place(const string&in a,string&out b,const int&in c){tick();same(a+c,text(3)+5);b=a;}
// The place that the second argument gets must not be one that the code of the first uses, which is executed after it.
void t_place_of_another_argument(){array<string> a={""};number_and_text(index(text(1)),text(2),a[index(text(3))]);same(a[0],text(2));number_and_text(text(1).length()-text(4).length(),text(5)+text(6),a[inner_length(text(3),a[0])]);same(a[0],text(5)+text(6));}
void number_and_text(int a,const string&in b,string&out c){c=b;tick();}
void t_place_of_an_index(){props p;p.s=text(0);array<string> a={""};joined(p.at[index(text(1))],text(2),a[index(text(3))]);same(a[0],text(0)+0+text(2));}
void joined(const string&in a,const string&in b,string&out c){c=a+b;tick();}
// The same between two arguments of a method whose object uses the place of what the second one keeps.
class sums{int n;void two(int a,int b){tick();n=1000*a+b;}}
sums g_sums;
sums@ sums_of(int a){tick();return g_sums;}
int number_of(const mark&in a){tick();return a.number;}
int& kept_mark(const mark&in a){tick();g_number=a.number;return g_number;}
void t_place_of_another_text(){int length=text(1).length();sums_of(index(text(1))).two(index(text(3)),kept(text(2)));same(g_sums.n,length);sums_of(index(text(1))).two(index(text(3)+text(4)),kept(text(2)));same(g_sums.n,length);}
void t_place_of_another_mark(){sums_of(number_of(mark(1))).two(number_of(mark(3)),kept_mark(mark(2)));same(g_sums.n,3002);}
// A property that gives a reference to an object keeps its own object and its index until after the call.
void t_index_of_a_reference(){array<string> a={""};refer(g_props.same_by[text(1)],a[index(text(2))]);same(a[0],g_props.s);}
void t_object_of_a_reference(){array<string> a={""};refer(made(1).same,a[made(2).n-2]);same(a[0],text(1));}
void t_both_of_a_reference(){array<string> a={""};refer(made(1).me().same_by[text(3)],made(2).me().at[index(text(4))]);refer(made(3).same_by[text(4)],a[made(2).n-2]);same(a[0],text(3));}
void t_object_and_reference(){same(global(made(1).n).number_of(made(2).same),2);same(global(index(text(1))).number_of(made(3).same_by[text(2)]),3);}
void refer(props&inout a,string&out b){b=a.s;tick();}
// Two arguments with outputs of their own, whose temporary objects need places that none of the arguments has.
void t_outputs_of_every_argument(){array<string> a={""},b={""},c={""};string s,t,u;all_out(hold_out(text(1),s),a[inner_length(text(2),b[inner(t)])],hold_out(text(3),c[inner(u)]));same(s+a[0]+b[0]+c[0]+t+u,text(1)+text(1)+text(3)+text(2)+text(3)+INNER+INNER);}
void all_out(const string&in a,string&out b,const string&in c){b=a+c;tick();}
int inner_length(const string&in a,string&out b){b=a;tick();return 0;}
int an_int(){string s;string u=s;return length_out(s);}
bool a_bool(){string s;string u=s;return length_out(s)>0;}
int& length_out(string&out a){a=INNER;g_number=3;tick();return g_number;}
void t_reference_returned(){same(an_int(),3);same(a_bool()?1:0,1);}
)");
}

TEST_CASE("an output argument whose target is a member of a null handle raises an exception, and nothing is lost")
{
// The function has run by then, and what it gave is still in its temporary place. In a return statement also the value to be returned is made.
const std::string body=outputs+R"(
void fails_index(){array<int> q={1};string s;outer(s,q[inner(none().s)]);}
void fails_both(){outer(none().s,none().i);}
void fails_second(){string s;outer(s,none().i);}
void fails_assigned(){string s;holder o;o.at(none().s,o.i)=text(3)+s;}
void fails_out_of_range(){array<int> q={1};string s;outer(s,q[7+inner(s)]);}
void fails_class(){thing t;copy_thing(none().t);}
void copy_thing(thing&out a){a=make_thing(2);tick();}
mark g_mark;
class marked{mark m;}
marked@ unmarked(){return null;}
mark& keep(mark&out a){a=mark(2);tick();return g_mark;}
mark a_mark(){$1return keep(unmarked().m);}
string a_text(){$1return hold_out(text(1),none().s);}
int an_int(){$1return inner(none().s);}
thing@ a_handle(){$1return a_handle(none().s);}
thing@ a_handle(string&out s){s=INNER;return thing(1);}
mark caught_mark(){$1try{return keep(unmarked().m);}catch{tick();}return mark(1);}
string caught_text(){$1try{return hold_out(text(1),none().s);}catch{tick();}return text(1);}
mark caught_in_a_loop(){$1for(int i=0;i<2;i++){try{$2return keep(unmarked().m);}catch{tick();}}return make_mark(1);}
class methods{mark get(){$1try{return keep(unmarked().m);}catch{tick();}return mark(1);}mark get(int i){return keep(unmarked().m);}}
void fails_return_mark(){a_mark();}
void fails_return_of_a_method(){methods m;m.get(1);}
void fails_return_text(){string s=a_text();}
void fails_return_int(){an_int();}
void fails_return_handle(){a_handle();}
void t_caught(){caught_mark();mark a=caught_mark();caught_text();string s=caught_text();mark b=caught_in_a_loop();methods m;m.get();}
void t_caught_outside(){try{mark a=a_mark();}catch{tick();}try{string s=a_text();}catch{tick();}}
)";
run_all(body);
}

TEST_CASE("a return statement assigns its output arguments before the local variables go")
{
run_all(outputs+R"(
int an_int(){string s;holder o;return inner(o.s);}
mark a_mark(){array<string> a={""};$1return marked(a[inner(a[0])]);}
mark marked(string&out s){s=INNER;tick();return mark(3);}
string a_text(){holder o;$1return hold_out(text(2),o.list[inner(o.s)]);}
thing@ a_handle(){array<thing@> l(1);string s;outer_handle(l[inner(s)],s);return handed(l[inner(s)]);}
thing@ handed(thing@&out a){@a=thing(1);tick();return thing(2);}
void t_all(){same(an_int(),0);mark m=a_mark();same(m.number,3);same(a_text(),text(2));same(a_handle().n,2);}
)");
}
