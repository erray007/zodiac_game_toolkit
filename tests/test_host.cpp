#include "script_fixture.hpp"
#include <atomic>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using zodiac_test::ScriptFixture;

namespace {
const zodiac_host* g_abi=nullptr;
void greet(zodiac_call* call)
{
size_t length=0;
const char* data=g_abi->arg_string(call,0,&length);
std::string result="merhaba ";
result.append(data,length);
g_abi->ret_string(call,result.data(),result.size());
}
bool g_string_not_copied=false;
void inspect_string(zodiac_call* call)
{
size_t length=0;
const char* data=g_abi->arg_string(call,0,&length);
const zodiac::String* original=static_cast<const zodiac::String*>(reinterpret_cast<asIScriptGeneric*>(call)->GetArgObject(0));
g_string_not_copied=original!=nullptr&&data==original->data()&&length==static_cast<size_t>(original->byte_length());
}
int native_add(int a,int b)
{
return a+b;
}
void two_words(zodiac_call* call)
{
zodiac_array* words=g_abi->ret_array(call,"string",2);
REQUIRE(words!=nullptr);
g_abi->array_push_string(words,"kanka",5);
g_abi->array_push_string(words,"kral",4);
}
void three_numbers(zodiac_call* call)
{
zodiac_array* numbers=g_abi->ret_array(call,"int",0);
REQUIRE(numbers!=nullptr);
for(int32_t value=1;value<=3;++value)g_abi->array_push_int32(numbers,value*10);
}
zodiac_array* g_bad_array=reinterpret_cast<zodiac_array*>(1);
void bad_element_type(zodiac_call* call)
{
g_bad_array=g_abi->ret_array(call,"float",1);
}
void sum_doubles(zodiac_call* call)
{
zodiac_array* values=g_abi->arg_array(call,0);
double total=0;
const uint32_t length=g_abi->array_length(values);
for(uint32_t index=0;index<length;++index)total+=g_abi->array_get_double(values,index);
g_abi->ret_double(call,total);
}
void join_strings(zodiac_call* call)
{
zodiac_array* values=g_abi->arg_array(call,0);
std::string joined;
const uint32_t length=g_abi->array_length(values);
for(uint32_t index=0;index<length;++index){
size_t size=0;
const char* data=g_abi->array_get_string(values,index,&size);
joined.append(data,size);
}
g_abi->ret_string(call,joined.data(),joined.size());
}
void mix_numbers(zodiac_call* call)
{
const int32_t small=g_abi->arg_int32(call,0);
const int64_t big=g_abi->arg_int64(call,1);
const float single=g_abi->arg_float(call,2);
const double precise=g_abi->arg_double(call,3);
const int flag=g_abi->arg_bool(call,4);
g_abi->ret_double(call,flag?double(small)+double(big)+double(single)+precise:-1.0);
}
void widen_int8(zodiac_call* call)
{
g_abi->ret_int64(call,int64_t(g_abi->arg_int32(call,0))*2);
}
void fail(zodiac_call* call)
{
g_abi->set_exception(call,"plugin failed");
}
int g_user_value=41;
void read_user_data(zodiac_call* call)
{
g_abi->ret_int32(call,*static_cast<int*>(g_abi->call_user_data(call))+1);
}
struct Counter{
int references=1;
int value=0;
};
int g_live_counters=0;
void counter_add_ref(void* object)
{
++static_cast<Counter*>(object)->references;
}
void counter_release(void* object)
{
Counter* counter=static_cast<Counter*>(object);
if(--counter->references==0){
delete counter;
--g_live_counters;
}
}
void counter_factory(zodiac_call* call)
{
++g_live_counters;
g_abi->ret_object(call,new Counter());
}
void counter_add(zodiac_call* call)
{
Counter* counter=static_cast<Counter*>(g_abi->call_object(call));
counter->value+=g_abi->arg_int32(call,0);
g_abi->ret_int32(call,counter->value);
}
void noop(zodiac_call*)
{
}
void return_first(zodiac_call* call)
{
g_abi->ret_object(call,g_abi->arg_object(call,0));
}
void return_both_in_turn(zodiac_call* call)
{
g_abi->ret_object(call,g_abi->arg_object(call,0));
g_abi->ret_object(call,g_abi->arg_object(call,1));
}
void return_first_then_null(zodiac_call* call)
{
g_abi->ret_object(call,g_abi->arg_object(call,0));
g_abi->ret_object(call,nullptr);
}
void release_first_counter(zodiac_call* call)
{
counter_release(g_abi->arg_object(call,0));
}
void add_counter_type(zodiac_host* host)
{
REQUIRE(g_abi->register_ref_type(host,"counter",counter_add_ref,counter_release)==ZODIAC_OK);
REQUIRE(g_abi->register_factory(host,"counter","counter@ f()",counter_factory,nullptr)==ZODIAC_OK);
}
enum class As{function,method,factory};
struct HandleCase{
const char* declaration;
// The global variable "kept", whose references are counted, and the statement that is run ten times.
const char* kept;
const char* call;
zodiac_generic_fn fn=noop;
As as=As::function;
};
// How many references ten calls leave on "kept", which the script itself holds once.
int left_references(const HandleCase& one)
{
ScriptFixture fixture;
g_abi=fixture.abi();
add_counter_type(fixture.abi());
if(one.as==As::function)REQUIRE(g_abi->register_function(fixture.abi(),one.declaration,one.fn,nullptr)==ZODIAC_OK);
else if(one.as==As::method)REQUIRE(g_abi->register_method(fixture.abi(),"counter",one.declaration,one.fn,nullptr)==ZODIAC_OK);
else REQUIRE(g_abi->register_factory(fixture.abi(),"counter",one.declaration,one.fn,nullptr)==ZODIAC_OK);
const std::string script=std::string(one.kept)+"counter g_counter;void main(){for(int i=0;i<10;++i){try{"+one.call+"}catch{}}}";
REQUIRE(fixture.run(script.c_str(),"void main()")==asEXECUTION_FINISHED);
asIScriptModule* const module=fixture.engine->GetModule("test");
const int index=module->GetGlobalVarIndexByName("kept");
REQUIRE(index>=0);
int type_id=0;
REQUIRE(module->GetGlobalVar(static_cast<asUINT>(index),nullptr,nullptr,&type_id)>=0);
void* const kept=module->GetAddressOfGlobalVar(static_cast<asUINT>(index));
REQUIRE(kept!=nullptr);
if(type_id==fixture.engine->GetTypeIdByDecl("counter")){
const int left=static_cast<const Counter*>(kept)->references-1;
// They are the plugin's, so nobody else would.
for(int i=0;i<left;++i)counter_release(kept);
return left;
}
return static_cast<const zodiac::ScriptArray*>(kept)->ref_count()-1;
}
constexpr const char* kept_strings="array<string> kept={\"a\",\"b\"};";
constexpr const char* kept_counter="counter kept;";
}

