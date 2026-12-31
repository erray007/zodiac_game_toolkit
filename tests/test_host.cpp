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
void return_first_twice(zodiac_call* call)
{
g_abi->ret_object(call,g_abi->arg_object(call,0));
g_abi->ret_object(call,g_abi->arg_object(call,0));
}
void return_first_then_fail(zodiac_call* call)
{
g_abi->ret_object(call,g_abi->arg_object(call,0));
g_abi->set_exception(call,"plugin failed");
}
void return_first_then_throw(zodiac_call* call)
{
g_abi->ret_object(call,g_abi->arg_object(call,0));
throw std::runtime_error("plugin threw");
}
void throw_only(zodiac_call*)
{
throw std::runtime_error("plugin threw");
}
void return_second(zodiac_call* call)
{
g_abi->ret_object(call,g_abi->arg_object(call,1));
}
void return_self(zodiac_call* call)
{
g_abi->ret_object(call,g_abi->call_object(call));
}
void return_self_then_fail(zodiac_call* call)
{
g_abi->ret_object(call,g_abi->call_object(call));
g_abi->set_exception(call,"plugin failed");
}
void return_words_twice(zodiac_call* call)
{
g_abi->ret_object(call,g_abi->ret_array(call,"string",1));
}
void return_words_then_fail(zodiac_call* call)
{
two_words(call);
g_abi->set_exception(call,"plugin failed");
}
void return_words_then_throw(zodiac_call* call)
{
two_words(call);
throw std::runtime_error("plugin threw");
}
constexpr std::string_view long_text="a string long enough to live on the heap";
void return_text_then_fail(zodiac_call* call)
{
g_abi->ret_string(call,long_text.data(),long_text.size());
g_abi->set_exception(call,"plugin failed");
}
void return_text_then_throw(zodiac_call* call)
{
g_abi->ret_string(call,long_text.data(),long_text.size());
throw std::runtime_error("plugin threw");
}
void return_new_counter_then_fail(zodiac_call* call)
{
++g_live_counters;
g_abi->ret_object(call,new Counter());
g_abi->set_exception(call,"plugin failed");
}
// Gives a first argument of the plugin's own type a reference for the result.
void keep_and_return_first_counter(zodiac_call* call)
{
void* const counter=g_abi->arg_object(call,0);
if(counter)counter_add_ref(counter);
g_abi->ret_object(call,counter);
}
// The lengths of the arrays among the first four arguments, as the digits of a number; 9 stands for null.
void lengths_as_digits(zodiac_call* call)
{
int32_t digits=0;
for(uint32_t index=0;index<4;++index){
zodiac_array* const array=g_abi->arg_array(call,index);
CHECK(static_cast<void*>(array)==g_abi->arg_object(call,index));
digits=digits*10+(array?static_cast<int32_t>(g_abi->array_length(array)):9);
}
g_abi->ret_int32(call,digits);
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
const char* method_of="counter";
};
// How many references ten calls leave on "kept", which the script itself holds once. With uncaught it is one call, whose exception ends the script.
int left_references(const HandleCase& one,bool uncaught=false)
{
ScriptFixture fixture;
g_abi=fixture.abi();
add_counter_type(fixture.abi());
if(one.as==As::function)REQUIRE(g_abi->register_function(fixture.abi(),one.declaration,one.fn,nullptr)==ZODIAC_OK);
else if(one.as==As::method)REQUIRE(g_abi->register_method(fixture.abi(),one.method_of,one.declaration,one.fn,nullptr)==ZODIAC_OK);
else REQUIRE(g_abi->register_factory(fixture.abi(),"counter",one.declaration,one.fn,nullptr)==ZODIAC_OK);
const std::string globals=std::string(one.kept)+"counter g_counter;";
if(uncaught){
REQUIRE(fixture.run((globals+"void main(){"+one.call+"}").c_str(),"void main()")==asEXECUTION_EXCEPTION);
REQUIRE(fixture.context->Unprepare()>=0);
}
else REQUIRE(fixture.run((globals+"void main(){for(int i=0;i<10;++i){try{"+one.call+"}catch{}}}").c_str(),"void main()")==asEXECUTION_FINISHED);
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
// The garbage collector holds a reference to what it watches.
const asITypeInfo* const type=fixture.engine->GetTypeInfoById(type_id);
const int own=(type->GetFlags()&asOBJ_GC)?2:1;
if(type_id==fixture.engine->GetTypeIdByDecl("dictionary"))return static_cast<const zodiac::Dictionary*>(kept)->ref_count()-own;
return static_cast<const zodiac::ScriptArray*>(kept)->ref_count()-own;
}
constexpr const char* kept_strings="array<string> kept={\"a\",\"b\"};";
constexpr const char* kept_counter="counter kept;";
constexpr const char* kept_dictionary="dictionary kept;";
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
HandleCase{"void f(array<string>@,array<string>@)",kept_strings,"f(null,kept);"},
HandleCase{"void f(array<string>@)",kept_strings,"f(null);"},
HandleCase{"void f(dictionary@)",kept_dictionary,"f(kept);"},
// Arrays of handles, in both ways to write one.
HandleCase{"void f(array<string>@[]@)","array<array<string>@> kept(1);","f(kept);"},
HandleCase{"void f(array<string>@[] &in)","array<array<string>@> kept(1);","f(kept);"},
HandleCase{"void f(dictionary@[]@ names)","array<dictionary@> kept(1);","f(kept);"},
HandleCase{"void f(int[]@[]@ names)","array<array<int>@> kept(1);","f(kept);"},
HandleCase{"void f(counter@[]@ names)","array<counter@> kept(1);","f(kept);"},
// Comments with what a declaration is made of, before the name and behind it.
HandleCase{"void /*(*/ f(array<string>@ names)",kept_strings,"f(kept);"},
HandleCase{"void /*(,*/ f(array<string>@ names)",kept_strings,"f(kept);"},
HandleCase{"void /*+*/ f(array<string>@ names)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@// c,(+\n names)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@ names) /*,array<string>@+ more)*/",kept_strings,"f(kept);"},
// The engine releases these itself, and nobody a second time.
HandleCase{"void f(array<string>@+)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@+)",kept_strings,"f(kept);",fail},
HandleCase{"void f(array<string>@+)",kept_strings,"f(null);"},
HandleCase{"void f(array<string>@ const + names)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@+,array<string>@)",kept_strings,"f(kept,kept);"},
// No handles: there is nothing to release.
HandleCase{"void f(const array<string> &in)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string> &in)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@ &in)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@ const &in)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@ &in)",kept_strings,"f(null);"},
HandleCase{"void f(array<string> &inout)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string> &out)",kept_strings,"f(kept);"},
HandleCase{"void f(const ?&in)",kept_strings,"f(@kept);"},
// What stands behind a default value is a parameter again, and what stands in it is none.
HandleCase{"void f(int n=(1,2),array<string>@ names=null)",kept_strings,"f(1,kept);"},
HandleCase{"void f(string s=\"@,(\\\"\",string t='@,)',array<string>@ names=null)",kept_strings,"f(\"\",\"\",kept);"},
HandleCase{"void f(array<string>@ names=null,array<string>@ more=array<string>())",kept_strings,"f(kept);f(kept,kept);"},
HandleCase{"void f(array<string>@=null,array<string>@ const=null)",kept_strings,"f(kept);f(kept,kept);"},
HandleCase{"void f(/*@,(*/array<string>/*)*/@/*+*/names)",kept_strings,"f(kept);"},
// The function or something before it raises a script exception.
HandleCase{"void f(array<string>@)",kept_strings,"f(kept);",fail},
HandleCase{"void f(array<string>@,array<string>@+)",kept_strings,"f(kept,kept);",throw_only},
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

