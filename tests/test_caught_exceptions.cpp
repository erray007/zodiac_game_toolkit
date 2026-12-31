// Tests what a try block that catches an exception destroys: every object made within it, once and before the catch block runs, and none made
// before it (cmake/patches/angelscript-caught-exception.patch). Before the patch the engine judged a variable by the first one of the function
// that had used its place on the stack: a local variable was never destroyed when an earlier block had one of its type, and a parameter or a
// handle declared right before a try block at the start of a function was destroyed although the function went on using it.
// Also that any exception, caught or not, destroys each temporary object once (cmake/patches/angelscript-exception-position.patch). Before that
// patch an instruction that throws by itself, such as a division or the check of a null handle, hid what the instruction before it had done:
// a temporary object just destroyed was destroyed again, and one just made never was.
// Every script runs three times: compiled from source, loaded from bytecode, and loaded from bytecode without debug info, as a release has it.
// - The named cases, one for each way a place on the stack is used again or looks as if it were, and for each kind of instruction that throws.
// - Random scripts against a model: functions with blocks, loops, switches, try and catch, calls (nested ones from native code too), value types
//   on the stack, reference types with destructors, handles, strings, arrays and temporary objects, and exceptions from script functions,
//   constructors, native functions and the engine itself (null handles, divisions, powers, indexes) at random places, also in the middle of an
//   expression: in conditional expressions passed by value, in output arguments, in arguments with the names of their parameters and in another
//   order, in && and || and in the conditions of loops; also in a class's own conversions and in an opAssign that the engine calls when it
//   copies an object or an array. What is read and
//   what an output argument is written to can be a virtual property, with and without an index. Each script is generated together with a C++
//   function that does the same on C++ objects, whose lifetimes the compiler takes care of. Between any two statements both write down which
//   objects are alive. Then the script runs a few times more and is stopped each time at another step, also in a destructor, or suspended
//   there: everything has to be destroyed once.
//   ZODIAC_EXCEPTION_SEEDS=<first>:<count> runs other seeds than the fixed ones, for a longer search.
// CI also runs this test under AddressSanitizer (ci.yml), which reports a double destruction, a leak or a freed object used again.
#include "script_fixture.hpp"
#include <core/types/script_calls.hpp>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using zodiac_test::ScriptFixture;