TEST_CASE("an array passed by handle keeps no reference of the call")
{
for(const HandleCase& one:{
HandleCase{"void f(array<string>@)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@ names)",kept_strings,"f(kept);"},
HandleCase{"void f( array < string > @names )",kept_strings,"f(kept);"},
HandleCase{"void f(array<int>@)","array<int> kept={1};","f(kept);"},
HandleCase{"void f(array<double>@)","array<double> kept={1.5};","f(kept);"},
HandleCase{"void f(array<counter@>@)","array<counter@> kept={g_counter};","f(kept);"},
HandleCase{"void f(array<array<int>@>@)","array<array<int>@> kept(1);","f(kept);"},
HandleCase{"void f(int[]@)","array<int> kept={1};","f(kept);"},
HandleCase{"void f(const array<string>@)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@ const names)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@,array<string>@)",kept_strings,"f(kept,kept);"},
HandleCase{"void f(array<string>@,array<string>@)",kept_strings,"f(kept,null);"},
// The host leaves it to the engine where the declaration already does.
HandleCase{"void f(array<string>@+)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@ const + names)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@+,array<string>@)",kept_strings,"f(kept,kept);"},
// No handles: there is nothing to release.
HandleCase{"void f(const array<string> &in)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string> &in)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@ &in)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@ const &in)",kept_strings,"f(kept);"},
// What stands behind a default value is a parameter again, and what stands in it is none.
HandleCase{"void f(int n=(1,2),array<string>@ names=null)",kept_strings,"f(1,kept);"},
HandleCase{"void f(string s=\"@,(\\\"\",string t='@,)',array<string>@ names=null)",kept_strings,"f(\"\",\"\",kept);"},
HandleCase{"void f(array<string>@ names=null,array<string>@ more=array<string>())",kept_strings,"f(kept);f(kept,kept);"},
HandleCase{"void f(array<string>@=null,array<string>@ const=null)",kept_strings,"f(kept);f(kept,kept);"},
HandleCase{"void f(/*@,(*/array<string>/*)*/@/*+*/names)",kept_strings,"f(kept);"},
// The function or something before it raises a script exception.
HandleCase{"void f(array<string>@)",kept_strings,"f(kept);",fail},
HandleCase{"void f(array<string>@,int)",kept_strings,"int zero=0;f(kept,1/zero);"},
HandleCase{"void f(int,array<string>@)",kept_strings,"int zero=0;f(1/zero,kept);"},
HandleCase{"void f(array<string>@)",kept_strings,"g_counter.f(kept);",noop,As::method},
HandleCase{"void f(array<string>@)",kept_strings,"g_counter.f(kept);",fail,As::method},
HandleCase{"counter@ f(array<string>@)",kept_strings,"counter made(kept);",counter_factory,As::factory},
}){
CAPTURE(std::string(one.declaration));
CAPTURE(std::string(one.call));
CHECK(left_references(one)==0);
}
}