TEST_CASE("every argument for a \"...\" of array handles is released, however many there are")
{
for(const HandleCase& one:{
HandleCase{"void f(array<string>@ ...)",kept_strings,"f();"},
HandleCase{"void f(array<string>@ ...)",kept_strings,"f(kept);"},
HandleCase{"void f(array<string>@ ...)",kept_strings,"f(kept,kept,kept);"},
HandleCase{"void f(array<string>@ ...)",kept_strings,"f(kept,null,kept);",fail},
HandleCase{"void f(array<string>@ ...)",kept_strings,"f(kept,kept,kept);",throw_only},
HandleCase{"void f(int,array<string>@ ...)",kept_strings,"f(1);"},
HandleCase{"void f(int,array<string>@ ...)",kept_strings,"f(1,kept,kept,kept);"},
HandleCase{"void f(array<string>@,array<string>@ ...)",kept_strings,"f(kept);f(kept,kept,kept);"},
HandleCase{"void f(array<string>@+,int ...)",kept_strings,"f(kept);f(kept,1,2);"},
HandleCase{"void f(const array<string>@ ...)",kept_strings,"g_counter.f();g_counter.f(kept,kept,kept);",noop,As::method},
HandleCase{"array<string>@ f(array<string>@ ...)",kept_strings,"f();f(kept);f(kept,kept,kept);",return_second},
}){
CAPTURE(std::string(one.declaration));
CAPTURE(std::string(one.call));
CHECK(left_references(one)==0);
}
CHECK(left_references({"void f(counter@ ...)",kept_counter,"f();f(kept,kept,kept);"})==30);
}

TEST_CASE("a function reads as many arguments as it was given for a \"...\" and nothing behind them")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"int lengths(array<int>@ ...)",lengths_as_digits,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"int by_value(const array<int> &in ...)",lengths_as_digits,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"int behind_number(int,array<int>@ ...)",lengths_as_digits,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("array<int> a={1},b={1,2},c={1,2,3};bool main(){return behind_number(5)==9999&&behind_number(5,a,b)==9129&&lengths()==9999&&lengths(b)==2999&&lengths(a,b,c)==1239&&lengths(a,null,c)==1939&&lengths(a,b,c,a,b)==1231&&by_value()==9999&&by_value(c,b)==3299;}","bool main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnByte()==1);
}