namespace {
enum Kind{kind_mark,kind_thing,kind_counted,kind_text,kind_array};
// The number of the mark that is a member of every thing.
constexpr int member_number=500;
// The number of an object made without one.
constexpr int default_number=1;

// Which objects are alive, and what was seen so far. A script and its model each fill one.
struct World{
std::map<std::pair<int,int>,int> live;
std::vector<std::string> trace;
std::uint32_t run=0;
std::uint32_t rate=0;
int broken=0;
// The script's calls of these functions, at one of which it is aborted, as by exit(), or suspended and resumed.
int steps=0;
int stop_at=0;
bool resumes=false;
// The steps that were taken in a destructor.
std::vector<int> destructions;
void step()
{
if(++steps!=stop_at)return;
asIScriptContext* const context=asGetActiveContext();
if(!context)return;
if(!resumes)context->Abort();
else if(!context->IsNested())context->Suspend();
}
void made(int kind,int number)
{
++live[{kind,number}];
step();
}
void gone(int kind,int number)
{
destructions.push_back(steps+1);
step();
remove(kind,number);
}
// An assignment, which nothing can stop half way.
void changed(int kind,int before,int number)
{
remove(kind,before);
made(kind,number);
}
void remove(int kind,int number)
{
const auto found=live.find({kind,number});
if(found==live.end()){
++broken;
return;
}
if(--found->second==0)live.erase(found);
}
// Whether the place numbered site throws, or goes one way and not the other. It depends on the trace's length and not on how often it was
// asked, so the order in which an expression's parts are evaluated does not matter.
bool decide(int site)
{
if(decision(site))return true;
step();
return false;
}
bool decision(int site) const
{
if(rate==0)return false;
std::uint32_t mixed=run*2654435761U^static_cast<std::uint32_t>(site)*2246822519U^static_cast<std::uint32_t>(trace.size())*3266489917U;
mixed^=mixed>>15;
mixed*=2246822519U;
mixed^=mixed>>13;
mixed*=3266489917U;
mixed^=mixed>>16;
return mixed%rate==0;
}
void check(int place)
{
std::string line="at "+std::to_string(place)+":";
for(const auto& [object,count]:live)line.append(" ").append(1,"mcctx"[object.first]).append(std::to_string(object.first)).append("/").append(std::to_string(object.second)).append("x").append(std::to_string(count));
trace.push_back(std::move(line));
}
void see(int place,int value)
{
trace.push_back("see "+std::to_string(place)+": "+std::to_string(value));
}
void see_text(int place,std::string_view text)
{
trace.push_back("see "+std::to_string(place)+": "+std::string(text));
}
};
// The script's world while it runs.
World* world=nullptr;

std::string long_text(int number)
{
return "text "+std::to_string(number)+", long enough that it does not fit into the string itself";
}
void raise()
{
if(asIScriptContext* context=asGetActiveContext())context->SetException("raised");
}
// A value type, on the script's stack, that knows whether it is alive.
struct Mark{
static constexpr unsigned alive=0xA11F0E5U;
unsigned state=alive;
int number;
explicit Mark(int which):number(which){world->made(kind_mark,number);}
Mark(const Mark& other):number(other.number)
{
other.verify();
world->made(kind_mark,number);
}
Mark& operator=(const Mark& other)
{
verify();
other.verify();
world->changed(kind_mark,number,other.number);
number=other.number;
return *this;
}
~Mark()
{
verify();
state=0;
world->gone(kind_mark,number);
}
void verify() const
{
if(state!=alive)++world->broken;
}
};
struct Counted{
int references=1;
int number;
explicit Counted(int which):number(which){world->made(kind_counted,number);}
~Counted(){world->gone(kind_counted,number);}
};
void call_back(asIScriptGeneric* call)
{
asIScriptFunction* const function=static_cast<asIScriptFunction*>(call->GetArgObject(0));
zodiac::ScriptCalls calls(call->GetEngine(),"suspended");
if(calls.prepare(function))calls.execute();
}
void add_types(asIScriptEngine* engine)
{
REQUIRE(engine->RegisterObjectType("mark",sizeof(Mark),asOBJ_VALUE|asOBJ_APP_CLASS_CDAK|asOBJ_APP_CLASS_ALLINTS)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f()",asFUNCTION(+[](void* place){new(place) Mark(default_number);}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f(int)",asFUNCTION(+[](int number,void* place){new(place) Mark(number);}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f(int,int)",asFUNCTION(+[](int number,int site,void* place){
if(world->decide(site))raise();
else new(place) Mark(number);
}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f(const mark&in)",asFUNCTION(+[](const Mark& other,void* place){new(place) Mark(other);}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_DESTRUCT,"void f()",asFUNCTION(+[](Mark* object){object->~Mark();}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectMethod("mark","mark &opAssign(const mark&in)",asMETHODPR(Mark,operator=,(const Mark&),Mark&),asCALL_THISCALL)>=0);
REQUIRE(engine->RegisterObjectProperty("mark","const int number",asOFFSET(Mark,number))>=0);
REQUIRE(engine->RegisterObjectType("counted",0,asOBJ_REF)>=0);
REQUIRE(engine->RegisterObjectBehaviour("counted",asBEHAVE_FACTORY,"counted@ f(int)",asFUNCTION(+[](int number){return new Counted(number);}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("counted",asBEHAVE_FACTORY,"counted@ f(int,int)",asFUNCTION(+[](int number,int site)->Counted*{
if(!world->decide(site))return new Counted(number);
raise();
return nullptr;
}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("counted",asBEHAVE_ADDREF,"void f()",asFUNCTION(+[](Counted* object){++object->references;}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("counted",asBEHAVE_RELEASE,"void f()",asFUNCTION(+[](Counted* object){if(--object->references==0)delete object;}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectProperty("counted","const int number",asOFFSET(Counted,number))>=0);
REQUIRE(engine->RegisterObjectMethod("counted","int get() const",asFUNCTION(+[](const Counted* object){return object->number;}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectMethod("counted","int plus(const mark&in,mark,int) const",asFUNCTION(+[](const Mark&,Mark,int number,const Counted* object){return object->number+number;}),asCALL_CDECL_OBJLAST)>=0);
// These raise nothing themselves: with what they give, an instruction of the engine does.
REQUIRE(engine->RegisterGlobalFunction("counted@ maybe_counted(int,int)",asFUNCTION(+[](int number,int site){return world->decide(site)?nullptr:new Counted(number);}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("int divisor(int)",asFUNCTION(+[](int site){return world->decide(site)?0:1;}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("int lowest(int)",asFUNCTION(+[](int site){return world->decide(site)?std::numeric_limits<int>::min():-1;}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("int64 lowest_wide(int)",asFUNCTION(+[](int site){return world->decide(site)?std::numeric_limits<asINT64>::min():asINT64{-1};}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("int power(int)",asFUNCTION(+[](int site){return world->decide(site)?1000:0;}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterFuncdef("void callback()")>=0);
REQUIRE(engine->RegisterGlobalFunction("void call_back(callback@+)",asFUNCTION(call_back),asCALL_GENERIC)>=0);
REQUIRE(engine->RegisterGlobalFunction("void made(int)",asFUNCTION(+[](int number){world->made(kind_thing,number);}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void gone(int)",asFUNCTION(+[](int number){world->gone(kind_thing,number);}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void changed(int,int)",asFUNCTION(+[](int before,int number){world->changed(kind_thing,before,number);}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("bool pick(int)",asFUNCTION(+[](int site){return world->decide(site);}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void risk(int)",asFUNCTION(+[](int site){if(world->decide(site))raise();}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void check(int)",asFUNCTION(+[](int place){
// The garbage collector knows of every delegate and every array of handles, and is the one to destroy it once nothing else does.
asGetActiveContext()->GetEngine()->GarbageCollect(asGC_FULL_CYCLE|asGC_DESTROY_GARBAGE);
world->check(place);
}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void see(int,int)",asFUNCTION(+[](int place,int value){world->see(place,value);}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void see(int,const string&in)",asFUNCTION(+[](int place,const zodiac::String& text){world->see_text(place,text.bytes());}),asCALL_CDECL)>=0);
}
// The site at which thing.ping() may throw.
constexpr int ping_site=900;
constexpr std::string_view prelude=R"(
class thing
{
int number;
mark member=mark(500);
string name="a member that is long enough that it does not fit into the string itself";
thing(){number=1;made(number);}
thing(int n){number=n;made(number);}
thing(int n,int site){number=n;made(number);risk(site);}
thing(const thing&in other){number=other.number;made(number);}
~thing(){gone(number);}
thing& opAssign(const thing&in other){int before=number;number=other.number;changed(before,number);return this;}
int get(){return number;}
int plus(string a,mark b,int n){return number+n;}
void ping(){thing local(number);risk(900);}
}
string text(int n){return "text "+n+", long enough that it does not fit into the string itself";}
void script_risk(int site){mark a(6);string b=text(6);if(pick(site))throw("thrown");}
mark make_mark(int n,int site){mark a(n);{mark b(7);thing c(7);}script_risk(site);return a;}
thing@ make_thing(int n,int site){{thing b(7);}thing a(n);risk(site);return a;}
counted@ make_counted(int n,int site){counted@ a=counted(n);risk(site);return a;}
string make_text(int n,int site){string a=text(n);script_risk(site);return a;}
mark pass_mark(mark v,int site){risk(site);return v;}
thing@ pass_thing(thing v,int site){script_risk(site);return v;}
counted@ pass_counted(counted@ v,int site){risk(site);return v;}
string pass_text(string v,int site){risk(site);return v;}
mark first_mark(const mark&in a,mark b,int site){risk(site);return a;}
thing@ first_thing(thing a,const thing&in b,int site){risk(site);return a;}
counted@ first_counted(counted@ a,counted@ b,int site){risk(site);return a;}
string first_text(const string&in a,string b,int site){risk(site);return a;}
void out_mark(mark&out v,int n,int site){v=mark(n);risk(site);}
void out_text(string&out v,int n,int site){v=text(n);risk(site);}
mark take_mark(mark v,int site){mark a=v;v=mark(9);risk(site);return a;}
thing@ take_thing(thing v,int site){thing a(v.number);v=thing(9);risk(site);return a;}
thing@ same_thing(thing@ v){return v;}
string take_text(string v,int site){string a=v;v=text(9);risk(site);return a;}
mark spoil_mark(mark&in v,int site){mark a=v;v=mark(9);risk(site);return a;}
thing@ spoil_thing(thing&in v,int site){thing a(v.number);v=thing(9);risk(site);return a;}
string spoil_text(string&in v,int site){string a=v;v=text(9);risk(site);return a;}
int fill_mark(mark&out v,int n,int site){v=mark(n);risk(site);return n;}
int fill_thing(thing&out v,int n,int site){v=thing(n);script_risk(site);return n;}
int fill_text(string&out v,int n,int site){v=text(n);risk(site);return n;}
int fill_both(mark&out v,string&out w,int n,int site){v=mark(n);w=text(n);risk(site);return n;}
string kept=text(8);
string& keep_mark(mark&out v,int n,int site){v=mark(n);risk(site);return kept;}
string& keep_text(string&out v,int n,int site){v=text(n);risk(site);return kept;}
array<mark>@ marks_of(int n,int site){array<mark> a={mark(n),mark(n+1)};risk(site);return a;}
array<thing@>@ things_of(int n,int site){array<thing@> a={thing(n),thing(n+1)};risk(site);return a;}
funcdef int counting(int);
int count(int n){return n;}
array<int> zeros={0};
int ten=10;
int minus_one=-1;
thing@ maybe_thing(int n,int site){thing a(n);if(pick(site))return null;return a;}
counting@ maybe_function(int site){if(pick(site))return null;return count;}
class plain
{
int zero=0;
int get(){return zero;}
}
plain only_plain;
plain@ maybe_plain(int site){if(pick(site))return null;return only_plain;}
array<int>@ maybe_zeros(int site){if(pick(site))return null;return zeros;}
// Ways to a thing(n) through a conversion or a copy of the engine's own.
class wrapper
{
int number;
int site;
wrapper(int n,int s){number=n;site=s;}
thing@ opImplCast(){mark b(7);thing a(number);risk(site);return a;}
}
thing@ given(thing@&in v){return v;}
thing@ converted_thing(int n,int site){return given(wrapper(n,site));}
thing@ held_thing(int n,int site){dictionary d;@d["a"]=wrapper(n,site);return cast<thing>(d["a"]);}
thing@ got_thing(int n,int site){dictionary d;@d["a"]=wrapper(n,site);thing@ a=thing(7);d.get("a",@a);return a;}
class part{int site=-1;part& opAssign(const part&in other){thing b(7);if(other.site>=0)risk(other.site);site=other.site;return this;}}
class boxed
{
mark seal(8);
part first;
thing kept=thing(3);
dictionary_value any=thing(4);
void fill(int n,int s){seal=mark(n);first.site=s;kept=thing(n);any=thing(n);}
thing@ unpacked(int n){if(seal.number!=n||cast<thing>(any).number!=n)throw("not copied");return kept;}
}
thing@ boxed_thing(int n,int site){boxed a,b;a.fill(n,site);b=a;return b.unpacked(n);}
thing@ listed_thing(int n,int site){array<boxed> a(2),b;a[1].fill(n,site);b=a;return b[1].unpacked(n);}
class heir:part
{
mark seal(8);
thing kept=thing(3);
thing@ held;
string name=text(8);
dictionary_value any=thing(4);
heir(){}
heir(int n,int s){site=s;seal=mark(n);kept=thing(n);@held=kept;name=text(n);any=thing(n);}
thing@ unpacked(int n){if(seal.number!=n||held.number!=n||name!=text(n)||cast<thing>(any).number!=n)throw("not copied");return kept;}
}
thing@ heir_thing(int n,int site){heir a(n,site),b;b=a;return b.unpacked(n);}
thing@ last_thing(int n,int site){array<heir> a(2);a[1]=heir(n,site);return a[1].unpacked(n);}
int number_of(const mark&in a,mark b){return a.number;}
string cut(const string&in joined,int n){return text(n);}
)";
// Virtual properties and index accessors that lead to the element of an array: view_mark, view_thing and view_text. Those with an index get it
// as a number, a string or an object by value, and none looks at it. One of a view_thing gives a handle to the element.
std::string views()
{
std::string all;
for(const char* name:{"mark","thing","text"}){
const std::string type=std::string(name)=="text"?"string":name;
const std::string read="{return held[0];}\n";
const std::string write="{held[0]=v;}\n";
all+="class view_"+std::string(name)+"\n{\narray<"+type+">@ held;\nview_"+name+"(array<"+type+">@ a){@held=a;}\nview_"+name+"@ me(){return this;}\nview_"+name+"@ me(const string&in a){return this;}\n";
all+=type+" get_it() const property"+read+"void set_it(const "+type+"&in v) property"+write;
all+=type+" get_at(int i) const property"+read+"void set_at(int i,const "+type+"&in v) property"+write;
all+=type+" get_by(const string&in i) const property"+read+"void set_by(const string&in i,"+type+" v) property"+write;
all+=type+" get_of(thing i) const property{i=thing(9);return held[0];}\nvoid set_of(thing i,"+type+"&in v) property{i=thing(9);held[0]=v;}\n";
if(type=="thing")all+="thing@ get_own() property"+read+"void set_own(thing@ v) property"+write;
all+=type+" get_opIndex(int i) const property"+read+"void set_opIndex(int i,const "+type+"&in v) property"+write+"}\n";
}
return all;
}

// A script from source, from bytecode, and from bytecode without debug info.
struct Forms{
ScriptFixture fixture;
std::vector<asIScriptModule*> modules;
explicit Forms(bool line_cues=true)
{
add_types(fixture.engine);
REQUIRE(fixture.engine->SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES,!line_cues)>=0);
}
// The copy constructor and the opAssign of a thing take a constant reference, or these.
void build(const std::string& body,const std::string& copied="const thing&in",const std::string& assigned="const thing&in")
{
std::string types(prelude);
types.replace(types.find("const thing&in other"),14,copied);
types.replace(types.find("opAssign(const thing&in")+9,14,assigned);
modules=zodiac_test::compile_in_every_form(fixture.engine,fixture.messages,types+views()+body);
}
// Runs "void main()" of one of the three, or another function. The world then ends with the result and what is still alive.
void run(asIScriptModule* module,World& into,const char* function="main")
{
world=&into;
asIScriptFunction* const entry=module->GetFunctionByName(function);
REQUIRE(entry!=nullptr);
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(entry)>=0);
int result=context->Execute();
while(result==asEXECUTION_SUSPENDED)result=context->Execute();
context->Release();
fixture.engine->GarbageCollect(asGC_FULL_CYCLE);
into.trace.push_back(result==asEXECUTION_FINISHED?"finished":result==asEXECUTION_EXCEPTION?"exception":result==asEXECUTION_ABORTED?"aborted":"result "+std::to_string(result));
into.check(0);
world=nullptr;
}
};
std::string joined(const std::vector<std::string>& trace)
{
std::string all;
for(const std::string& line:trace)all.append(line).append("; ");
return all;
}
// Runs a script in its three forms, with and without the engine's line cues, and expects this trace.
void expect(const std::string& body,const std::vector<std::string>& trace)
{
for(const bool line_cues:{true,false}){
Forms forms(line_cues);
forms.build(body);
for(asIScriptModule* module:forms.modules){
CAPTURE(body);
CAPTURE(line_cues);
CAPTURE(std::string(module->GetName()));
World seen;
forms.run(module,seen);
CHECK(joined(seen.trace)==joined(trace));
CHECK(seen.broken==0);
}
}
}
const std::vector<std::string> nothing_left{"at 1:","finished","at 0:"};
}

TEST_CASE("a try block destroys its variables when an earlier block had one in the same place")
{
for(const char* type:{"mark a(2);","thing a(2);","counted a(2);","thing@ a=thing(2);","counted@ a=counted(2);","string a=text(2);","array<thing> a={thing(2),thing(3)};","thing b(2);callback@ a=callback(b.ping);"}){
const std::string declare(type);
expect("void main(){{"+declare+"}try{"+declare+"throw(\"x\");}catch{check(1);}}",nothing_left);
expect("void main(){for(int i=0;i<3;++i){"+declare+"}try{for(int i=0;i<3;++i){"+declare+"if(i==1)throw(\"x\");}}catch{check(1);}}",nothing_left);
}
}

TEST_CASE("every one of several try blocks in a function destroys its variables")
{
for(const char* type:{"mark a(2);","thing a(2);","counted@ a=counted(2);","string a=text(2);"}){
const std::string block="try{"+std::string(type)+"throw(\"x\");}catch{}";
expect("void main(){"+block+block+block+"check(1);}",nothing_left);
expect("void main(){for(int i=0;i<3;++i){"+block+block+"}check(1);}",nothing_left);
expect("void main(){try{"+block+block+type+"throw(\"x\");}catch{"+block+block+"}check(1);}",nothing_left);
expect("void main(){try{"+block+"}catch{}try{try{throw(\"x\");}catch{"+std::string(type)+"throw(\"y\");}}catch{check(1);}}",nothing_left);
}
}

TEST_CASE("a try block that catches an exception keeps the variables declared before it")
{
// Also one that took the place of a variable of an earlier try block, one with a try block around both, and one whose place later blocks use.
for(const char* type:{"mark a(2);","thing a(2);","counted a(2);","thing@ a=thing(2);"}){
const std::string declare(type);
const bool thing=declare.starts_with("thing");
const std::string alive=thing?"at 1: m0/500x1 c1/2x1":declare.starts_with("mark")?"at 1: m0/2x1":"at 1: c2/2x1";
const std::vector<std::string> kept{alive,"see 2: 2","finished","at 0:"};
expect("void main(){"+declare+"try{throw(\"x\");}catch{check(1);}see(2,a.number);}",kept);
expect("void main(){try{"+declare+"throw(\"x\");}catch{}{"+declare+"try{throw(\"x\");}catch{check(1);}see(2,a.number);}}",kept);
expect("void main(){{"+declare+"}try{"+declare+"try{throw(\"x\");}catch{check(1);}see(2,a.number);throw(\"y\");}catch{}}",kept);
expect("void main(){{"+declare+"try{throw(\"x\");}catch{check(1);}see(2,a.number);}{"+declare+"}try{"+declare+"}catch{}}",kept);
}
}

TEST_CASE("a try block at the start of a function keeps the parameters")
{
// The place of the declarations is that of the try block: nothing was executed in between. A string whose function began with a try block was
// a null reference in and behind the catch block, and the game crashed.
expect("void f(string a){try{throw(\"x\");}catch{see(1,a);}see(2,a);}void main(){f(\"kept\");}",{"see 1: kept","see 2: kept","finished","at 0:"});
expect("void f(mark a,thing b,thing@ c){try{throw(\"x\");}catch{check(1);}see(2,a.number);see(3,b.number);see(4,c.number);}void main(){f(mark(2),thing(3),thing(4));}",
{"at 1: m0/2x1 m0/500x2 c1/3x1 c1/4x1","see 2: 2","see 3: 3","see 4: 4","finished","at 0:"});
expect("class c{mark f(string a){try{throw(\"x\");}catch{see(1,a);}return mark(2);}}void main(){c o;see(2,o.f(\"kept\").number);}",{"see 1: kept","see 2: 2","finished","at 0:"});
// Parameters without a name, which live as long as the others.
expect("void f(mark,thing,thing@){try{throw(\"x\");}catch{check(1);}}void main(){f(mark(2),thing(3),thing(4));}",
{"at 1: m0/2x1 m0/500x2 c1/3x1 c1/4x1","finished","at 0:"});
}

TEST_CASE("a handle declared right before a try block or right at its start belongs where it stands")
{
expect("void main(){thing@ a;try{@a=thing(2);throw(\"x\");}catch{}see(1,a is null?-1:a.number);}",{"see 1: 2","finished","at 0:"});
expect("void main(){int n=2;thing@ a;try{@a=thing(n);throw(\"x\");}catch{}see(1,a is null?-1:a.number);}",{"see 1: 2","finished","at 0:"});
expect("void main(){try{thing@ a;@a=thing(2);throw(\"x\");}catch{check(1);}}",nothing_left);
expect("void main(){try{thing@ a;try{@a=thing(2);throw(\"x\");}catch{see(1,a is null?-1:a.number);}throw(\"y\");}catch{check(2);}}",{"see 1: 2","at 2:","finished","at 0:"});
expect("void main(){try{try{thing@ a;@a=thing(2);throw(\"x\");}catch{check(1);}}catch{}}",nothing_left);
// The try block ends with a return, so no jump over the catch block follows and the block ends right where the catch block begins.
expect("void main(){try{thing@ a;@a=thing(2);if(a.number==2)throw(\"x\");return;}catch{check(1);}}",nothing_left);
expect("void main(){{thing@ a;try{@a=thing(2);if(a.number==2)throw(\"x\");return;}catch{see(1,a.number);}}}",{"see 1: 2","finished","at 0:"});
// A block without code of its own that ends where the try block begins, or lies in it, or is around it.
expect("enum color{red}void main(){{color c;}thing@ a;try{@a=thing(2);throw(\"x\");}catch{see(1,a.number);}}",{"see 1: 2","finished","at 0:"});
expect("enum color{red}void main(){try{{color c;}thing@ a;@a=thing(2);throw(\"x\");}catch{check(1);}}",nothing_left);
expect("enum color{red}void main(){{color c;{thing@ a;try{@a=thing(2);throw(\"x\");}catch{see(1,a.number);}}}}",{"see 1: 2","finished","at 0:"});
expect("void main(){for(int i=0;i<2;++i){thing@ a;try{@a=thing(2);if(i==1)throw(\"x\");return;}catch{see(1,a.number);}}}",{"finished","at 0:"});
expect("void main(){{thing@ a;try{@a=thing(2);throw(\"x\");}catch{see(1,a.number);return;}}}",{"see 1: 2","finished","at 0:"});
}

TEST_CASE("a try block destroys the temporary objects of the statement that threw")
{
const std::string calls="first_mark(mark(2),mark(3),0);first_thing(thing(2),thing(3),0);";
expect("void t(mark a,thing b,string c){throw(\"x\");}void main(){"+calls+"try{"+calls+"t(mark(2),thing(3),text(4));}catch{check(1);}}",nothing_left);
expect("mark f(){throw(\"x\");return mark(1);}void main(){{array<mark> a={mark(2),mark(3)};}try{array<mark> a={mark(2),f()};}catch{check(1);}}",nothing_left);
expect("class bad{thing a;bad(){throw(\"x\");}}void main(){{thing b(2);}try{thing b(2);bad c;}catch{check(1);}}",nothing_left);
expect("void inner(){thing a(2);throw(\"x\");}void main(){{thing a(2);}try{thing a(2);call_back(inner);}catch{check(1);}}",nothing_left);
expect("void main(){{thing a(2);}try{thing a(2);counted@ none;see(1,none.number);}catch{check(1);}}",nothing_left);
expect("void main(){foreach(thing@ a:things_of(2,0)){see(2,a.number);}try{foreach(thing@ a:things_of(2,0)){throw(\"x\");}}catch{check(1);}}",{"see 2: 2","see 2: 3","at 1:","finished","at 0:"});
}

TEST_CASE("an instruction that throws in the middle of an expression leaves every object destroyed once")
{
// An instruction that throws itself stands behind whatever the expression did last: made a temporary object, which has to go, or destroyed
// one, which must not go again. A call that throws stands behind itself. Each of these throws, with what is declared before the statement.
struct Failure{
std::string before;
std::string expression;
};
const std::vector<Failure> failures{
{"int z=0;","(7/z)"},{"int z=0;","(7%z)"},{"uint z=0;","int(uint(7)/z)"},{"uint z=0;","int(uint(7)%z)"},
{"int64 z=0;","int(int64(7)/z)"},{"int64 z=0;","int(int64(7)%z)"},{"uint64 z=0;","int(uint64(7)/z)"},{"uint64 z=0;","int(uint64(7)%z)"},
{"float z=0;float y=7;","int(y/z)"},{"float z=0;float y=7;","int(y%z)"},{"double z=0;double y=7;","int(y/z)"},{"double z=0;double y=7;","int(y%z)"},
{"int y=-2147483647-1;","(y/minus_one)"},{"int y=-2147483647-1;","(y%minus_one)"},
{"int64 y=1;y<<=63;int64 z=-1;","int(y/z)"},{"int64 y=1;y<<=63;int64 z=-1;","int(y%z)"},
{"int z=1000;","(ten**z)"},{"uint y=10;uint z=1000;","int(y**z)"},{"int64 y=10;int64 z=1000;","int(y**z)"},{"uint64 y=10;uint64 z=1000;","int(y**z)"},
{"float y=10;float z=1000;","int(y**z)"},{"double y=10;double z=1000;","int(y**z)"},{"double y=10;int z=1000;","int(y**z)"},
{"plain@ o;","o.zero"},{"plain@ o;","o.get()"},{"thing@ o;","o.member.number"},{"thing@ o;","int(o.name.length())"},{"counted@ o;","o.number"},{"counted@ o;","o.get()"},
{"thing@ o;","o.plus(text(8),mark(8),1)"},{"counted@ o;","o.plus(mark(8),mark(9),1)"},{"thing@ o;","o.plus(text(8),mark(8),7/(ten-10))"},
{"link@ o;","o.get()"},{"chain o;","o.next.next.zero"},{"chain o;","o.next.hold.number"},{"array<plain@> o={null};int z=0;","o[z].zero"},{"array<plain@> o={null};int z=0;","o[z].get()"},
{"int z=1;","zeros[z]"},{"array<int>@ o;","o[0]"},{"array<int>@ o;","int(o.length())"},{"counting@ f;","f(1)"},{"taking@ f;","f(text(8),mark(8))"},
{"","borrowed(text(8),mark(8))"},{"plain@ o;","assigned(o)"},{"plain@ o;","(cast<chain>(o)).zero"},{"const dictionary@ d=dictionary();","int(d[\"a key that is not there\"])"},
{"","failing()"},{"int z=0;","int(text(8).substr(0,7/z).length())"}
};
const std::vector<std::string> statements{
"see(9,number_of(mark(2),mark(X)));","see(9,number_of(mark(X),mark(3)));","int n=number_of(mark(2),mark(3))+X;","mark m(2);mark n(number_of(m,mark(4))*X);",
"string s=text(2)+text(3)+X;","string s=\"\"+X+text(3);","array<string> l={text(2),text(3)+X,text(4)};","array<mark> l={mark(2),mark(X)};",
"thing@ t=first_thing(thing(2),thing(X),0);","counted@ c=first_counted(counted(X),counted(2),0);","thing t(2);t.member=mark(number_of(t.member,mark(3))+X);",
"thing t(2);t=thing(t.plus(text(3),mark(4),X));","for(int i=0;i<2;++i){string s=text(i);if(i==1)s+=text(3)+X;}","if(make_mark(2,0).number>X)return;"
};
const std::string types=R"(
class chain{int zero=0;chain@ next;thing@ hold;}
interface link{int get();}
class linked:link{int get(){return 0;}}
funcdef int taking(string,mark);
int assigned(const plain&in a){plain b;b=a;return b.zero;}
int failing(){mark a(6);throw("x");return 1;}
import int borrowed(string,mark) from "nowhere";
)";
for(const Failure& failure:failures){
std::string body=types;
std::string all;
for(std::size_t n=0;n<statements.size();++n){
std::string statement=statements[n];
statement.replace(statement.find('X'),1,failure.expression);
const std::string number_of_it=std::to_string(n);
body+="void uncaught"+number_of_it+"(){"+failure.before+statement+"}\n";
// Two in a row, the second of which uses the places again, around an object that stays.
body+="void caught"+number_of_it+"(){"+failure.before+"mark kept(77);try{"+statement+"}catch{check(1);}see(2,kept.number);try{"+statement+"}catch{check(3);}}\n";
all+="caught"+number_of_it+"();";
}
body+="void main(){"+all+"}\n";
for(const bool line_cues:{true,false}){
Forms forms(line_cues);
forms.build(body);
for(asIScriptModule* module:forms.modules){
CAPTURE(failure.before);
CAPTURE(failure.expression);
CAPTURE(line_cues);
CAPTURE(std::string(module->GetName()));
for(std::size_t n=0;n<statements.size();++n){
CAPTURE(statements[n]);
World uncaught;
forms.run(module,uncaught,("uncaught"+std::to_string(n)).c_str());
CHECK(joined(uncaught.trace)=="exception; at 0:; ");
CHECK(uncaught.broken==0);
World caught;
forms.run(module,caught,("caught"+std::to_string(n)).c_str());
CHECK(joined(caught.trace)=="at 1: m0/77x1; see 2: 77; at 3: m0/77x1; finished; at 0:; ");
CHECK(caught.broken==0);
}
}
}
}
}

TEST_CASE("a function that calls itself has made what its call returns only when the call has returned")
{
// The innermost function throws right behind the call. In the ones around it that is where the call returns to, or nearly, but theirs has not.
for(const char* throws:{"int y=n/z;","int y=n%z;","int y=n**(z+40);","o.zero=n;","int y=o.zero;","o.get();"}){
const std::string down="mark down(int n,int z,plain@ o){if(n==0)return mark(1);mark a=down(n-1,z,o);"+std::string(throws)+"return a;}";
expect(down+"void main(){try{plain@ none;down(4,0,none);}catch{check(1);}}",nothing_left);
expect(down+"void main(){plain@ none;down(4,0,none);}",{"exception","at 0:"});
}
expect("thing@ down(int n,plain@ o){if(n==0)return thing(1);thing@ a=down(n-1,o);o.zero=a.number;return a;}void main(){try{plain@ none;down(4,none);}catch{check(1);}}",nothing_left);
}

TEST_CASE("an exception belongs to the try block around the instruction that threw")
{
// The statement right before a try block, and the last one in it. Without line cues no instruction stands between them.
for(const char* fails:{"int z=0;int y=7/z;","counting@ f;f(1);","risk_always();","plain@ o;o.get();","script_risk_always();"}){
const std::string bad(fails);
const std::string functions="void risk_always(){throw(\"x\");}void script_risk_always(){mark a(5);risk_always();}";
expect(functions+"void main(){try{mark a(2);"+bad+"try{mark b(3);}catch{check(1);}}catch{check(2);}}",{"at 2:","finished","at 0:"});
expect(functions+"void main(){try{mark a(2);try{mark b(3);"+bad+"}catch{check(1);}}catch{check(2);}}",{"at 1: m0/2x1","finished","at 0:"});
expect(functions+"void f(){"+bad+"try{mark b(3);}catch{check(1);}}void main(){f();}",{"exception","at 0:"});
expect(functions+"void main(){try{mark b(3);}catch{check(1);}"+bad+"}",{"exception","at 0:"});
}
}

TEST_CASE("a function whose variables have no room on the stack has made none and catches nothing")
{
std::string numbers;
for(int n=0;n<200;++n)numbers+="int64 n"+std::to_string(n)+"=n;";
const std::string functions="int deep(string a,mark b,int n){return number_of(mark(4),mark(5))*0+deep(a,b,n+1);}\n"
"void catching(string a,mark b,int n){try{catching(a,b,n+1);}catch{throw(\"x\");}}\n"
"void f0(){deep(text(2),mark(3),0);}\nvoid f1(){try{thing t(6);deep(text(2),mark(3),0);}catch{check(1);}}\nvoid f2(){try{catching(text(2),mark(3),0);}catch{check(1);}}\nvoid f3(){catching(text(2),mark(3),0);}\n"
// The one without room begins with its try block, and nothing else would catch.
"void wide(){try{int64 n=0;"+numbers+"see(9,int(n));}catch{check(9);}}\nvoid f4(){mark a(2);narrow(0);}\nvoid narrow(int n){mark b(3);if(n>=0)wide();narrow(n+1);}";
for(const bool line_cues:{true,false}){
Forms forms(line_cues);
REQUIRE(forms.fixture.engine->SetEngineProperty(asEP_MAX_STACK_SIZE,64*1024)>=0);
forms.build(functions);
for(asIScriptModule* module:forms.modules)
for(int n=0;n<5;++n){
CAPTURE(line_cues);
CAPTURE(std::string(module->GetName()));
CAPTURE(n);
World seen;
forms.run(module,seen,("f"+std::to_string(n)).c_str());
std::erase_if(seen.trace,[](const std::string& line){return line=="see 9: 0";});
CHECK(joined(seen.trace)==(n==1||n==2?"at 1:; finished; at 0:; ":"exception; at 0:; "));
CHECK(seen.broken==0);
}
}
}

TEST_CASE("the constructor of an object that has no room on the stack leaves no argument behind")
{
// The function that makes the object passes the arguments on to the constructor: either of the two can be the one without room, or the caller. That
// depends on the size of the caller's variables.
std::string functions="class node{mark m;node(thing@ a,mark b){int64 x=1,y=2,z=3;m=b;}}\n";
constexpr int sizes=24;
std::string numbers;
for(int n=0;n<sizes;++n){
const std::string name=std::to_string(n);
functions+="void deep"+name+"(thing@ a,mark b,int n){node made(a,b);int s=n;"+numbers+"deep"+name+"(a,b,n+1);}\n"
"void f"+name+"(){try{deep"+name+"(thing(2),mark(3),0);}catch{check(1);}}\n";
numbers+="int n"+name+"=n;s+=n"+name+";";
}
Forms forms;
REQUIRE(forms.fixture.engine->SetEngineProperty(asEP_MAX_STACK_SIZE,16*1024)>=0);
forms.build(functions);
for(asIScriptModule* module:forms.modules)
for(int n=0;n<sizes;++n){
CAPTURE(std::string(module->GetName()));
CAPTURE(n);
World seen;
forms.run(module,seen,("f"+std::to_string(n)).c_str());
CHECK(joined(seen.trace)=="at 1:; finished; at 0:; ");
CHECK(seen.broken==0);
}
}

TEST_CASE("a call that cannot begin is reported with its own line")
{
// Not with that of the statement behind it.
const std::string source=std::string(prelude)+"interface link{int get();}import void borrowed() from \"nowhere\";\n"
"void f0(){counting@ f;\nf(1);\nint n=2;}\nvoid f1(){plain@ o;\no.get();\nint n=2;}\nvoid f2(){link@ o;\no.get();\nint n=2;}\nvoid f3(){\nborrowed();\nint n=2;}\n"
"void f4(){int z=0;\nint y=7/z;\nint n=2;}\nvoid f5(){plain@ o;\no.zero=1;\nint n=2;}\nvoid f6(){counted@ o;\no.get();\nint n=2;}\nvoid f7(){\nthrow(\"x\");\nint n=2;}\n";
Forms forms;
forms.build(source.substr(prelude.size()));
for(std::size_t form=0;form<2;++form)
for(int n=0;n<8;++n){
asIScriptFunction* const entry=forms.modules[form]->GetFunctionByName(("f"+std::to_string(n)).c_str());
REQUIRE(entry!=nullptr);
int first=0;
REQUIRE(entry->GetDeclaredAt(nullptr,&first,nullptr)>=0);
asIScriptContext* const context=forms.fixture.engine->CreateContext();
REQUIRE(context->Prepare(entry)>=0);
World quiet;
world=&quiet;
CHECK(context->Execute()==asEXECUTION_EXCEPTION);
CAPTURE(form);
CAPTURE(n);
CHECK(context->GetExceptionLineNumber()==first+1);
context->Release();
world=nullptr;
}
}

namespace {
// Looks at every mark a debugger would find on the script's stack: one that is not alive counts as broken.
int look_at_marks(asIScriptContext* context)
{
int found=0;
for(asUINT level=0;level<context->GetCallstackSize();++level)
for(int variable=0;variable<context->GetVarCount(level);++variable){
int type=0;
// Not references: one leads to the place for a function's result, where nothing is yet.
asETypeModifiers modifiers=asTM_NONE;
if(context->GetVar(static_cast<asUINT>(variable),level,nullptr,&type,&modifiers)<0||modifiers!=asTM_NONE||type!=context->GetEngine()->GetTypeIdByDecl("mark"))continue;
if(!context->IsVarInScope(static_cast<asUINT>(variable),level))continue;
if(const Mark* mark=static_cast<const Mark*>(context->GetAddressOfVar(static_cast<asUINT>(variable),level))){
mark->verify();
++found;
}
}
return found;
}
// Without arguments, so that the call can stand right behind what made an object.
void look_from_script()
{
asIScriptContext* const context=asGetActiveContext();
asIScriptFunction* const function=context->GetFunction(0)->GetModule()->GetFunctionByName("inner");
REQUIRE(context->PushState()>=0);
REQUIRE(context->Prepare(function)>=0);
CHECK(context->Execute()==asEXECUTION_FINISHED);
REQUIRE(context->PopState()>=0);
}
}

TEST_CASE("whoever looks at the variables sees the ones that are alive")
{
// From a native function, from one below which a script calls another, and when an exception is raised, before the stack is cleaned up.
for(const bool line_cues:{true,false}){
Forms forms(line_cues);
asIScriptEngine* const engine=forms.fixture.engine;
REQUIRE(engine->RegisterGlobalFunction("int look()",asFUNCTION(+[]{return look_at_marks(asGetActiveContext());}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void look_from_script()",asFUNCTION(look_from_script),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void raise()",asFUNCTION(raise),asCALL_CDECL)>=0);
forms.build("void inner(){mark c(4);see(1,look());}"
"void main(){{mark z(9);}mark a(2);look_from_script();mark b(3);look();}"
"mark risky(){mark d(5);mark e(6);int z=0;d=mark(7/z);return d;}"
"void raising(){{mark z(9);}mark a(2);mark b=risky();}"
"void calling(){{mark z(9);}mark a(2);counting@ none;none(1);mark b(3);}"
"void native(){{mark z(9);}mark a(2);raise();mark b(3);}");
struct Callback{
int found;
static void raised(asIScriptContext* context,Callback* self){self->found=look_at_marks(context);}
};
for(asIScriptModule* module:forms.modules){
CAPTURE(line_cues);
CAPTURE(std::string(module->GetName()));
World seen;
forms.run(module,seen);
CHECK(seen.broken==0);
if(module!=forms.modules[2])CHECK(joined(seen.trace)=="see 1: 2; finished; at 0:; ");
for(const auto& [name,count]:std::vector<std::pair<const char*,int>>{{"raising",3},{"calling",1},{"native",1}}){
CAPTURE(std::string(name));
World raised;
world=&raised;
asIScriptContext* const context=engine->CreateContext();
Callback callback{-1};
REQUIRE(context->SetExceptionCallback(asFUNCTION(Callback::raised),&callback,asCALL_CDECL)>=0);
REQUIRE(context->Prepare(module->GetFunctionByName(name))>=0);
CHECK(context->Execute()==asEXECUTION_EXCEPTION);
if(module!=forms.modules[2])CHECK(callback.found==count);
if(module!=forms.modules[2])CHECK(look_at_marks(context)==count);
context->Release();
CHECK(raised.broken==0);
CHECK(raised.live.empty());
world=nullptr;
}
}
}
}

namespace {
// The model: C++ objects whose lifetimes are those the script's should have. A handle, an object and a value are all a Ref.
struct Object{
World* home;
int kind;
int number;
std::vector<std::shared_ptr<Object>> parts;
Object(World& in,int what,int which):home(&in),kind(what),number(which){count(true);}
~Object(){count(false);}
Object(const Object&)=delete;
Object& operator=(const Object&)=delete;
void renumber(int which)
{
count(false);
number=which;
count(true);
}
void count(bool made) const
{
if(kind>=kind_text)return;
if(made)home->made(kind,number);
else home->gone(kind,number);
if(kind!=kind_thing)return;
if(made)home->made(kind_mark,member_number);
else home->gone(kind_mark,member_number);
}
};
using Ref=std::shared_ptr<Object>;
struct Thrown{};
// The model gave up: the run is too long.
struct TooLong{};
enum class Flow{next,leave_loop,next_round,leave_function};
struct Frame{
World& in;
std::vector<Ref> places;
Ref result;
Frame(World& home,std::size_t count):in(home),places(count){}
Ref make(int kind,int number) const{return std::make_shared<Object>(in,kind,number);}
Ref copy(const Ref& from) const
{
if(!from)throw Thrown();
Ref made=make(from->kind,from->number);
return made;
}
void risk(int site) const
{
if(in.decide(site))throw Thrown();
}
void check(int place) const
{
in.check(place);
if(in.trace.size()>600)throw TooLong();
}
};
using Evaluate=std::function<Ref(Frame&)>;
using Execute=std::function<Flow(Frame&)>;
struct Expression{
std::string text;
Evaluate evaluate;
};
// An expression that gives an int.
struct Amount{
std::string text;
std::function<int(Frame&)> evaluate;
};
struct Condition{
std::string text;
std::function<bool(Frame&)> evaluate;
};
// What an argument for a &out parameter may be.
struct Target{
std::string text;
std::function<void(Frame&)> evaluate;
};
struct Statement{
std::string text;
Execute execute;
};
struct Variable{
std::string name;
int place;
int kind;
bool handle;
// The kind of an array's elements, and whether they are handles.
int element=0;
bool element_handles=false;
};
struct Function{
std::string name;
std::vector<Variable> parameters;
// What it returns, or -1.
int result=-1;
Execute body;
std::size_t places=0;
};

class Generator {
public:
explicit Generator(std::uint32_t seed):random_(seed){}
// The script, and in functions.back() the model of its main().
std::string generate(std::vector<std::shared_ptr<Function>>& functions)
{
std::string all;
const int count=2+below(4);
for(int n=0;n<count;++n){
const bool last=n==count-1;
auto function=std::make_shared<Function>();
function->name=last?"main":"f"+std::to_string(n);
visible_.clear();
places_=0;
std::string list;
if(!last){
if(chance(60))function->result=below(4);
if(chance(75)){
const int parameters=1+below(3);
for(int p=0;p<parameters;++p){
const int kind=any_kind();
Variable parameter{chance(85)?"p"+std::to_string(p):"",places_++,kind,kind==kind_counted||(kind==kind_thing&&chance(50))};
list.append(list.empty()?"":",").append(type(parameter)).append(" ").append(parameter.name);
function->parameters.push_back(parameter);
if(!parameter.name.empty())visible_.push_back(parameter);
}
}
}
current_=function.get();
budget_=10+below(20);
// Most objects of a function are of one kind, so that its blocks use the same places for them.
favourite_=below(4);
Statement body=chance(25)?statements(0,true,&Generator::attempt,0):statements(0,!last&&chance(50));
if(function->result>=0){
const Expression value=returned();
const Statement last_one=with_prepared({"return "+value.text+";\n",[evaluate=value.evaluate](Frame& frame){
frame.result=evaluate(frame);
return Flow::leave_function;
}});
body.text+=last_one.text;
body.execute=[run=body.execute,finish=last_one.execute](Frame& frame){
const Flow flow=run(frame);
return flow==Flow::next?finish(frame):Flow::leave_function;
};
}
function->body=body.execute;
function->places=static_cast<std::size_t>(places_);
all+=(function->result<0?"void":function->result==kind_thing||function->result==kind_counted?std::string(names[function->result])+"@":std::string(names[function->result]))+" "+function->name+"("+list+")\n{\n"+body.text+"}\n";
functions.push_back(function);
callable_.push_back(function);
}
return all;
}
private:
static constexpr const char* names[]={"mark","thing","counted","string"};
// As in the helper functions of the prelude: make_text.
static constexpr const char* helpers[]={"mark","thing","counted","text"};
int below(int limit)
{
return static_cast<int>(random_()%static_cast<std::uint32_t>(limit));
}
bool chance(int percent)
{
return below(100)<percent;
}
int any_kind()
{
return chance(65)?favourite_:below(4);
}
int site()
{
return ++sites_+1000;
}
int number()
{
return 10+below(40);
}
static std::string type(const Variable& variable)
{
if(variable.kind==kind_array)return "array<"+std::string(names[variable.element])+(variable.element_handles?"@":"")+">";
return std::string(names[variable.kind])+(variable.handle?"@":"");
}
const Variable* find(int kind,bool values,bool handles)
{
std::vector<const Variable*> fitting;
for(const Variable& variable:visible_)
if(variable.kind==kind&&(variable.handle?handles:values))fitting.push_back(&variable);
return fitting.empty()?nullptr:fitting[static_cast<std::size_t>(below(static_cast<int>(fitting.size())))];
}
Variable declare(int kind,bool handle)
{
return {"v"+std::to_string(++variables_),places_++,kind,handle};
}
// The parameters' names and what they get. Some calls name the last ones, in any order.
std::string list(std::vector<std::pair<std::string,std::string>> arguments)
{
std::size_t named=arguments.size();
if(chance(40)){
named=chance(60)?0:static_cast<std::size_t>(below(static_cast<int>(arguments.size())));
for(std::size_t left=arguments.size()-named;left>1;--left)std::swap(arguments[named+left-1],arguments[named+static_cast<std::size_t>(below(static_cast<int>(left)))]);
}
std::string text="(";
for(std::size_t n=0;n<arguments.size();++n)text.append(n==0?"":",").append(n<named?"":arguments[n].first+":").append(arguments[n].second);
return text+")";
}
// What the helper function of this name gives for the site. Mostly it is called before the statement and kept in a variable: then no call stands
// between the instruction that throws and whatever the expression did before it.
std::string prepared(const std::string& variable_type,const std::string& function,int s)
{
const std::string call=function+"("+std::to_string(s)+")";
if(nothing_before_||chance(25))return variable_type.ends_with("@")||variable_type=="int"?call:variable_type+"("+call+")";
const std::string name="q"+std::to_string(s);
before_+=variable_type+" "+name+"="+call+";\n";
return name;
}
// The declarations that the statement just generated needs before it.
Statement with_prepared(Statement made)
{
made.text.insert(0,before_);
before_.clear();
if(!before_execute_.empty()){
made.execute=[before=std::exchange(before_execute_,{}),after=made.execute](Frame& frame){
for(const Execute& each:before)each(frame);
return after(frame);
};
}
return made;
}
// Something that has this number already, for a parameter that gives it the same: when that happens does not matter to the model. Its own
// expression is evaluated behind the call, and may call others with such parameters.
Target target(int kind,int n,int depth)
{
const std::string type_name=names[kind];
const std::string made=kind==kind_text?"text("+std::to_string(n)+")":type_name+"("+std::to_string(n)+")";
if(nothing_before_||chance(25)){
// Into an object that nothing else has, or into a member of a null handle.
const int s=site();
const std::string arguments="("+std::to_string(n)+","+std::to_string(s)+")";
if(kind==kind_thing)return {"things_of"+arguments+"[0]",[=](Frame& frame){frame.risk(s);}};
return {"maybe_thing"+arguments+(kind==kind_mark?".member":".name"),[=](Frame& frame){frame.risk(s);}};
}
const std::string name="o"+std::to_string(site());
const auto at=static_cast<std::size_t>(places_++);
if(chance(40)){
before_+=type_name+" "+name+"="+made+";\n";
before_execute_.push_back([=](Frame& frame){frame.places[at]=frame.make(kind,n);return Flow::next;});
return {name,[](Frame&){}};
}
before_+="array<"+type_name+"> "+name+"={"+made+"};\n";
before_execute_.push_back([=](Frame& frame){
frame.places[at]=frame.make(kind_array,0);
frame.places[at]->parts.push_back(frame.make(kind,n));
return Flow::next;
});
if(chance(50))return property_of(kind,name,depth);
const Amount index=index_amount(depth);
return {name+"["+index.text+"*0]",[=](Frame& frame){index.evaluate(frame);}};
}
Amount index_amount(int depth)
{
return depth>0&&chance(50)?filled(depth):amount(depth);
}
// The element of this array as a virtual property of a view of it, which has a variable or comes from a call. Its getter or setter is called
// only where the expression's value is needed or assigned, and until then the engine keeps the code of its index apart.
Target property_of(int kind,const std::string& array,int depth)
{
const std::string view="view_"+std::string(helpers[kind]);
const std::string name="w"+array;
before_+=view+" "+name+"("+array+");\n";
Target made{name,[](Frame&){}};
if(chance(30))made.text+=".me()";
else if(depth>0&&chance(50)){
const Expression one=expression(kind_text,depth-1);
made={name+".me("+one.text+")",[=](Frame& frame){one.evaluate(frame);}};
}
const auto behind=[&](const std::string& text,std::function<void(Frame&)> evaluate){
return Target{made.text+text,[first=made.evaluate,evaluate=std::move(evaluate)](Frame& frame){first(frame);evaluate(frame);}};
};
switch(below(5)){
case 0:return behind(kind==kind_thing&&chance(60)?".own":".it",[](Frame&){});
case 1:{
const Expression index=expression(kind_text,depth-1);
return behind(".by["+index.text+"]",[=](Frame& frame){index.evaluate(frame);});
}
case 2:{
const Expression index=chance(50)?shared_thing(depth-1):argument(kind_thing,depth-1);
return behind(".of["+index.text+"]",[=](Frame& frame){frame.copy(index.evaluate(frame));});
}
default:{
const Amount index=index_amount(depth);
return behind((chance(50)?".at[":"[")+index.text+"]",[=](Frame& frame){index.evaluate(frame);});
}
}
}
// The object that such a property gives.
Expression property(int kind,int depth)
{
const int n=number();
const std::string name="o"+std::to_string(site());
const auto at=static_cast<std::size_t>(places_++);
const std::string type_name=names[kind];
before_+="array<"+type_name+"> "+name+"={"+(kind==kind_text?"text":type_name)+"("+std::to_string(n)+")};\n";
before_execute_.push_back([=](Frame& frame){
frame.places[at]=frame.make(kind_array,0);
frame.places[at]->parts.push_back(frame.make(kind,n));
return Flow::next;
});
const Target from=property_of(kind,name,depth);
return {from.text,[=](Frame& frame){
from.evaluate(frame);
return frame.make(kind,n);
}};
}
// The number of a call that has &out parameters.
Amount filled(int depth)
{
const int n=number();
const int s=site();
const std::string which=std::to_string(n);
const std::string place=std::to_string(s);
if(chance(35)){
const Target one=target(kind_mark,n,depth-1);
const Target other=target(kind_text,n,depth-1);
return {"fill_both"+list({{"v",one.text},{"w",other.text},{"n",which},{"site",place}}),[=](Frame& frame){
frame.risk(s);
other.evaluate(frame);
one.evaluate(frame);
return n;
}};
}
const int kind=chance(40)?kind_text:below(2);
const Target only=target(kind,n,depth-1);
return {"fill_"+std::string(helpers[kind])+list({{"v",only.text},{"n",which},{"site",place}}),[=](Frame& frame){
frame.risk(s);
only.evaluate(frame);
return n;
}};
}
// Decides as pick(s) does, with other parts before or behind it, which may throw.
Condition condition(int s,int depth)
{
const Condition plain{"pick("+std::to_string(s)+")",[=](Frame& frame){return frame.in.decide(s);}};
if(depth<=0||!chance(40))return plain;
if(chance(40)){
const Condition more=condition(site(),depth-1);
if(chance(50))return {"("+more.text+"||"+plain.text+")",[=](Frame& frame){return more.evaluate(frame)||plain.evaluate(frame);}};
return {"("+plain.text+"&&"+more.text+")",[=](Frame& frame){return plain.evaluate(frame)&&more.evaluate(frame);}};
}
// Every amount is above 0.
const Amount part=amount(depth);
switch(below(3)){
case 0:return {"("+part.text+">0&&"+plain.text+")",[=](Frame& frame){part.evaluate(frame);return plain.evaluate(frame);}};
case 1:return {"("+plain.text+"&&"+part.text+">0)",[=](Frame& frame){return plain.evaluate(frame)&&part.evaluate(frame)>0;}};
default:return {"("+plain.text+"||"+part.text+"<0)",[=](Frame& frame){return plain.evaluate(frame)||part.evaluate(frame)<0;}};
}
}
// One that needs nothing before its statement: that would be the statement within, or happen once and not every time.
Condition lone_condition(int s,int depth)
{
const bool before=std::exchange(nothing_before_,true);
Condition made=condition(s,depth);
nothing_before_=before;
return made;
}
// A number that one of the engine's own instructions takes part in, which may throw: a division, a power, a member or a method of a handle that
// may be null, an array's element, or the call of a function handle that may be null. Some have temporary objects of their own.
Amount amount(int depth)
{
const int n=number();
if(depth<=0||!chance(35))return {std::to_string(n),[=](Frame&){return n;}};
if(chance(35))return filled(depth);
const int s=site();
// Mostly in a variable, too: a number in the script has an instruction of its own, which would stand in between.
std::string plain=std::to_string(n);
if(!nothing_before_&&chance(75)){
const std::string name="w"+std::to_string(s);
before_+="int "+name+"="+plain+";\n";
plain=name;
}
const std::string at="("+std::to_string(s)+")";
const std::string both="("+plain+","+std::to_string(s)+")";
const auto calculated=[=](const std::string& text){return Amount{"("+text+")",[=](Frame& frame){frame.risk(s);return n;}};};
switch(below(36)){
case 30:case 31:case 32:case 33:case 34:case 35:{
// The call has just destroyed its arguments when the instruction throws.
const Expression one=expression(kind_mark,depth-1);
const Expression other=expression(kind_mark,depth-1);
std::string text="(number_of"+list({{"a",one.text},{"b",other.text}});
switch(below(3)){
case 0:text+="/"+prepared("int","divisor",s);break;
case 1:text+="+"+prepared("plain@","maybe_plain",s)+".zero";break;
default:text+="+"+prepared("plain@","maybe_plain",s)+".get()";
}
return {text+")",[=](Frame& frame){
other.evaluate(frame);
const int which=one.evaluate(frame)->number;
frame.risk(s);
return which;
}};
}
case 0:return calculated(plain+"/"+prepared("int","divisor",s));
case 1:return calculated(plain+"+7%"+prepared("int","divisor",s));
case 2:return calculated("int(uint("+plain+")/"+prepared("uint","divisor",s)+")");
case 3:return calculated(plain+"+int(uint(7)%"+prepared("uint","divisor",s)+")");
case 4:return calculated("int(int64("+plain+")/"+prepared("int64","divisor",s)+")");
case 5:return calculated(plain+"+int(int64(7)%"+prepared("int64","divisor",s)+")");
case 6:return calculated("int(uint64("+plain+")/"+prepared("uint64","divisor",s)+")");
case 7:return calculated("int(double("+plain+")/"+prepared("double","divisor",s)+")");
case 8:return calculated(plain+"+int(double(7)%"+prepared("double","divisor",s)+")");
case 9:return calculated("int(float("+plain+")/"+prepared("float","divisor",s)+")");
case 10:return calculated(plain+"-1+"+prepared("int","lowest",s)+"/minus_one");
case 11:return calculated(plain+"+int("+prepared("int64","lowest_wide",s)+"%minus_one)");
case 12:return calculated(plain+"-1+ten**"+prepared("int","power",s));
case 13:return calculated(plain+"-1+int(double(ten)**"+prepared("double","power",s)+")");
case 14:return calculated(plain+"-1+int(int64(ten)**"+prepared("int64","power",s)+")");
case 15:return calculated(plain+"+zeros[1-"+prepared("int","divisor",s)+"]");
case 16:return calculated(prepared("counting@","maybe_function",s)+"("+plain+")");
case 23:return calculated(plain+"+"+prepared("plain@","maybe_plain",s)+".zero");
case 24:return calculated(plain+"+"+prepared("plain@","maybe_plain",s)+".get()");
case 25:return calculated(plain+"+"+prepared("array<int>@","maybe_zeros",s)+"[0]");
case 26:return calculated(plain+"-1+int("+prepared("array<int>@","maybe_zeros",s)+".length())");
case 17:return calculated("maybe_thing"+both+".number");
case 18:return calculated("maybe_thing"+both+".get()");
case 19:return calculated("maybe_counted"+both+".number");
case 20:return calculated("maybe_counted"+both+".get()");
case 21:case 22:{
// A handle that may be null in a variable, whose number changes.
const Variable* const found=find(below(2)?kind_thing:kind_counted,false,true);
if(!found)break;
return {found->name+(chance(50)?".number":".get()"),[place=static_cast<std::size_t>(found->place)](Frame& frame){
if(!frame.places[place])throw Thrown();
return frame.places[place]->number;
}};
}
default:break;
}
// Arguments of a call that cannot begin, or whose last one throws.
const Amount last=amount(depth-1);
const Expression value=expression(kind_mark,depth-1);
const Execute arguments=[=](Frame& frame){value.evaluate(frame);last.evaluate(frame);frame.risk(s);return Flow::next;};
if(chance(35))return {"(number_of"+list({{"a",value.text},{"b","mark("+last.text+","+std::to_string(s)+")"}})+"*0+"+plain+")",[=](Frame& frame){arguments(frame);return n;}};
if(chance(50))return {"(maybe_thing"+both+".plus"+list({{"a","text(8)"},{"b",value.text},{"n",last.text}})+"*0+"+plain+")",[=](Frame& frame){arguments(frame);return n;}};
return {"(maybe_counted"+both+".plus(mark(8),"+value.text+","+last.text+")*0+"+plain+")",[=](Frame& frame){arguments(frame);return n;}};
}
// A number for the parameter that says where a function may throw, which may throw before that.
Amount place_of(int s,int depth)
{
const std::string plain=std::to_string(s);
if(!chance(25))return {plain,[=](Frame&){return s;}};
const Amount part=amount(depth);
return {part.text+"*0+"+plain,[=](Frame& frame){part.evaluate(frame);return s;}};
}
// A variable's object, but reached in a way that leaves it in a temporary variable of the engine's.
Expression shared_thing(int depth)
{
const Variable* const found=find(kind_thing,true,false);
if(!found)return expression(kind_thing,depth);
const Expression variable{found->name,[place=static_cast<std::size_t>(found->place)](Frame& frame){return frame.places[place];}};
if(chance(30))return {"same_thing("+variable.text+")",variable.evaluate};
const Condition which=condition(site(),depth);
const Expression other=expression(kind_thing,depth);
return {"("+which.text+"?"+other.text+":"+variable.text+")",[=](Frame& frame){return (which.evaluate(frame)?other:variable).evaluate(frame);}};
}
// A call that returns a reference and whose &out argument is assigned only at the end of the statement.
Expression kept_text(int depth)
{
const int which=number();
const int place=site();
const int target_kind=chance(50)?kind_mark:kind_text;
const Target only=target(target_kind,which,depth);
return {"keep_"+std::string(helpers[target_kind])+"("+only.text+","+std::to_string(which)+","+std::to_string(place)+")",[=](Frame& frame){
frame.risk(place);
only.evaluate(frame);
return frame.make(kind_text,8);
}};
}
// What a function returns. The assignments to &out arguments stand between making that and leaving the function.
Expression returned()
{
return current_->result==kind_text&&chance(60)?kept_text(2):expression(current_->result,2);
}
// For a parameter that is no handle: what a virtual property gives is constant, so no handle can be made of it.
Expression argument(int kind,int depth)
{
return kind==kind_thing&&depth>0&&!nothing_before_&&chance(20)?property(kind,depth):expression(kind,depth);
}
// An expression that gives an object of this kind, for a variable, an argument or nothing at all. It may throw, but writes no trace.
Expression expression(int kind,int depth)
{
if(depth>0&&!nothing_before_&&(kind==kind_mark||kind==kind_text)&&chance(10))return property(kind,depth);
const std::string name=helpers[kind];
const Amount n=amount(depth);
const Amount s=place_of(site(),depth);
const std::string start="("+n.text;
const std::string end=","+s.text+")";
// The arguments and then the call.
const Evaluate risky=[=](Frame& frame){
const int which=n.evaluate(frame);
frame.risk(s.evaluate(frame));
return frame.make(kind,which);
};
const int choice=depth<=0?below(3):below(11);
if(choice==0)return {name+start+")",[=](Frame& frame){return frame.make(kind,n.evaluate(frame));}};
if(choice==1)return {(kind==kind_text?"make_text":name)+start+end,risky};
if(choice==2||choice==3){
if(const Variable* variable=find(kind,true,false))return {variable->name,[place=variable->place](Frame& frame){return frame.places[static_cast<std::size_t>(place)];}};
return {"make_"+name+start+end,risky};
}
if(choice==4){
const std::vector<std::string> ways{"converted_","held_","got_","boxed_","listed_","heir_","last_"};
return {(kind==kind_thing&&chance(70)?ways[static_cast<std::size_t>(below(static_cast<int>(ways.size())))]:"make_")+name+list({{"n",n.text},{"site",s.text}}),risky};
}
if(choice==8&&kind==kind_mark){
if(chance(50))return {"marks_of"+start+end+"[1-divisor("+s.text+")]",risky};
return {"maybe_thing"+start+end+".member",[=](Frame& frame){
n.evaluate(frame);
frame.risk(s.evaluate(frame));
return frame.make(kind,member_number);
}};
}
if(choice==9&&kind==kind_text&&chance(40))return kept_text(depth);
if((choice==8||choice==9)&&kind==kind_text){
// Strings joined with numbers: one temporary string after the other.
const Amount middle=amount(depth);
const Expression more=expression(kind,depth-1);
const std::string joined=chance(50)?"text(8)+"+middle.text+"+"+more.text+"+"+n.text:more.text+"+text(8)+\" and \"+"+middle.text+"+"+n.text;
const Amount kept=amount(depth-1);
return {"cut("+joined+","+kept.text+")",[=](Frame& frame){
middle.evaluate(frame);
more.evaluate(frame);
n.evaluate(frame);
return frame.make(kind,kept.evaluate(frame));
}};
}
if(choice==10){
// Only one of the two is evaluated.
const Condition which=condition(site(),depth-1);
const Expression one=expression(kind,depth-1);
const Expression other=expression(kind,depth-1);
return {"("+which.text+"?"+one.text+":"+other.text+")",[=](Frame& frame){return (which.evaluate(frame)?one:other).evaluate(frame);}};
}
const Expression first=choice==5&&kind==kind_thing&&chance(70)?shared_thing(depth-1):argument(kind,depth-1);
// What some of these do to their parameter must not reach the variable it came from.
if(choice==5)return {(kind==kind_counted||chance(40)?"pass_":chance(60)?"take_":"spoil_")+name+list({{"v",first.text},{"site",s.text}}),[=](Frame& frame){
Ref value=first.evaluate(frame);
frame.risk(s.evaluate(frame));
return kind==kind_counted?value:frame.copy(value);
}};
const Expression second=argument(kind,depth-1);
return {"first_"+name+list({{"a",first.text},{"b",second.text},{"site",s.text}}),[=](Frame& frame){
Ref value=first.evaluate(frame);
second.evaluate(frame);
frame.risk(s.evaluate(frame));
return kind==kind_counted?value:frame.copy(value);
}};
}
// The statements of one block, which destroys its variables however it is left.
Statement statements(int depth,bool bare,Statement (Generator::*start)(int)=nullptr,int start_place=0)
{
const std::size_t visible_before=visible_.size();
const int place_before=places_;
std::vector<Statement> list;
if(start)list.push_back((this->*start)(start_place));
else if(!bare)list.push_back(checked());
const int count=1+below(5);
for(int n=0;n<count&&budget_>0;++n){
--budget_;
list.push_back(with_prepared(statement(depth)));
if(chance(55))list.push_back(checked());
if(chance(35))list.push_back(seen());
}
const int place_after=places_;
visible_.resize(visible_before);
Statement all;
for(const Statement& each:list)all.text+=each.text;
all.execute=[=](Frame& frame){
struct Leave{
Frame& frame;
int from;
int to;
~Leave()
{
for(int place=to;place-->from;)frame.places[static_cast<std::size_t>(place)].reset();
}
};
const Leave leave{frame,place_before,place_after};
for(const Statement& each:list)
if(const Flow flow=each.execute(frame);flow!=Flow::next)return flow;
return Flow::next;
};
return all;
}
Statement checked()
{
const int place=site();
return {"check("+std::to_string(place)+");\n",[=](Frame& frame){frame.check(place);return Flow::next;}};
}
// Reads a variable, which has to be whole.
Statement seen()
{
if(visible_.empty())return checked();
const Variable variable=visible_[static_cast<std::size_t>(below(static_cast<int>(visible_.size())))];
const int place=site();
const std::string start="see("+std::to_string(place)+","+variable.name;
const auto at=static_cast<std::size_t>(variable.place);
if(variable.kind==kind_text)return {start+");\n",[=](Frame& frame){frame.in.see_text(place,long_text(frame.places[at]->number));return Flow::next;}};
if(variable.kind==kind_array)return {start+".length());\n",[=](Frame& frame){frame.in.see(place,static_cast<int>(frame.places[at]->parts.size()));return Flow::next;}};
const std::string text=variable.handle?start+" is null?-1:"+variable.name+".number);\n":start+".number);\n";
return {text,[=](Frame& frame){frame.in.see(place,frame.places[at]?frame.places[at]->number:-1);return Flow::next;}};
}
Statement declaration()
{
if(chance(15))return array();
const int kind=any_kind();
const bool handle=(kind==kind_thing||kind==kind_counted)&&chance(50);
// Generated before the variable is visible, but its place is taken: the engine gives it one first, too.
const Variable variable=declare(kind,handle);
const auto at=static_cast<std::size_t>(variable.place);
const std::string start=type(variable)+" "+variable.name;
if(handle&&chance(35)){
visible_.push_back(variable);
return {start+";\n",[=](Frame&){return Flow::next;}};
}
if((kind==kind_mark||kind==kind_thing)&&!handle&&chance(15)){
visible_.push_back(variable);
return {start+";\n",[=](Frame& frame){frame.places[at]=frame.make(kind,default_number);return Flow::next;}};
}
if(kind==kind_counted&&!handle){
const int n=number();
const int s=site();
visible_.push_back(variable);
return {start+"("+std::to_string(n)+","+std::to_string(s)+");\n",[=](Frame& frame){frame.risk(s);frame.places[at]=frame.make(kind,n);return Flow::next;}};
}
const Expression value=expression(kind,2);
visible_.push_back(variable);
if(handle)return {start+"="+value.text+";\n",[=](Frame& frame){frame.places[at]=value.evaluate(frame);return Flow::next;}};
return {start+"="+value.text+";\n",[=](Frame& frame){frame.places[at]=frame.copy(value.evaluate(frame));return Flow::next;}};
}
Statement array()
{
Variable variable=declare(kind_array,false);
variable.element=chance(70)?below(2):kind_text;
variable.element_handles=variable.element==kind_thing&&chance(50);
const auto at=static_cast<std::size_t>(variable.place);
std::vector<Expression> values;
std::string text;
const int count=1+below(3);
for(int n=0;n<count;++n){
values.push_back(expression(variable.element,1));
text.append(n?",":"").append(values.back().text);
}
visible_.push_back(variable);
const bool handles=variable.element_handles;
return {type(variable)+" "+variable.name+"={"+text+"};\n",[=](Frame& frame){
Ref made=frame.make(kind_array,0);
for(const Expression& value:values){
const Ref part=value.evaluate(frame);
made->parts.push_back(handles?part:frame.copy(part));
}
frame.places[at]=made;
return Flow::next;
}};
}
Statement assignment()
{
const int kind=any_kind();
if(kind==kind_thing||kind==kind_counted){
if(const Variable* found=find(kind,false,true)){
const Expression value=expression(kind,2);
const auto at=static_cast<std::size_t>(found->place);
if(chance(15))return {"@"+found->name+"=null;\n",[=](Frame& frame){frame.places[at]=nullptr;return Flow::next;}};
return {"@"+found->name+"="+value.text+";\n",[=](Frame& frame){frame.places[at]=value.evaluate(frame);return Flow::next;}};
}
}
if(kind==kind_counted)return declaration();
const Variable* const found=find(kind,true,false);
if(!found)return declaration();
const auto at=static_cast<std::size_t>(found->place);
if(kind!=kind_thing&&chance(40)){
const int n=number();
const int s=site();
return {"out_"+std::string(helpers[kind])+"("+found->name+","+std::to_string(n)+","+std::to_string(s)+");\n",[=](Frame& frame){frame.risk(s);frame.places[at]->renumber(n);return Flow::next;}};
}
const Expression value=expression(kind,2);
return {found->name+"="+value.text+";\n",[=](Frame& frame){
const Ref from=value.evaluate(frame);
frame.places[at]->renumber(from->number);
return Flow::next;
}};
}
Statement insertion()
{
const Variable* const found=find(kind_array,true,false);
if(!found)return array();
const auto at=static_cast<std::size_t>(found->place);
const Expression value=expression(found->element,2);
return {found->name+".insert_last("+value.text+");\n",[=,handles=found->element_handles](Frame& frame){
const Ref from=value.evaluate(frame);
frame.places[at]->parts.push_back(handles?from:frame.copy(from));
return Flow::next;
}};
}
// A block of its own: "{...}".
Statement block(int depth,bool bare)
{
const Statement inner=statements(depth+1,bare);
return {"{\n"+inner.text+"}\n",inner.execute};
}
static bool ends_loop(Flow& flow)
{
if(flow==Flow::next_round)flow=Flow::next;
if(flow==Flow::next)return false;
if(flow==Flow::leave_loop)flow=Flow::next;
return true;
}
Statement loop(int depth)
{
const std::size_t visible_before=visible_.size();
const int rounds=1+below(3);
const std::string counter="i"+std::to_string(++variables_);
const int choice=below(5);
++loops_;
Statement made;
if(choice==0){
// An object that lives as long as the loop, and a step that may throw.
const Variable variable=declare(kind_thing,false);
const auto at=static_cast<std::size_t>(variable.place);
const int n=number();
const int s=site();
visible_.push_back(variable);
const Statement body=block(depth,chance(50));
made={"{int "+counter+"=0;\nfor(thing "+variable.name+"("+std::to_string(n)+");"+counter+"<"+std::to_string(rounds)+";risk("+std::to_string(s)+"))\n{++"+counter+";\n"+body.text+"}}\n",[=](Frame& frame){
struct Leave{
Ref& place;
~Leave(){place.reset();}
};
const Leave leave{frame.places[at]};
frame.places[at]=frame.make(kind_thing,n);
for(int round=0;round<rounds;frame.risk(s)){
++round;
Flow flow=body.execute(frame);
if(ends_loop(flow))return flow;
}
return Flow::next;
}};
}else if(choice==1){
const bool things=chance(50);
const Variable variable=declare(things?kind_thing:kind_mark,things);
const auto at=static_cast<std::size_t>(variable.place);
const int n=number();
const int s=site();
visible_.push_back(variable);
const Statement body=block(depth,chance(50));
made={"foreach("+type(variable)+" "+variable.name+":"+(things?"things_of(":"marks_of(")+std::to_string(n)+","+std::to_string(s)+"))\n"+body.text,[=](Frame& frame){
frame.risk(s);
const Ref range=frame.make(kind_array,0);
for(int part=0;part<2;++part)range->parts.push_back(frame.make(variable.kind,n+part));
struct Leave{
Ref& place;
~Leave(){place.reset();}
};
for(const Ref& part:range->parts){
const Leave leave{frame.places[at]};
frame.places[at]=things?part:frame.copy(part);
Flow flow=body.execute(frame);
if(ends_loop(flow))return flow;
}
return Flow::next;
}};
}else{
const Statement body=block(depth,chance(50));
const Condition ends=lone_condition(site(),2);
const std::string limit=counter+"<"+std::to_string(rounds)+"&&!"+ends.text;
const std::string start=choice==2?"for(int "+counter+"=0;"+limit+";++"+counter+")\n"+body.text:choice==3?"{int "+counter+"=0;\nwhile("+limit+")\n{++"+counter+";\n"+body.text+"}}\n":"{int "+counter+"=0;\ndo\n{++"+counter+";\n"+body.text+"}while("+limit+");}\n";
made={start,[=](Frame& frame){
for(int round=0;round<rounds;++round){
if((choice!=4||round>0)&&ends.evaluate(frame))return Flow::next;
Flow flow=body.execute(frame);
if(ends_loop(flow))return flow;
}
return Flow::next;
}};
}
--loops_;
visible_.resize(visible_before);
return made;
}
// Gives the handle at this place, which has just been declared, its first value.
Statement first_value(int place)
{
nothing_before_=true;
const Expression value=expression(kind_thing,1);
nothing_before_=false;
const auto at=static_cast<std::size_t>(place);
for(const Variable& variable:visible_)
if(variable.place==place)return {"@"+variable.name+"="+value.text+";\n",[=](Frame& frame){frame.places[at]=value.evaluate(frame);return Flow::next;}};
return checked();
}
Statement handle_and_value(int)
{
const Variable variable=declare(kind_thing,true);
visible_.push_back(variable);
Statement both=first_value(variable.place);
both.text.insert(0,"thing@ "+variable.name+";\n");
return both;
}
Statement attempt(int depth)
{
// Some have a handle declared where the engine sees no code between the declaration and the start of the block: before it or in it.
std::string before;
Statement within;
if(chance(20)){
const Variable variable=declare(kind_thing,true);
visible_.push_back(variable);
before="thing@ "+variable.name+";\n";
within=statements(depth+1,true,&Generator::first_value,variable.place);
}else{
within=chance(15)?statements(depth+1,true,&Generator::handle_and_value):statements(depth+1,chance(70));
}
const Statement after=block(depth,chance(20));
return {before+"try\n{\n"+within.text+"}\n"+"catch\n"+after.text,[=](Frame& frame){
try{
return within.execute(frame);
}
catch(const Thrown&){
}
return after.execute(frame);
}};
}
Statement choose(int depth)
{
const int s=site();
if(chance(50)){
const Statement one=block(depth,chance(50));
const Statement other=block(depth,chance(50));
const Condition which=lone_condition(s,2);
return {"if("+which.text+")\n"+one.text+"else\n"+other.text,[=](Frame& frame){return which.evaluate(frame)?one.execute(frame):other.execute(frame);}};
}
// Falls through from the first case to the second.
const int s2=site();
const Statement zero=block(depth,chance(50));
const Statement one=block(depth,chance(50));
const Statement other=block(depth,chance(50));
return {"switch((pick("+std::to_string(s)+")?0:1)+(pick("+std::to_string(s2)+")?0:1))\n{\ncase 0:\n"+zero.text+"case 1:\n"+one.text+"break;\ndefault:\n"+other.text+"}\n",[=](Frame& frame){
const int value=(frame.in.decide(s)?0:1)+(frame.in.decide(s2)?0:1);
Flow flow=Flow::next;
if(value==0)flow=zero.execute(frame);
if(flow==Flow::next&&value<=1)flow=one.execute(frame);
if(flow==Flow::next&&value>1)flow=other.execute(frame);
return flow==Flow::leave_loop?Flow::next:flow;
}};
}
Statement call()
{
if(callable_.empty())return risk();
const std::shared_ptr<Function> function=callable_[static_cast<std::size_t>(below(static_cast<int>(callable_.size())))];
if(function->parameters.empty()&&function->result<0&&chance(60)){
return {"call_back("+function->name+");\n",[=](Frame& frame){
Frame inner(frame.in,function->places);
function->body(inner);
return Flow::next;
}};
}
std::vector<Expression> arguments;
std::string text;
for(const Variable& parameter:function->parameters){
// By value a new object is made here: whether the engine copies one that is already temporary is its own business.
Expression value;
const int n=number();
const int s=site();
if(parameter.handle&&chance(20)){
value={"null",[](Frame&){return Ref();}};
}else if(parameter.handle){
value=expression(parameter.kind,1);
}else{
const int kind=parameter.kind;
const std::string start=kind==kind_text?"make_text(":std::string(names[kind])+"(";
value={start+std::to_string(n)+","+std::to_string(s)+")",[=](Frame& frame){frame.risk(s);return frame.make(kind,n);}};
}
text.append(arguments.empty()?"":",").append(value.text);
arguments.push_back(value);
}
return {function->name+"("+text+");\n",[=](Frame& frame){
Frame inner(frame.in,function->places);
for(std::size_t n=0;n<arguments.size();++n)inner.places[n]=arguments[n].evaluate(frame);
function->body(inner);
return Flow::next;
}};
}
Statement risk()
{
const int s=site();
const int choice=below(7);
const Execute execute=[=](Frame& frame){frame.risk(s);return Flow::next;};
if(choice>=5){
const int place=site();
const Amount shown=amount(2);
const std::string start="see("+std::to_string(place)+",";
if(choice==5)return {start+shown.text+");\n",[=](Frame& frame){frame.in.see(place,shown.evaluate(frame));return Flow::next;}};
return {"if("+shown.text+">0)"+start+"1);\n",[=](Frame& frame){shown.evaluate(frame);frame.in.see(place,1);return Flow::next;}};
}
if(choice==4){
// Into a member of a handle that may be null.
const int n=number();
const Expression value=expression(kind_mark,2);
return {"maybe_thing("+std::to_string(n)+","+std::to_string(s)+").member="+value.text+";\n",[=](Frame& frame){value.evaluate(frame);frame.risk(s);return Flow::next;}};
}
if(choice==0)return {"risk("+std::to_string(s)+");\n",execute};
if(choice==1)return {"script_risk("+std::to_string(s)+");\n",execute};
if(choice==2)return {"if(pick("+std::to_string(s)+"))throw(\"thrown\");\n",execute};
const Variable* const found=find(below(2)?kind_thing:kind_counted,false,true);
if(!found)return {"risk("+std::to_string(s)+");\n",execute};
const int place=site();
return {"see("+std::to_string(place)+","+found->name+".number);\n",[=,at=static_cast<std::size_t>(found->place)](Frame& frame){
if(!frame.places[at])throw Thrown();
frame.in.see(place,frame.places[at]->number);
return Flow::next;
}};
}
// A delegate keeps its object alive.
Statement delegate()
{
const Variable* const found=find(kind_thing,true,false);
if(!found)return declaration();
const Variable holder=declare(kind_array,false);
const auto from=static_cast<std::size_t>(found->place);
const auto at=static_cast<std::size_t>(holder.place);
std::string text="callback@ "+holder.name+"=callback("+found->name+".ping);\n";
const bool called=chance(60);
if(called)text+=holder.name+"();\n";
return {text,[=](Frame& frame){
frame.places[at]=frame.places[from];
if(called)frame.risk(ping_site);
return Flow::next;
}};
}
Statement leave()
{
const Condition leaves=condition(site(),2);
const std::string start="if("+leaves.text+")";
if(loops_>0&&chance(70)){
if(chance(50))return {start+"continue;\n",[=](Frame& frame){return leaves.evaluate(frame)?Flow::next_round:Flow::next;}};
return {start+"break;\n",[=](Frame& frame){return leaves.evaluate(frame)?Flow::leave_loop:Flow::next;}};
}
if(current_->result<0)return {start+"return;\n",[=](Frame& frame){return leaves.evaluate(frame)?Flow::leave_function:Flow::next;}};
const Expression value=returned();
return {start+"return "+value.text+";\n",[=](Frame& frame){
if(!leaves.evaluate(frame))return Flow::next;
frame.result=value.evaluate(frame);
return Flow::leave_function;
}};
}
Statement discarded()
{
const int kind=below(4);
const int s=site();
const Expression value=expression(kind,2);
return {"pass_"+std::string(helpers[kind])+"("+value.text+","+std::to_string(s)+");\n",[=](Frame& frame){
const Ref kept=value.evaluate(frame);
frame.risk(s);
return Flow::next;
}};
}
Statement statement(int depth)
{
const int choice=below(100);
if(depth<4){
if(choice<22)return attempt(depth);
if(choice<29)return block(depth,chance(50));
if(choice<36)return loop(depth);
if(choice<42)return choose(depth);
}
if(choice<64)return declaration();
if(choice<70)return assignment();
if(choice<74)return insertion();
if(choice<82)return call();
if(choice<89)return risk();
if(choice<93)return delegate();
if(choice<96)return leave();
return discarded();
}
std::mt19937 random_;
std::vector<Variable> visible_;
std::vector<std::shared_ptr<Function>> callable_;
Function* current_=nullptr;
int places_=0;
int variables_=0;
int sites_=0;
int budget_=0;
int favourite_=0;
std::string before_;
std::vector<Execute> before_execute_;
bool nothing_before_=false;
int loops_=0;
};

struct Totals{
int scripts=0;
int runs=0;
int stops=0;
int lines=0;
};
// Generates the script of a seed and runs it with several choices of places that throw. False when something differed.
bool compare(std::uint32_t seed,Totals& totals)
{
std::vector<std::shared_ptr<Function>> functions;
const std::string source=Generator(seed).generate(functions);
// A third without line cues: then no instruction parts one statement from the next.
Forms forms(seed%3!=0);
forms.build(source,seed%4==1?"thing@":seed%4==2?"const thing@&in":"const thing&in",seed%5==1?"thing@&in":seed%5==2?"const thing@&in":"const thing&in");
++totals.scripts;
for(std::uint32_t run=0;run<8;++run){
World expected;
expected.run=seed*8U+run;
expected.rate=run<1?0U:run<4?12U:run<6?6U:3U;
const Function& entry=*functions.back();
bool too_long=false;
{
Frame frame(expected,entry.places);
std::string result="finished";
try{
entry.body(frame);
}
catch(const Thrown&){
result="exception";
}
catch(const TooLong&){
too_long=true;
}
expected.trace.push_back(result);
}
if(too_long)continue;
expected.check(0);
for(asIScriptModule* module:forms.modules){
World seen;
seen.run=expected.run;
seen.rate=expected.rate;
forms.run(module,seen);
++totals.runs;
totals.lines+=static_cast<int>(seen.trace.size());
const auto differs=[&](const World& script,const char* how){
if(script.trace==expected.trace&&script.broken==0)return false;
std::size_t line=0;
while(line<script.trace.size()&&line<expected.trace.size()&&script.trace[line]==expected.trace[line])++line;
FAIL_CHECK("seed ",seed,", run ",run,", ",std::string(module->GetName()),how,script.stop_at,", broken ",script.broken,", left ",script.trace.back(),", line ",line,"\nthe script: ",line<script.trace.size()?script.trace[line]:"-","\nthe model:  ",line<expected.trace.size()?expected.trace[line]:"-","\n",source);
return true;
};
if(differs(seen,", not stopped "))return false;
// Again, but stopped at one of its steps, whatever runs there: a function, a constructor, a destructor, also one of the clean-up. What it
// did until then is the same, and everything is destroyed. Then suspended there and resumed, which changes nothing.
for(int stop=0;stop<5&&seen.steps>0;++stop){
World stopped;
stopped.run=expected.run;
stopped.rate=expected.rate;
const std::size_t chosen=(expected.run*2654435761U+static_cast<std::uint32_t>(totals.runs)*2246822519U+static_cast<std::uint32_t>(stop)*3266489917U)>>8;
stopped.stop_at=stop<2&&!seen.destructions.empty()?seen.destructions[chosen%seen.destructions.size()]:1+static_cast<int>(chosen%static_cast<std::size_t>(seen.steps));
stopped.resumes=stop==4;
forms.run(module,stopped);
if(!stopped.resumes&&stopped.trace.size()>=2&&stopped.trace[stopped.trace.size()-2]=="aborted"&&stopped.trace.size()<=expected.trace.size()+1&&stopped.trace.back()==expected.trace.back()&&stopped.broken==0&&std::equal(stopped.trace.begin(),stopped.trace.end()-2,expected.trace.begin())){
++totals.stops;
continue;
}
if(differs(stopped,stopped.resumes?", suspended at ":", stopped at "))return false;
}
}
}
return true;
}
}

TEST_CASE("random scripts destroy what a model of them destroys, when and as often as it does")
{
std::uint32_t first=1;
std::uint32_t count=100;
if(const char* const wanted=std::getenv("ZODIAC_EXCEPTION_SEEDS")){
char* end=nullptr;
first=static_cast<std::uint32_t>(std::strtoul(wanted,&end,10));
if(*end==':')count=static_cast<std::uint32_t>(std::strtoul(end+1,nullptr,10));
}
Totals totals;
int different=0;
for(std::uint32_t seed=first;seed-first<count&&different<3;++seed)
if(!compare(seed,totals))++different;
CHECK(different==0);
MESSAGE(totals.scripts," random scripts, ",totals.runs," runs, ",totals.stops," of them stopped early once more, ",totals.lines," lines of trace compared");
}