TEST_CASE("what a refused registration with an array handle reports is the plugin's declaration")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"void f(array<string>@)",noop,nullptr)==ZODIAC_OK);
CHECK(g_abi->register_function(fixture.abi(),"void f(array<string>@)",noop,nullptr)==ZODIAC_E_ALREADY_REGISTERED);
CHECK(g_abi->register_function(fixture.abi(),"void g(array<string>@,array<missing>@)",noop,nullptr)==ZODIAC_E_DECLARATION);
REQUIRE(fixture.logs.size()==2);
CHECK(fixture.logs[0].message=="module test: cannot register \"void f(array<string>@)\": already registered");
CHECK(fixture.logs[1].message=="module test: cannot register \"void g(array<string>@,array<missing>@)\": invalid declaration");
}

TEST_CASE("an argument that is returned by ret_object is given back once")
{
for(const HandleCase& one:{
HandleCase{"array<string>@ f(array<string>@)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@ f(array<string>@)",kept_strings,"array<string>@ got=f(kept);@got=f(got);",return_first},
HandleCase{"array<string>@ f(array<string>@)",kept_strings,"f(null);",return_first},
HandleCase{"array<string>@ f(array<string>@+)",kept_strings,"f(kept);",return_first},
// Here the engine itself adds the reference of the result.
HandleCase{"array<string>@+ f(array<string>@+)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@+ f(array<string>@)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@ f(array<string>@)",kept_strings,"f(kept);",return_first_then_null},
HandleCase{"array<string>@ f(array<string>@,array<string>@)",kept_strings,"f(kept,kept);",return_first},
HandleCase{"array<string>@ f(array<string>@,array<string>@)",kept_strings,"f(kept,kept);",return_both_in_turn},
HandleCase{"array<string>@ f(array<string>@,array<string>@)",kept_strings,"f(kept,array<string>());f(array<string>(),kept);",return_both_in_turn},
// Not a handle: the call is refused, and the argument is still released only once.
HandleCase{"const array<string> &f(array<string>@)",kept_strings,"f(kept);",return_first},
}){
CAPTURE(std::string(one.declaration));
CAPTURE(std::string(one.call));
CHECK(left_references(one)==0);
}
}