TEST_CASE("every argument for a \"...\" of handles declared with \"+\" is released, a plugin's own type too")
{
// The engine releases a plugin's objects (cmake/patches/angelscript-null-object.patch) and the host the kit's.
constexpr const char* calls="f();f(kept);f(null);f(kept,kept,kept);f(kept,null,kept);";
for(const HandleCase& one:{
HandleCase{"void f(counter@+ ...)",kept_counter,calls},
HandleCase{"void f(array<string>@+ ...)",kept_strings,calls},
HandleCase{"void f(dictionary@+ ...)",kept_dictionary,calls},
HandleCase{"void f<T>(T@+ ...)",kept_counter,"f<counter>();f<counter>(kept,null,kept);"},
HandleCase{"void f<T>(T@+ ...)",kept_strings,"f<array<string>>();f<array<string>>(kept,null,kept);"},
HandleCase{"void f(int,counter@ + /*,*/ ...)",kept_counter,"f(1);f(1,kept,null,kept);"},
HandleCase{"void f(counter@+,int n=1+1,counter@+ ...)",kept_counter,"f(kept,1);f(kept,1,kept,null,kept);"},
HandleCase{"void f(counter@+ ...)",kept_counter,"g_counter.f();g_counter.f(kept,null,kept);",noop,As::method},
HandleCase{"counter@+ f(counter@+ ...)",kept_counter,calls,return_first},
HandleCase{"counter@ f(counter@+ ...)",kept_counter,calls,keep_and_return_first_counter},
HandleCase{"array<string>@+ f(array<string>@+ ...)",kept_strings,calls,return_first},
}){
CAPTURE(std::string(one.declaration));
CHECK(left_references(one)==0);
}
for(const char* call:{"f();","f(kept);","f(null);","f(kept,null,kept);"}){
for(const zodiac_generic_fn raise:{fail,throw_only}){
CAPTURE(std::string(call));
for(const HandleCase& one:{HandleCase{"void f(counter@+ ...)",kept_counter,call,raise},HandleCase{"array<string>@ f(array<string>@+ ...)",kept_strings,call,raise}}){
CAPTURE(std::string(one.declaration));
CHECK(left_references(one)==0);
CHECK(left_references(one,true)==0);
}
}
}
}

