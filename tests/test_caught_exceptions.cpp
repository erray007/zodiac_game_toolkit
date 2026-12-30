// Tests what a try block that catches an exception destroys: every object made within it, once and before the catch block runs, and none made
// before it (cmake/patches/angelscript-caught-exception.patch). Before the patch the engine judged a variable by the first one of the function
// that had used its place on the stack: a local variable was never destroyed when an earlier block had one of its type, and a parameter or a
// handle declared right before a try block at the start of a function was destroyed although the function went on using it.
// Every script runs three times: compiled from source, loaded from bytecode, and loaded from bytecode without debug info, as a release has it.
// - The named cases, one for each way a place on the stack is used again or looks as if it were.
// - Random scripts against a model: functions with blocks, loops, switches, try and catch, calls (nested ones from native code too), value types
//   on the stack, reference types with destructors, handles, strings, arrays and temporary objects, and exceptions from script functions,
//   constructors and native functions at random places. Each script is generated together with a C++ function that does the same on C++
//   objects, whose lifetimes the compiler takes care of. Between any two statements both write down which objects are alive.
//   ZODIAC_EXCEPTION_SEEDS=<first>:<count> runs other seeds than the fixed ones, for a longer search.
// CI also runs this test under AddressSanitizer (ci.yml), which reports a double destruction, a leak or a freed object used again.
#include "script_fixture.hpp"
#include <core/types/script_calls.hpp>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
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
void made(int kind,int number)
{
++live[{kind,number}];
}
void gone(int kind,int number)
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
bool decide(int site) const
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
world->gone(kind_mark,number);
number=other.number;
world->made(kind_mark,number);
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
REQUIRE(engine->RegisterFuncdef("void callback()")>=0);
REQUIRE(engine->RegisterGlobalFunction("void call_back(callback@+)",asFUNCTION(call_back),asCALL_GENERIC)>=0);
REQUIRE(engine->RegisterGlobalFunction("void made(int)",asFUNCTION(+[](int number){world->made(kind_thing,number);}),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void gone(int)",asFUNCTION(+[](int number){world->gone(kind_thing,number);}),asCALL_CDECL)>=0);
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
thing& opAssign(const thing&in other){gone(number);number=other.number;made(number);return this;}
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
array<mark>@ marks_of(int n,int site){array<mark> a={mark(n),mark(n+1)};risk(site);return a;}
array<thing@>@ things_of(int n,int site){array<thing@> a={thing(n),thing(n+1)};risk(site);return a;}
)";

struct Stream:asIBinaryStream{
std::string bytes;
std::size_t position=0;
int Read(void* place,asUINT size) override
{
if(size>bytes.size()-position)return -1;
std::memcpy(place,bytes.data()+position,size);
position+=size;
return 0;
}
int Write(const void* data,asUINT size) override
{
bytes.append(static_cast<const char*>(data),size);
return 0;
}
};
// A script from source, from bytecode, and from bytecode without debug info.
struct Forms{
ScriptFixture fixture;
std::vector<asIScriptModule*> modules;
explicit Forms(bool line_cues=true)
{
add_types(fixture.engine);
REQUIRE(fixture.engine->SetEngineProperty(asEP_BUILD_WITHOUT_LINE_CUES,!line_cues)>=0);
}
void build(const std::string& body)
{
const std::string source=std::string(prelude)+body;
modules.clear();
asIScriptModule* const compiled=fixture.engine->GetModule("source",asGM_ALWAYS_CREATE);
REQUIRE(compiled->AddScriptSection("source",source.c_str())>=0);
fixture.messages.clear();
const int built=compiled->Build();
if(built<0)MESSAGE(body);
CAPTURE(fixture.messages);
REQUIRE(built>=0);
modules.push_back(compiled);
for(const bool strip:{false,true}){
Stream stream;
REQUIRE(compiled->SaveByteCode(&stream,strip)>=0);
asIScriptModule* const loaded=fixture.engine->GetModule(strip?"stripped":"bytecode",asGM_ALWAYS_CREATE);
REQUIRE(loaded->LoadByteCode(&stream)>=0);
modules.push_back(loaded);
}
}
// Runs "void main()" of one of the three. The world then ends with the result and what is still alive.
void run(asIScriptModule* module,World& into)
{
world=&into;
asIScriptFunction* const entry=module->GetFunctionByDecl("void main()");
REQUIRE(entry!=nullptr);
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(entry)>=0);
const int result=context->Execute();
context->Release();
fixture.engine->GarbageCollect(asGC_FULL_CYCLE);
into.trace.push_back(result==asEXECUTION_FINISHED?"finished":result==asEXECUTION_EXCEPTION?"exception":"result "+std::to_string(result));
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
const Expression value=expression(function->result,2);
body.text+="return "+value.text+";\n";
body.execute=[run=body.execute,evaluate=value.evaluate](Frame& frame){
const Flow flow=run(frame);
if(flow==Flow::next)frame.result=evaluate(frame);
return Flow::leave_function;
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
// An expression that gives an object of this kind, for a variable, an argument or nothing at all. It may throw, but writes no trace.
Expression expression(int kind,int depth)
{
const std::string name=helpers[kind];
const int n=number();
const int s=site();
const std::string end=","+std::to_string(s)+")";
const int choice=depth<=0?below(3):below(8);
if(choice==0){
if(kind==kind_text)return {"text("+std::to_string(n)+")",[=](Frame& frame){return frame.make(kind,n);}};
return {name+"("+std::to_string(n)+")",[=](Frame& frame){return frame.make(kind,n);}};
}
if(choice==1){
if(kind==kind_text)return {"make_text("+std::to_string(n)+end,[=](Frame& frame){frame.risk(s);return frame.make(kind,n);}};
return {name+"("+std::to_string(n)+end,[=](Frame& frame){frame.risk(s);return frame.make(kind,n);}};
}
if(choice==2||choice==3){
if(const Variable* variable=find(kind,true,false))return {variable->name,[place=variable->place](Frame& frame){return frame.places[static_cast<std::size_t>(place)];}};
return {"make_"+name+"("+std::to_string(n)+end,[=](Frame& frame){frame.risk(s);return frame.make(kind,n);}};
}
if(choice==4)return {"make_"+name+"("+std::to_string(n)+end,[=](Frame& frame){frame.risk(s);return frame.make(kind,n);}};
const Expression first=expression(kind,depth-1);
if(choice==5)return {"pass_"+name+"("+first.text+end,[=](Frame& frame){
Ref value=first.evaluate(frame);
frame.risk(s);
return kind==kind_counted?value:frame.copy(value);
}};
const Expression second=expression(kind,depth-1);
return {"first_"+name+"("+first.text+","+second.text+end,[=](Frame& frame){
Ref value=first.evaluate(frame);
second.evaluate(frame);
frame.risk(s);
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
list.push_back(statement(depth));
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
const int choice=below(4);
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
const std::string limit=counter+"<"+std::to_string(rounds);
const std::string start=choice==2?"for(int "+counter+"=0;"+limit+";++"+counter+")\n"+body.text:"{int "+counter+"=0;\nwhile("+limit+")\n{++"+counter+";\n"+body.text+"}}\n";
made={start,[=](Frame& frame){
for(int round=0;round<rounds;++round){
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
const Expression value=expression(kind_thing,1);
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
return {"if(pick("+std::to_string(s)+"))\n"+one.text+"else\n"+other.text,[=](Frame& frame){return frame.in.decide(s)?one.execute(frame):other.execute(frame);}};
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
const int choice=below(4);
const Execute execute=[=](Frame& frame){frame.risk(s);return Flow::next;};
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
const int s=site();
const std::string start="if(pick("+std::to_string(s)+"))";
if(loops_>0&&chance(70)){
if(chance(50))return {start+"continue;\n",[=](Frame& frame){return frame.in.decide(s)?Flow::next_round:Flow::next;}};
return {start+"break;\n",[=](Frame& frame){return frame.in.decide(s)?Flow::leave_loop:Flow::next;}};
}
if(current_->result<0)return {start+"return;\n",[=](Frame& frame){return frame.in.decide(s)?Flow::leave_function:Flow::next;}};
const Expression value=expression(current_->result,2);
return {start+"return "+value.text+";\n",[=](Frame& frame){
if(!frame.in.decide(s))return Flow::next;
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
int loops_=0;
};

struct Totals{
int scripts=0;
int runs=0;
int lines=0;
};
// Generates the script of a seed and runs it with several choices of places that throw. False when something differed.
bool compare(std::uint32_t seed,Totals& totals)
{
std::vector<std::shared_ptr<Function>> functions;
const std::string source=Generator(seed).generate(functions);
Forms forms;
forms.build(source);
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
if(seen.trace==expected.trace&&seen.broken==0)continue;
std::size_t line=0;
while(line<seen.trace.size()&&line<expected.trace.size()&&seen.trace[line]==expected.trace[line])++line;
FAIL_CHECK("seed ",seed,", run ",run,", ",std::string(module->GetName()),", broken ",seen.broken,", line ",line,"\nthe script: ",line<seen.trace.size()?seen.trace[line]:"-","\nthe model:  ",line<expected.trace.size()?expected.trace[line]:"-","\n",source);
return false;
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
MESSAGE(totals.scripts," random scripts, ",totals.runs," runs, ",totals.lines," lines of trace compared");
}