TEST_CASE("a handle of a plugin's own type is the function's to release unless the declaration says otherwise")
{
CHECK(left_references({"void f(counter@)",kept_counter,"f(kept);"})==10);
CHECK(left_references({"void f(counter@)",kept_counter,"f(kept);",release_first_counter})==0);
CHECK(left_references({"void f(counter@+)",kept_counter,"f(kept);"})==0);
CHECK(left_references({"void f(counter@+)",kept_counter,"f(kept);",fail})==0);
CHECK(left_references({"counter@ f(counter@)",kept_counter,"f(kept);",return_first})==0);
CHECK(left_references({"void f(counter@,array<string>@)",kept_strings,"f(g_counter,kept);",release_first_counter})==0);
CHECK(left_references({"void f(array<string>@,counter@)",kept_counter,"f(array<string>(),kept);"})==10);
CHECK(left_references({"void f(const counter &in)",kept_counter,"f(kept);"})==0);
}

TEST_CASE("the kit's other objects passed by handle go when the script lets go of them")
{
g_live_counters=0;
ScriptFixture fixture;
g_abi=fixture.abi();
add_counter_type(fixture.abi());
REQUIRE(fixture.engine->RegisterFuncdef("void callback()")>=0);
REQUIRE(g_abi->register_function(fixture.abi(),"void take_dictionary(dictionary@)",noop,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"void take_array(array<counter@>@)",noop,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"void take_callback(callback@)",noop,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("class held{counter c;void call(){}}\nvoid main(){for(int i=0;i<10;++i){take_dictionary(dictionary={{\"c\",counter()}});array<counter@> list={counter()};take_array(list);held h;take_callback(callback(h.call));take_callback(null);}}","void main()")==asEXECUTION_FINISHED);
fixture.engine->GarbageCollect(asGC_FULL_CYCLE);
CHECK(g_live_counters==0);
}

TEST_CASE("host table carries version and size")
{
ScriptFixture fixture;
g_abi=fixture.abi();
CHECK(g_abi->abi_version==ZODIAC_ABI_VERSION);
CHECK(g_abi->struct_size==sizeof(zodiac_host));
CHECK(fixture.host.current_module()=="test");
}

TEST_CASE("generic function receives string and returns string")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"string greet(const string &in)",greet,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("string main(){return greet(\"kanka\");}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="merhaba kanka");
}

TEST_CASE("arg_string points into the script string without copying")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"void inspect(const string &in)",inspect_string,nullptr)==ZODIAC_OK);
g_string_not_copied=false;
REQUIRE(fixture.run("void main(){string s=\"a string long enough to live on the heap\";inspect(s);}","void main()")==asEXECUTION_FINISHED);
CHECK(g_string_not_copied);
}

TEST_CASE("native fast path rejects non-primitive declarations")
{
ScriptFixture fixture;
g_abi=fixture.abi();
auto fn=reinterpret_cast<void(*)(void)>(&native_add);
CHECK(g_abi->register_native_function(fixture.abi(),"void f(string)",fn)==ZODIAC_E_NOT_PRIMITIVE);
CHECK(g_abi->register_native_function(fixture.abi(),"int f(int &in)",fn)==ZODIAC_E_NOT_PRIMITIVE);
CHECK(g_abi->register_native_function(fixture.abi(),"string f(int)",fn)==ZODIAC_E_NOT_PRIMITIVE);
CHECK(g_abi->register_native_function(fixture.abi(),"int f(int",fn)==ZODIAC_E_DECLARATION);
CHECK(g_abi->register_native_function(fixture.abi(),"int add(int, int)",nullptr)==ZODIAC_E_INVALID_ARGUMENT);
REQUIRE(g_abi->register_native_function(fixture.abi(),"int add(int, int)",fn)==ZODIAC_OK);
REQUIRE(fixture.run("bool main(){return add(2,3)==5;}","bool main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnByte()==1);
CHECK(fixture.logs.size()==5);
CHECK(fixture.logs.front().message=="module test: cannot register \"void f(string)\": only primitive types are allowed on the native fast path");
}

TEST_CASE("primitive arguments and return values convert to the declared types")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"double mix(int, int64, float, double, bool)",mix_numbers,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"int64 widen(int8)",widen_int8,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("double main(){return mix(1,10000000000,0.5f,0.25,true)+double(widen(-4));}","double main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDouble()==doctest::Approx(10000000001.75-8.0));
}

TEST_CASE("returned string array")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"array<string>@ words()",two_words,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("string main(){array<string>@ w=words();return w.length()+\":\"+w[0]+\",\"+w[1];}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="2:kanka,kral");
}

TEST_CASE("returned int array grows past its reservation")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"array<int>@ numbers()",three_numbers,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("int main(){array<int>@ n=numbers();return int(n.length())*1000+n[0]+n[1]+n[2];}","int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==3060);
}

TEST_CASE("ret_array with an unknown element type returns null and logs")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"array<float>@ bad()",bad_element_type,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("bool main(){return bad() is null;}","bool main()")==asEXECUTION_FINISHED);
CHECK(g_bad_array==nullptr);
CHECK(fixture.context->GetReturnByte()==1);
REQUIRE(fixture.logs.size()==1);
CHECK(fixture.logs.front().level==ZODIAC_LOG_ERROR);
}