TEST_CASE("a handle passed by \"&in\" is read like any other, and \"&out\" and \"&inout\" handles are refused")
{
ScriptFixture fixture;
g_abi=fixture.abi();
add_counter_type(fixture.abi());
REQUIRE(g_abi->register_function(fixture.abi(),"int lengths(array<int>@ &in,const array<int>@ &in,array<int>@ const &in)",lengths_as_digits,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_method(fixture.abi(),"counter","int add(int)",counter_add,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"counter@ same(counter@ &in)",keep_and_return_first_counter,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("bool main(){array<int> a={1},b={1,2};counter c;same(c).add(5);return lengths(a,b,null)==1299&&lengths(null,a,b)==9129&&c.add(0)==5&&same(null) is null;}","bool main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnByte()==1);
CHECK(fixture.logs.empty());
for(const char* declaration:{"void o(array<int>@ &out)","void o(counter@ &out value)","void o(int,const array<int>@ &out)","void o(array<int>@ &inout)","void o(counter@ &inout)","void o(counter@ &)"}){
CAPTURE(std::string(declaration));
fixture.logs.clear();
CHECK(g_abi->register_function(fixture.abi(),declaration,noop,nullptr)==ZODIAC_E_DECLARATION);
REQUIRE(fixture.logs.size()==1);
CHECK(fixture.logs[0].message==std::string("module test: cannot register \"")+declaration+"\": a handle can be passed as \"@\", \"@+\" or \"@ &in\" only");
}
}

TEST_CASE("the engine's own message about a refused registration shows the plugin's declaration")
{
for(const std::string declaration:{"void g(array<string>@,array<missing>@)","array<string>@+ g(array<string>@,missing@)","array<string>@ g(array<string>@ names,array<string>@ ...,int)","int+ g()","array<string>@+ &g()","const+ array<string>@ g()","array<string>@+","array<string@+ g("}){
CAPTURE(declaration);
ScriptFixture fixture;
g_abi=fixture.abi();
CHECK(g_abi->register_function(fixture.abi(),declaration.c_str(),noop,nullptr)==ZODIAC_E_DECLARATION);
CHECK(fixture.messages.contains("'"+declaration+"'"));
// One refusal is told of once.
CHECK(fixture.messages.find("RegisterGlobalFunction")==fixture.messages.rfind("RegisterGlobalFunction"));
REQUIRE(fixture.logs.size()==1);
CHECK(fixture.logs[0].message=="module test: cannot register \""+declaration+"\": invalid declaration");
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
HandleCase{"array<string>@+ f(array<string>@+)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@+ f(array<string>@)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@+ f(array<string>@)",kept_strings,"array<string>@ got=f(array<string>={\"a\"});kept[0]=got[0];f(kept);",return_first},
HandleCase{"array<string>@ const + f(array<string>@)",kept_strings,"f(kept);",return_first_twice},
HandleCase{"array<string>@ /*+*/ f(array<string>@ names)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@ /*(*/ f(array<string>@ names)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@ f(array<string>@)",kept_strings,"f(kept);",return_first_twice},
// Objects the function was given without a reference: the result still gets one.
HandleCase{"array<string>@ f(const array<string> &in)",kept_strings,"f(kept);",return_first},
HandleCase{"const array<string>@ f(const array<string> &in)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@+ f(const array<string> &in)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@ f(array<string> &inout)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@ f(array<string>@ &in)",kept_strings,"f(kept);",return_first},
HandleCase{"array<string>@ f(array<string>@ &in)",kept_strings,"f(null);",return_first},
HandleCase{"dictionary@ self()",kept_dictionary,"kept.self();",return_self,As::method,"dictionary"},
HandleCase{"dictionary@+ self()",kept_dictionary,"kept.self();",return_self,As::method,"dictionary"},
// A function that raises, or lets a C++ exception out, returns nothing after all.
HandleCase{"array<string>@ f(array<string>@)",kept_strings,"f(kept);",return_first_then_fail},
HandleCase{"array<string>@ f(array<string>@+)",kept_strings,"f(kept);",return_first_then_fail},
HandleCase{"array<string>@+ f(array<string>@)",kept_strings,"f(kept);",return_first_then_fail},
HandleCase{"array<string>@ f(const array<string> &in)",kept_strings,"f(kept);",return_first_then_fail},
HandleCase{"array<string>@ f(array<string>@)",kept_strings,"f(kept);",return_first_then_throw},
HandleCase{"array<string>@+ f(array<string>@+)",kept_strings,"f(kept);",return_first_then_throw},
HandleCase{"array<string>@ f(const array<string> &in)",kept_strings,"f(kept);",return_first_then_throw},
HandleCase{"dictionary@ self()",kept_dictionary,"kept.self();",return_self_then_fail,As::method,"dictionary"},
HandleCase{"array<string>@ f(array<string>@)",kept_strings,"f(kept);",return_first_then_null},
HandleCase{"array<string>@ f(array<string>@,array<string>@)",kept_strings,"f(kept,kept);",return_first},
HandleCase{"array<string>@ f(array<string>@,array<string>@)",kept_strings,"f(kept,kept);",return_both_in_turn},
HandleCase{"array<string>@ f(array<string>@,array<string>@)",kept_strings,"f(kept,array<string>());f(array<string>(),kept);",return_both_in_turn},
// Not a handle: the call is refused, and the argument is still released only once.
HandleCase{"const array<string> &f(array<string>@)",kept_strings,"f(kept);",return_first},
HandleCase{"const array<string> &f(const array<string> &in)",kept_strings,"f(kept);",return_first},
HandleCase{"void f(const array<string> &in)",kept_strings,"f(kept);",return_first},
}){
CAPTURE(std::string(one.declaration));
CAPTURE(std::string(one.call));
CHECK(left_references(one)==0);
}
}

TEST_CASE("an exception nobody catches releases arguments and results once too")
{
for(const HandleCase& one:{
HandleCase{"void f(array<string>@)",kept_strings,"f(kept);",fail},
HandleCase{"void f(array<string>@+)",kept_strings,"f(kept);",throw_only},
HandleCase{"array<string>@ f(array<string>@)",kept_strings,"f(kept);",return_first_then_fail},
HandleCase{"array<string>@+ f(array<string>@)",kept_strings,"f(kept);",return_first_then_fail},
HandleCase{"array<string>@ f(const array<string> &in)",kept_strings,"f(kept);",return_first_then_throw},
HandleCase{"array<string>@ f(array<string>@ ...)",kept_strings,"f(kept,kept,kept);",return_first_then_throw},
HandleCase{"dictionary@ self()",kept_dictionary,"kept.self();",return_self_then_fail,As::method,"dictionary"},
}){
CAPTURE(std::string(one.declaration));
CHECK(left_references(one,true)==0);
}
}

TEST_CASE("the result of a function that raises afterwards is gone, whether the exception is caught or not")
{
g_live_counters=0;
{
ScriptFixture fixture;
g_abi=fixture.abi();
add_counter_type(fixture.abi());
REQUIRE(g_abi->register_function(fixture.abi(),"array<string>@ words()",return_words_then_fail,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"array<string>@+ more_words()",return_words_then_throw,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"string text()",return_text_then_fail,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"string more_text()",return_text_then_throw,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"counter@ made()",return_new_counter_then_fail,nullptr)==ZODIAC_OK);
// Without an exception: ret_array's own result handed to ret_object, and a result that already has its "+".
REQUIRE(g_abi->register_function(fixture.abi(),"array<string>@ twice()",return_words_twice,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"array<string>@+ plain_words()",two_words,nullptr)==ZODIAC_OK);
const std::string source="int caught=0;int main(){for(int i=0;i<3;++i){try{words();}catch{++caught;}try{array<string>@ a=more_words();}catch{++caught;}try{string s=text()+\"!\";}catch{++caught;}try{more_text();}catch{++caught;}try{made();}catch{++caught;}if(twice().length()!=0||plain_words()[1]!=\"kral\")return -1;}return caught;}"
"void a(){words();}void b(){more_words();}void c(){string s=text();}void d(){more_text();}void e(){made();}";
REQUIRE(fixture.run(source.c_str(),"int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==15);
CHECK(g_live_counters==0);
for(const char* entry:{"void a()","void b()","void c()","void d()","void e()"}){
CAPTURE(std::string(entry));
REQUIRE(fixture.context->Prepare(fixture.engine->GetModule("test")->GetFunctionByDecl(entry))>=0);
CHECK(fixture.context->Execute()==asEXECUTION_EXCEPTION);
}
fixture.release_context();
CHECK(g_live_counters==0);
}
}

TEST_CASE("an array released after the call may run the destructors of script objects")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(fixture.engine->RegisterInterface("thing")>=0);
REQUIRE(g_abi->register_function(fixture.abi(),"int take(array<thing@>@,int,array<int>@)",[](zodiac_call* call){
g_abi->ret_int32(call,g_abi->arg_int32(call,1));
},nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"array<int>@ numbers(array<thing@>@)",three_numbers,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"void refuse(array<thing@>@)",fail,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("int gone=0;class noisy:thing{~noisy(){array<int> a={1,2};gone+=int(a.length())+take(null,0,a);}}\n"
"int main(){int sum=take(array<thing@>={noisy(),noisy()},7,array<int>());sum=sum*10+numbers(array<thing@>={noisy()}).length();try{refuse(array<thing@>={noisy()});}catch{sum=sum*10+1;}return sum;}\nint count(){return gone;}","int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==731);
fixture.engine->GarbageCollect(asGC_FULL_CYCLE);
REQUIRE(fixture.context->Prepare(fixture.engine->GetModule("test")->GetFunctionByDecl("int count()"))>=0);
REQUIRE(fixture.context->Execute()==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==8);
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
CHECK(left_references({"void f(counter@ &in)",kept_counter,"f(kept);"})==0);
// To return what it only borrows, the function adds the reference with its own add_ref.
CHECK(left_references({"counter@ f(counter@+)",kept_counter,"f(kept);f(null);",keep_and_return_first_counter})==0);
CHECK(left_references({"counter@ f(const counter &in)",kept_counter,"f(kept);",keep_and_return_first_counter})==0);
CHECK(left_references({"counter@ f(counter@ &in)",kept_counter,"f(kept);",keep_and_return_first_counter})==0);
CHECK(left_references({"const counter &f(counter@+)",kept_counter,"f(kept);",keep_and_return_first_counter})==0);
// A result declared with "+" needs none from the function.
CHECK(left_references({"counter@+ f(counter@+)",kept_counter,"f(kept);",return_first_twice})==0);
CHECK(left_references({"counter@+ f(counter@+)",kept_counter,"f(kept);",return_first_then_fail})==0);
CHECK(left_references({"counter@+ f(const counter &in)",kept_counter,"f(kept);",return_first})==0);
CHECK(left_references({"counter@+ self()",kept_counter,"kept.self();",return_self,As::method})==0);
CHECK(left_references({"counter@ f(counter@+)",kept_counter,"f(kept);",[](zodiac_call* call){
keep_and_return_first_counter(call);
g_abi->set_exception(call,"plugin failed");
}})==0);
}

TEST_CASE("the \"T@\" of a template function follows the rule of the type it is called with")
{
CHECK(left_references({"void f<T>(T@)",kept_strings,"f<array<string>>(kept);"})==0);
CHECK(left_references({"void f<T>(array<T>@)",kept_strings,"f<string>(kept);",fail})==0);
CHECK(left_references({"T@ f<T>(T@)",kept_strings,"f<array<string>>(kept);",return_first})==0);
CHECK(left_references({"T@ f<T>(T@)",kept_strings,"f<array<string>>(kept);",return_first_then_fail})==0);
CHECK(left_references({"T@ f<T>(T@,T@)",kept_strings,"f<array<string>>(kept,kept);",return_both_in_turn})==0);
CHECK(left_references({"void f<T>(T@)",kept_counter,"f<counter>(kept);"})==10);
CHECK(left_references({"void f<T>(T@)",kept_counter,"f<counter>(kept);",release_first_counter})==0);
CHECK(left_references({"T@ f<T>(T@)",kept_counter,"f<counter>(kept);",return_first})==0);
CHECK(left_references({"T@ f<T>(T@)",kept_counter,"f<counter>(kept);",return_first_then_fail})==0);
}

TEST_CASE("the \"T\" of a template function may be a handle, and then follows the rule of the type it is a handle of")
{
for(const HandleCase& one:{
HandleCase{"void f<T>(T)",kept_strings,"f<array<string>@>(kept);"},
HandleCase{"void f<T>(T)",kept_strings,"f<array<string>@>(kept);",fail},
HandleCase{"void f<T>(T)",kept_strings,"f<array<string>@>(null);"},
HandleCase{"void f<T>(T)",kept_dictionary,"f<dictionary@>(kept);"},
HandleCase{"void f<T>(T ...)",kept_strings,"f<array<string>@>();f<array<string>@>(kept,null,kept);"},
HandleCase{"void f<T>(T,array<T>@)","array<array<string>@> kept(1);","f<array<string>@>(array<string>(),kept);"},
HandleCase{"void f<T>(const T &in)",kept_strings,"f<array<string>@>(kept);"},
HandleCase{"void f<T>(T@ &in)",kept_strings,"f<array<string>>(kept);"},
HandleCase{"T@ f<T>(const T &in)",kept_strings,"f<array<string>>(kept);",return_first},
HandleCase{"array<string>@ f<T>(T)",kept_strings,"f<array<string>@>(kept);",return_first},
HandleCase{"array<string>@ f<T>(const T &in)",kept_strings,"f<array<string>@>(kept);",return_first},
// No handle: the function gets a copy, which the engine frees.
HandleCase{"void f<T>(T)",kept_strings,"f<array<string>>(kept);"},
HandleCase{"void f<T>(T)",kept_strings,"f<string>(\"a string long enough to live on the heap\");f<int>(1);f<double>(1.5);"},
HandleCase{"void f<T>(T ...)",kept_strings,"f<string>(\"a\",\"b\");f<int>(1,2,3);"},
HandleCase{"void f(string ...)",kept_strings,"f();f(\"a\");f(\"a\",\"b\",\"c\");"},
}){
CAPTURE(std::string(one.declaration));
CAPTURE(std::string(one.call));
CHECK(left_references(one)==0);
}
CHECK(left_references({"void f<T>(T)",kept_counter,"f<counter@>(kept);"})==10);
CHECK(left_references({"void f<T>(T)",kept_counter,"f<counter@>(kept);",release_first_counter})==0);
CHECK(left_references({"counter@ f<T>(T)",kept_counter,"f<counter@>(kept);",return_first})==0);
CHECK(left_references({"void f<T>(const T &in)",kept_counter,"f<counter@>(kept);"})==0);
// Not a handle, so ret_object is refused: only a plugin's object came with a reference.
CHECK(left_references({"const T &f<T>(const T &in)",kept_strings,"f<array<string>>(kept);",return_first})==0);
CHECK(left_references({"const T &f<T>(const T &in)",kept_counter,"f<counter>(kept);",keep_and_return_first_counter})==0);
}

TEST_CASE("the accessors read the \"T\" of a template function as the type it is called with")
{
ScriptFixture fixture;
g_abi=fixture.abi();
const zodiac_generic_fn sum=[](zodiac_call* call){
g_abi->ret_double(call,g_abi->arg_double(call,0)+g_abi->arg_int32(call,1));
};
for(const char* declaration:{"int lengths<T>(T,T,T)","int lengths_in<T>(const T &in,const T &in,const T &in)","int lengths_at<T>(T@,T@ &in,const T@ &in)","int lengths_many<T>(T ...)","int lengths_of<T>(array<T>@,const array<T> &in,array<T>@ &in)"}){
CAPTURE(std::string(declaration));
REQUIRE(g_abi->register_function(fixture.abi(),declaration,lengths_as_digits,nullptr)==ZODIAC_OK);
}
REQUIRE(g_abi->register_function(fixture.abi(),"double sum<T>(T,T)",sum,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"double sum_in<T>(const T &in,const T &in)",sum,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"string greet<T>(T)",greet,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"string greet_in<T>(const T &in)",greet,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("array<int> a={1},b={1,2},c={1,2,3};int main(){\n"
"if(lengths<array<int>@>(a,null,c)!=1939||lengths<array<int>>(a,b,c)!=1239)return 1;\n"
"if(lengths_in<array<int>@>(a,null,c)!=1939||lengths_in<array<int>>(a,b,c)!=1239)return 2;\n"
"if(lengths_at<array<int>>(a,null,c)!=1939)return 3;\n"
"if(lengths_many<array<int>@>(a,b,null,c)!=1293||lengths_many<array<int>@>()!=9999)return 4;\n"
"if(lengths_of<int>(a,b,c)!=1239)return 5;\n"
"if(sum<int>(3,4)!=7||sum<double>(1.5,2.5)!=3.5||sum<int8>(-3,1)!=-2||sum_in<int64>(3,4)!=7||sum_in<float>(0.5f,2)!=2.5)return 6;\n"
"if(greet<string>(\"T\")!=\"merhaba T\"||greet_in<string>(\"T\")!=\"merhaba T\")return 7;\n"
"return 0;}","int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==0);
}

TEST_CASE("ret_array fills the result of a template function when it is an array of the element type")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"T@ whole<T>()",two_words,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"array<T>@ listed<T>()",two_words,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"array<T>@+ wrong<T>()",[](zodiac_call* call){
CHECK(g_abi->ret_array(call,"string",1)==nullptr);
},nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("string main(){array<string>@ a=whole<array<string>>();array<string>@ b=listed<string>();return a[0]+b[1]+(wrong<int>() is null);}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="kankakraltrue");
REQUIRE(fixture.logs.size()==1);
CHECK(fixture.logs[0].message.starts_with("ret_array does not match"));
}

TEST_CASE("a result a plugin has no way to give is refused")
{
ScriptFixture fixture;
g_abi=fixture.abi();
add_counter_type(fixture.abi());
for(const char* declaration:{"dictionary_value a()","date_time b(int)","const timer c()","T d<T>()","T e<T>(T)","array<string>@ &f(array<string>@)","counter@ &g()","T@ &h<T>()"}){
CAPTURE(std::string(declaration));
fixture.logs.clear();
CHECK(g_abi->register_function(fixture.abi(),declaration,noop,nullptr)==ZODIAC_E_DECLARATION);
REQUIRE(fixture.logs.size()==1);
}
CHECK(g_abi->register_method(fixture.abi(),"counter","date_time a()",noop,nullptr)==ZODIAC_E_DECLARATION);
CHECK(fixture.logs.back().message=="module test: cannot register \"date_time a()\": a function can return a number, a bool, an enum, a \"string\" or a handle (\"@\") only");
CHECK(g_abi->register_method(fixture.abi(),"counter","counter@ &b()",noop,nullptr)==ZODIAC_E_DECLARATION);
CHECK(fixture.logs.back().message=="module test: cannot register \"counter@ &b()\": a handle can be returned as \"@\" or \"@+\" only");
// Handles of the same types, and everything else there is a function for.
for(const char* declaration:{"void i()","bool j()","int8 k()","double l()","string m()","const string n()","array<string>@ o()","const array<string>@ p()","dictionary@ q()","counter@ r()","random_generator@ s()","T@ t<T>()","array<T>@ u<T>()"}){
CAPTURE(std::string(declaration));
CHECK(g_abi->register_function(fixture.abi(),declaration,noop,nullptr)==ZODIAC_OK);
}
}

TEST_CASE("a function handle is passed on like any other object")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(fixture.engine->RegisterFuncdef("int callback()")>=0);
REQUIRE(g_abi->register_function(fixture.abi(),"callback@ same(callback@)",return_first,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"callback@+ same_in(callback@ &in)",return_first,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"callback@ refuse(callback@)",return_first_then_fail,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("int gone=0;class held{int x=5;int call(){return x;}~held(){++gone;}}\n"
"int main(){int sum=0;for(int i=0;i<10;++i){held h;callback@ c=callback(h.call);sum+=same(c)()+same_in(c)();try{refuse(c);}catch{++sum;}if(!(same(null) is null))return -1;}return sum;}\nint count(){return gone;}","int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==110);
fixture.engine->GarbageCollect(asGC_FULL_CYCLE);
REQUIRE(fixture.context->Prepare(fixture.engine->GetModule("test")->GetFunctionByDecl("int count()"))>=0);
REQUIRE(fixture.context->Execute()==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==10);
}

TEST_CASE("a result goes too when releasing an argument is what raises the exception")
{
g_live_counters=0;
{
ScriptFixture fixture;
g_abi=fixture.abi();
add_counter_type(fixture.abi());
REQUIRE(g_abi->register_ref_type(fixture.abi(),"bomb",counter_add_ref,[](void* object){
counter_release(object);
g_abi->set_exception(nullptr,"in release");
})==ZODIAC_OK);
REQUIRE(g_abi->register_factory(fixture.abi(),"bomb","bomb@ f()",counter_factory,nullptr)==ZODIAC_OK);
const zodiac_generic_fn make_counter=[](zodiac_call* call){
counter_factory(call);
};
REQUIRE(g_abi->register_function(fixture.abi(),"array<string>@ words(array<bomb@>@)",two_words,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"array<string>@ threw(array<bomb@>@)",return_words_then_throw,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"counter@ made(array<bomb@>@)",make_counter,nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"string text(array<bomb@>@)",[](zodiac_call* call){
g_abi->ret_string(call,long_text.data(),long_text.size());
},nullptr)==ZODIAC_OK);
REQUIRE(g_abi->register_function(fixture.abi(),"string threw_text(array<bomb@>@)",return_text_then_throw,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("array<bomb@>@ bombs(){array<bomb@>@ a=array<bomb@>(1);@a[0]=bomb();return a;}\n"
"int main(){int caught=0;for(int i=0;i<3;++i){try{words(bombs());}catch{++caught;}try{threw(bombs());}catch{++caught;}try{made(bombs());}catch{++caught;}try{string s=text(bombs());}catch{++caught;}try{threw_text(bombs());}catch{++caught;}}return caught;}\n"
"void a(){words(bombs());}void b(){made(bombs());}void c(){text(bombs());}","int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==15);
CHECK(g_live_counters==0);
for(const char* entry:{"void a()","void b()","void c()"}){
CAPTURE(std::string(entry));
REQUIRE(fixture.context->Prepare(fixture.engine->GetModule("test")->GetFunctionByDecl(entry))>=0);
CHECK(fixture.context->Execute()==asEXECUTION_EXCEPTION);
CHECK(fixture.exception_string()=="in release");
}
fixture.release_context();
}
CHECK(g_live_counters==0);
}

TEST_CASE("ret_object in a function that returns a string leaves the object and the string alone")
{
CHECK(left_references({"string f(array<string>@)",kept_strings,"string s=f(kept);",return_first})==0);
CHECK(left_references({"string f(const array<string> &in)",kept_strings,"string s=f(kept);",return_first})==0);
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_function(fixture.abi(),"string f(array<string>@)",[](zodiac_call* call){
g_abi->ret_string(call,long_text.data(),long_text.size());
return_first(call);
},nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("string main(){return f(array<string>(2));}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()==long_text);
REQUIRE(fixture.logs.size()==1);
CHECK(fixture.logs[0].message.starts_with("ret_object does not match"));
}

TEST_CASE("a plugin's method called on a null handle releases the arguments it never got")
{
for(const HandleCase& one:{
HandleCase{"void f(array<string>@)",kept_strings,"counter@ none;none.f(kept);",noop,As::method},
HandleCase{"void f(array<string>@+)",kept_strings,"counter@ none;none.f(kept);",noop,As::method},
HandleCase{"void f(array<string>@ ...)",kept_strings,"counter@ none;none.f(kept,null,kept);",noop,As::method},
HandleCase{"string f(int,array<string>@ ...)",kept_strings,"counter@ none;none.f(1);none.f(1,kept,kept);",noop,As::method},
HandleCase{"void f(array<string>@+ ...)",kept_strings,"counter@ none;none.f(kept,null,kept);",noop,As::method},
HandleCase{"void f(counter@+ ...)",kept_counter,"counter@ none;none.f(kept,null,kept);",noop,As::method},
HandleCase{"void f(counter@+ ...)",kept_counter,"counter@ none;none.f();",noop,As::method},
HandleCase{"array<string>@ f(string,array<string>@)",kept_strings,"counter@ none;none.f(\"a string long enough to live on the heap\",kept);",noop,As::method},
}){
CAPTURE(std::string(one.declaration));
CHECK(left_references(one)==0);
CHECK(left_references(one,true)==0);
}
}

TEST_CASE("a \"+\" is refused for a type without reference counting, as a parameter and as a result")
{
ScriptFixture fixture;
g_abi=fixture.abi();
REQUIRE(g_abi->register_ref_type(fixture.abi(),"plain",nullptr,nullptr)==ZODIAC_OK);
CHECK(g_abi->register_function(fixture.abi(),"void f(plain@)",noop,nullptr)==ZODIAC_OK);
CHECK(g_abi->register_function(fixture.abi(),"plain@ g(plain@)",return_first,nullptr)==ZODIAC_OK);
CHECK(g_abi->register_function(fixture.abi(),"const plain@+ i()",noop,nullptr)==ZODIAC_E_DECLARATION);
CHECK(fixture.engine->GetGlobalFunctionByDecl("const plain@ i()")==nullptr);
// The "+" of a counted result says nothing about a parameter.
add_counter_type(fixture.abi());
CHECK(g_abi->register_function(fixture.abi(),"counter@+ j(plain@)",noop,nullptr)==ZODIAC_OK);
// The engine's refusal comes last: it spoils the engine's configuration.
CHECK(g_abi->register_function(fixture.abi(),"void h(plain@+ value)",noop,nullptr)==ZODIAC_E_DECLARATION);
CHECK(g_abi->register_function(fixture.abi(),"void h(plain@+ ...)",noop,nullptr)==ZODIAC_E_DECLARATION);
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

TEST_CASE("an array makes the objects of a plugin's type")
{
g_live_counters=0;
ScriptFixture fixture;
g_abi=fixture.abi();
add_counter_type(fixture.abi());
REQUIRE(g_abi->register_method(fixture.abi(),"counter","int add(int)",counter_add,nullptr)==ZODIAC_OK);
REQUIRE(fixture.run("int main(){array<counter> a(2);a[1].add(5);a.resize(4);a[3].add(2);a.resize(3);return int(a.length())*100+a[1].add(0)*10+a[2].add(0);}","int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==350);
fixture.release_context();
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