TEST_CASE("array arguments are readable")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"double sum(const array<double> &in)",sum_doubles,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"string join(array<string>@)",join_strings,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("string main(){array<double> d={1.5,2.5};array<string> s={\"a\",\"b\",\"c\"};return join(s)+sum(d);}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="abc4");
}

TEST_CASE("set_exception becomes a script exception")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"void fail()",fail,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("void main(){fail();}","void main()")==asEXECUTION_EXCEPTION);
CHECK(fixture.exception_string()=="plugin failed");
}

TEST_CASE("script try/catch catches a plugin exception")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"void fail()",fail,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("string main(){try{fail();}catch{return getExceptionInfo();}return \"not caught\";}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="plugin failed");
}

TEST_CASE("user data reaches the generic function")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"int user_value()",read_user_data,&g_user_value)==ZODIAC_OK);
REQUIRE(fixture.run("int main(){return user_value();}","int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==42);
}

TEST_CASE("ref type with factory and method")
{
g_live_counters=0;
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_ref_type(fixture.abi(),"counter",counter_add_ref,counter_release)==ZODIAC_OK);
REQUIRE(g_abi->register_factory(fixture.abi(),"counter","counter@ f()",counter_factory,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_method(fixture.abi(),"counter","int add(int)",counter_add,nullptr)==ZODIAC_OK);
CHECK(g_abi->register_method(fixture.abi(),"missing","int add(int)",counter_add,nullptr)==ZODIAC_E_UNKNOWN_TYPE);
REQUIRE(fixture.run("int main(){counter c;counter@ other=c;c.add(2);return other.add(3);}","int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==5);
fixture.release_context();
CHECK(g_live_counters==0);
}
CHECK(g_live_counters==0);
}

TEST_CASE("duplicate registration")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"int dup()",noop,nullptr)==ZODIAC_OK);
CHECK(g_abi->register_function(fixture.abi(),"int dup()",noop,nullptr)==ZODIAC_E_ALREADY_REGISTERED);
REQUIRE(g_abi->register_ref_type(fixture.abi(),"thing",counter_add_ref,counter_release)==ZODIAC_OK);
CHECK(g_abi->register_ref_type(fixture.abi(),"thing",counter_add_ref,counter_release)==ZODIAC_E_ALREADY_REGISTERED);
REQUIRE(g_abi->register_factory(fixture.abi(),"thing","thing@ f()",counter_factory,nullptr)==ZODIAC_OK);
CHECK(g_abi->register_factory(fixture.abi(),"thing","thing@ f()",counter_factory,nullptr)==ZODIAC_E_ALREADY_REGISTERED);
REQUIRE(g_abi->register_method(fixture.abi(),"thing","int add(int)",counter_add,nullptr)==ZODIAC_OK);
CHECK(g_abi->register_method(fixture.abi(),"thing","int add(int)",counter_add,nullptr)==ZODIAC_E_ALREADY_REGISTERED);
auto fn=reinterpret_cast<void(*)(void)>(&native_add);
CHECK(g_abi->register_native_function(fixture.abi(),"int dup()",fn)==ZODIAC_E_ALREADY_REGISTERED);
REQUIRE(fixture.logs.size()==5);
CHECK(fixture.logs.front().level==ZODIAC_LOG_ERROR);
CHECK(fixture.logs.front().message=="module test: cannot register \"int dup()\": already registered");
// Rejected duplicates must not poison the engine configuration.
CHECK(fixture.run("void main(){}","void main()")==asEXECUTION_FINISHED);
}

TEST_CASE("call-time accessors work from concurrent script contexts")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"string greet(const string &in)",greet,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"double mix(int, int64, float, double, bool)",mix_numbers,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("bool main(){for(int i=0;i<200;++i){if(greet(\"kanka\")!=\"merhaba kanka\"||mix(1,2,0.5f,0.25,true)!=3.75)return false;}return true;}","bool main()")==asEXECUTION_FINISHED);
asIScriptFunction* entry=fixture.engine->GetModule("test")->GetFunctionByDecl("bool main()");
std::atomic<int> successes=0;
std::vector<std::thread> threads;
for(int worker=0;worker<4;++worker){
threads.emplace_back([&]{
asIScriptContext* context=fixture.engine->CreateContext();
bool ok=context!=nullptr;
for(int round=0;ok&&round<25;++round)ok=context->Prepare(entry)>=0&&context->Execute()==asEXECUTION_FINISHED&&context->GetReturnByte()==1;
if(context)context->Release();
asThreadCleanup();
if(ok)++successes;
});
}
for(std::thread& thread:threads)thread.join();
CHECK(successes==4);
CHECK(fixture.logs.empty());
}

TEST_CASE("plugin log calls reach the log handler")
{
ScriptFixture fixture;
g_abi=fixture.abi();
g_abi->log(fixture.abi(),ZODIAC_LOG_WARNING,"careful");
REQUIRE(fixture.logs.size()==1);
CHECK(fixture.logs.front().level==ZODIAC_LOG_WARNING);
CHECK(fixture.logs.front().message=="careful");
}

TEST_CASE("a throwing log handler never escapes through the ABI")
{
ScriptFixture fixture;
g_abi=fixture.abi();
int calls=0;
fixture.host.set_log_handler([&calls](zodiac_log_level,std::string_view){++calls;throw std::runtime_error("handler failed");});
REQUIRE(g_abi->register_function(fixture.abi(),"int dup()",noop,nullptr)==ZODIAC_OK);
CHECK(g_abi->register_function(fixture.abi(),"int dup()",noop,nullptr)==ZODIAC_E_ALREADY_REGISTERED);
auto fn=reinterpret_cast<void(*)(void)>(&native_add);
CHECK(g_abi->register_native_function(fixture.abi(),"void f(string)",fn)==ZODIAC_E_NOT_PRIMITIVE);
g_abi->log(fixture.abi(),ZODIAC_LOG_INFO,"still alive");
CHECK(calls==3);
// Call-time error paths that log (unknown ret_array element type, mismatched ret_*) also return normally.
REQUIRE(g_abi->register_function(fixture.abi(),"array<float>@ bad()",bad_element_type,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"string wrong()",read_user_data,&g_user_value)==ZODIAC_OK);
REQUIRE(fixture.run("bool main(){return bad() is null&&wrong()==\"\";}","bool main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnByte()==1);
CHECK(calls==5);
}

TEST_CASE("invalid arguments are rejected")
{
ScriptFixture fixture;
g_abi=fixture.abi();
CHECK(g_abi->register_function(fixture.abi(),nullptr,noop,nullptr)==ZODIAC_E_INVALID_ARGUMENT);
CHECK(g_abi->register_function(fixture.abi(),"void f()",nullptr,nullptr)==ZODIAC_E_INVALID_ARGUMENT);
CHECK(g_abi->register_function(nullptr,"void f()",noop,nullptr)==ZODIAC_E_INVALID_ARGUMENT);
CHECK(g_abi->register_ref_type(fixture.abi(),"half",counter_add_ref,nullptr)==ZODIAC_E_INVALID_ARGUMENT);
CHECK(g_abi->register_factory(fixture.abi(),"missing","missing@ f()",noop,nullptr)==ZODIAC_E_UNKNOWN_TYPE);
}
