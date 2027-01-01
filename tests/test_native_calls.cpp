// Tests what a native function receives for the small values a script gives it (bool, int8, uint8, int16, uint16 and enums of those sizes), and
// what a script makes of the ones it gets: cmake/patches/angelscript-small-arguments.patch.
// A small value fills only the lowest bits of its slot in a script; what a native function returned leaves anything above them. Clang's functions
// for x86-64 Linux rely on their caller to extend a small argument to 32 bits, so false arrived as true and -3 as 253 or any other number.
// Every small value here has such a slot: the dirty_ functions return one with every bit above it wrong.
// The "wide" functions take an int where the script's declaration says a smaller type, so they see all 32 bits of the argument, in a debug
// build too, where the compiler's own code looks only at the value's. The "narrow" ones are of the ordinary kind, as the script knows them.
// Also the call of an opAssign that is a method of another object, when the engine copies: cmake/patches/angelscript-auxiliary-copy.patch. And
// that of a factory of any kind, when the engine makes an object: cmake/patches/angelscript-method-factory.patch.
// And functions with a few arguments of every type and order, whose calls the engine makes in a shorter way: cmake/patches/angelscript-plain-calls.patch.
// And an object that a function returns although it raises an exception: cmake/patches/angelscript-raised-return.patch.
// And a method of another object that takes one number and returns a reference: cmake/patches/angelscript-second-object.patch. And such a method of
// the object itself, by every convention: cmake/patches/angelscript-direct-method.patch.
#include "script_fixture.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

using zodiac_test::ScriptFixture;

namespace {
// Whether the caller has to extend a small argument. On the other platforms the kit is built for, the called function does it.
#if defined(__x86_64__)&&!defined(_WIN32)
constexpr bool caller_extends=true;
#else
constexpr bool caller_extends=false;
#endif
// More than the six integer registers of x86-64 Linux, so the last ones are on the stack, whatever comes before them.
constexpr std::size_t argument_count=8;
using Arguments=std::array<std::int64_t,argument_count>;
Arguments received{};
const void* received_receiver=nullptr;
const void* received_object=nullptr;
void receive(const void* receiver,const void* object,const Arguments& values)
{
received_receiver=receiver;
received_object=object;
received=values;
}
// More than 16 bytes, so a function returns it through a hidden pointer that comes before every argument.
struct Block{
std::int64_t mark;
std::int64_t rest[3];
};
constexpr std::int64_t block_mark=1234567890123;
template<class Result> Result result_of_call()
{
if constexpr(!std::is_void_v<Result>)return Result{block_mark,{1,2,3}};
}
template<class Result,class T> struct Object{
virtual ~Object()=default;
Result method(T a,T b,T c,T d,T e,T f,T g,T h)
{
receive(nullptr,this,{a,b,c,d,e,f,g,h});
return result_of_call<Result>();
}
virtual Result virtual_method(T a,T b,T c,T d,T e,T f,T g,T h)
{
receive(nullptr,this,{a,b,c,d,e,f,g,h});
return result_of_call<Result>();
}
};
template<class Result,class T> struct Receiver{
Result global(T a,T b,T c,T d,T e,T f,T g,T h)
{
receive(this,nullptr,{a,b,c,d,e,f,g,h});
return result_of_call<Result>();
}
Result object_first(Object<Result,T>* object,T a,T b,T c,T d,T e,T f,T g,T h)
{
receive(this,object,{a,b,c,d,e,f,g,h});
return result_of_call<Result>();
}
Result object_last(T a,T b,T c,T d,T e,T f,T g,T h,Object<Result,T>* object)
{
receive(this,object,{a,b,c,d,e,f,g,h});
return result_of_call<Result>();
}
};
template<class Result,class T> Result plain(T a,T b,T c,T d,T e,T f,T g,T h)
{
receive(nullptr,nullptr,{a,b,c,d,e,f,g,h});
return result_of_call<Result>();
}
template<class Result,class T> Result object_first(Object<Result,T>* object,T a,T b,T c,T d,T e,T f,T g,T h)
{
receive(nullptr,object,{a,b,c,d,e,f,g,h});
return result_of_call<Result>();
}
template<class Result,class T> Result object_last(T a,T b,T c,T d,T e,T f,T g,T h,Object<Result,T>* object)
{
receive(nullptr,object,{a,b,c,d,e,f,g,h});
return result_of_call<Result>();
}
template<class T> void generic(asIScriptGeneric* call)
{
Arguments values{};
for(asUINT index=0;index<values.size();++index){
if constexpr(sizeof(T)==1)values[index]=static_cast<T>(call->GetArgByte(index));
else values[index]=static_cast<T>(call->GetArgWord(index));
}
receive(nullptr,nullptr,values);
}
// Returns its argument, all 32 bits of it, of which the script takes the lowest for the value.
std::uint32_t dirty(std::uint32_t bits)
{
return bits;
}
struct Tiny{
std::int8_t x=0;
std::int8_t y=0;
};
std::uint32_t slot=0;
void read_slot(asIScriptGeneric* call)
{
slot=*static_cast<const std::uint32_t*>(call->GetAddressOfArg(0));
}
zodiac_host* table=nullptr;
std::int64_t given_mark=0;
void give_mark(std::int64_t mark)
{
given_mark=mark;
}
void check(int result,const std::string& declaration)
{
INFO(declaration);
REQUIRE(result>=0);
}
std::string parameters(const std::string& type)
{
std::string text="(";
for(std::size_t index=0;index<argument_count;++index)text.append(index?", ":"").append(type);
return text+")";
}
struct SmallType{
std::string name;
int bits;
bool is_signed;
bool is_bool;
};
// Both ends, both sides of the sign bit, and some between.
std::vector<std::int64_t> values_of(const SmallType& type)
{
if(type.is_bool)return {0,1};
const std::int64_t half=std::int64_t{1}<<(type.bits-1);
if(type.is_signed)return {0,1,-1,-3,half-1,-half};
return {0,1,3,half-1,half,2*half-1};
}
// The slot of a script that holds value, every bit above it wrong.
std::uint32_t dirty_bits(const SmallType& type,std::int64_t value)
{
const auto extended=static_cast<std::uint32_t>(static_cast<std::int32_t>(value));
const std::uint32_t mask=(std::uint32_t{1}<<type.bits)-1;
return (extended&mask)|(~extended&~mask);
}
struct Function{
std::string call;
const void* receiver;
const void* object;
bool returns_block;
};
struct Calls{
ScriptFixture fixture;
std::vector<SmallType> types;
// By kind and type, "narrow int8".
std::map<std::string,std::vector<Function>> functions;
Calls()
{
asIScriptEngine* const engine=fixture.engine;
check(engine->RegisterObjectType("block",sizeof(Block),asOBJ_VALUE|asOBJ_POD|asGetTypeTraits<Block>()),"block");
check(engine->RegisterObjectProperty("block","int64 mark",asOFFSET(Block,mark)),"mark");
check(engine->RegisterGlobalFunction("void give_mark(int64)",asFUNCTION(give_mark),asCALL_CDECL),"give_mark");
check(engine->RegisterTypedef("alias8","int8"),"alias8");
for(const std::string base:{"int8","uint8","int16","uint16"})check(engine->RegisterEnum(("enum_"+base).c_str(),base.c_str()),base);
add<bool>("bool");
add<std::int8_t>("int8");
add<std::uint8_t>("uint8");
add<std::int16_t>("int16");
add<std::uint16_t>("uint16");
add<std::int8_t>("alias8");
add<std::int8_t>("enum_int8");
add<std::uint8_t>("enum_uint8");
add<std::int16_t>("enum_int16");
add<std::uint16_t>("enum_uint16");
}
template<class T> void add(const std::string& type)
{
asIScriptEngine* const engine=fixture.engine;
types.push_back({type,static_cast<int>(sizeof(T)*8),std::is_signed_v<T>,std::is_same_v<T,bool>});
check(engine->RegisterGlobalFunction((type+" dirty_"+type+"(uint)").c_str(),asFUNCTION(dirty),asCALL_CDECL),type);
check(engine->RegisterGlobalFunction(("void slot_"+type+"("+type+")").c_str(),asFUNCTION(read_slot),asCALL_GENERIC),type);
check(engine->RegisterGlobalFunction(("void generic_"+type+parameters(type)).c_str(),asFUNCTION(generic<T>),asCALL_GENERIC),type);
functions["generic "+type]={{"generic_"+type,nullptr,nullptr,false}};
add_conventions<void,T>("narrow",type);
add_conventions<Block,T>("narrow",type);
add_conventions<void,int>("wide",type);
add_conventions<Block,int>("wide",type);
}
// One function of each convention, which takes T where the script gives a type.
template<class Result,class T> void add_conventions(const std::string& kind,const std::string& type)
{
using Called=Object<Result,T>;
using Helper=Receiver<Result,T>;
static Called object;
static Helper receiver;
asIScriptEngine* const engine=fixture.engine;
constexpr bool block=!std::is_void_v<Result>;
const std::string prefix=kind+(block?"_block_":"_")+type;
std::vector<Function>& list=functions[kind+" "+type];
const std::string object_type="type_"+prefix;
const std::string object_name="object_"+prefix;
check(engine->RegisterObjectType(object_type.c_str(),0,asOBJ_REF|asOBJ_NOCOUNT),object_type);
check(engine->RegisterGlobalProperty((object_type+" "+object_name).c_str(),&object),object_name);
const auto declaration=[&](const std::string& name){
return std::string(block?"block ":"void ")+name+parameters(type);
};
const auto global=[&](const char* convention,const asSFuncPtr& function,asDWORD call,void* auxiliary=nullptr){
const std::string name=prefix+"_"+convention;
check(engine->RegisterGlobalFunction(declaration(name).c_str(),function,call,auxiliary),name);
list.push_back({name,auxiliary,nullptr,block});
};
const auto method=[&](const char* convention,const asSFuncPtr& function,asDWORD call,void* auxiliary=nullptr){
check(engine->RegisterObjectMethod(object_type.c_str(),declaration(convention).c_str(),function,call,auxiliary),prefix+" "+convention);
list.push_back({object_name+"."+convention,auxiliary,&object,block});
};
global("cdecl",asFUNCTION((plain<Result,T>)),asCALL_CDECL);
global("stdcall",asFUNCTION((plain<Result,T>)),asCALL_STDCALL);
global("thiscall_asglobal",asMETHOD(Helper,global),asCALL_THISCALL_ASGLOBAL,&receiver);
method("thiscall",asMETHOD(Called,method),asCALL_THISCALL);
method("virtual_thiscall",asMETHOD(Called,virtual_method),asCALL_THISCALL);
method("cdecl_objfirst",asFUNCTION((object_first<Result,T>)),asCALL_CDECL_OBJFIRST);
method("cdecl_objlast",asFUNCTION((object_last<Result,T>)),asCALL_CDECL_OBJLAST);
method("thiscall_objfirst",asMETHOD(Helper,object_first),asCALL_THISCALL_OBJFIRST,&receiver);
method("thiscall_objlast",asMETHOD(Helper,object_last),asCALL_THISCALL_OBJLAST,&receiver);
}
void run(const SmallType& type,const Function& function,const Arguments& values)
{
std::string source="void main(){";
std::string list;
for(std::size_t index=0;index<values.size();++index){
const std::string name="v"+std::to_string(index);
source+=type.name+" "+name+"=dirty_"+type.name+"("+std::to_string(dirty_bits(type,values[index]))+");";
list.append(index?",":"").append(name);
}
const std::string call=function.call+"("+list+")";
source+=function.returns_block?"block b="+call+";give_mark(b.mark);}":call+";}";
INFO(source);
received.fill(-1);
received_receiver=received_object=&received;
given_mark=0;
REQUIRE(fixture.run(source.c_str(),"void main()")==asEXECUTION_FINISHED);
CHECK(received==values);
CHECK(received_receiver==function.receiver);
CHECK(received_object==function.object);
CHECK(given_mark==(function.returns_block?block_mark:0));
}
// Every function of a kind, for every small type. Every value comes to every place, in a register or on the stack.
void run_all(const std::string& kind,std::size_t functions_of_each_type)
{
for(const SmallType& type:types){
const std::vector<Function>& list=functions.at(kind+" "+type.name);
REQUIRE(list.size()==functions_of_each_type);
const std::vector<std::int64_t> choices=values_of(type);
for(std::size_t start=0;start<choices.size();++start){
Arguments values{};
for(std::size_t index=0;index<values.size();++index)values[index]=choices[(start+index)%choices.size()];
for(const Function& function:list)run(type,function,values);
}
}
}
};
constexpr const char* mixed_parameters="(bool, float, int8, double, int, uint8, int64, int16, float, uint16, bool)";
constexpr const char* mixed_arguments="(b,1.5f,i,-2.25,-70000,u,-5000000000,s,-0.5f,w,t);return \"\";";
const std::string mixed_values="0 -3 -70000 200 -5000000000 -300 60000 1, 6 -9 -2";
std::string mixed;
template<class Bool,class Int8,class Uint8,class Int16,class Uint16> void receive_mixed(Bool a,float b,Int8 c,double d,int e,Uint8 f,std::int64_t g,Int16 h,float i,Uint16 j,Bool k)
{
mixed.clear();
for(const std::int64_t value:{std::int64_t{a},std::int64_t{c},std::int64_t{e},std::int64_t{f},g,std::int64_t{h},std::int64_t{j},std::int64_t{k}})mixed.append(mixed.empty()?"":" ").append(std::to_string(value));
// Every fraction here is a quarter.
mixed.append(", ").append(std::to_string(static_cast<int>(b*4))).append(" ").append(std::to_string(static_cast<int>(d*4))).append(" ").append(std::to_string(static_cast<int>(i*4)));
}
// The body gets b (false), t (true), i (-3), u (200), s (-300) and w (60000), all in dirty slots.
std::string with_dirty_values(ScriptFixture& fixture,const std::string& body,const std::string& globals={})
{
const std::string source=globals+"\nstring main(){bool b=dirty_bool(4294967040),t=dirty_bool(4294967041);int8 i=dirty_int8(253);uint8 u=dirty_uint8(4294967240);int16 s=dirty_int16(65236);uint16 w=dirty_uint16(4294961760);"+body+"}";
INFO(source);
REQUIRE(fixture.run(source.c_str(),"string main()")==asEXECUTION_FINISHED);
return fixture.returned_string();
}
// Functions of up to five arguments: every order of these types for up to two, and some of the orders of three to five. The engine makes the calls with
// up to four pointers and numbers itself (cmake/patches/angelscript-plain-calls.patch), and the others as before.
using Kinds=std::tuple<std::int32_t,std::int64_t,float,double,std::int8_t>;
constexpr std::array<const char*,std::tuple_size_v<Kinds>> kind_names{"int","int64","float","double","int8"};
constexpr std::size_t result_place=7;
// A value of its own for every place, which needs the whole of its type. Every fraction here is a quarter.
template<class T> constexpr T sample(std::size_t place)
{
if constexpr(std::is_same_v<T,std::int8_t>)return static_cast<T>(-3-static_cast<int>(place));
else if constexpr(std::is_same_v<T,std::int32_t>)return -70001-static_cast<T>(place);
else if constexpr(std::is_same_v<T,std::int64_t>)return -5000000001-static_cast<T>(place);
else return static_cast<T>(place)-static_cast<T>(20.25);
}
template<class T> void write(std::string& text,T value)
{
if constexpr(std::is_floating_point_v<T>)text.append(" ").append(std::to_string(static_cast<int>(value*4))).append("/4");
else text.append(" ").append(std::to_string(value));
}
struct Widget;
std::string calls_seen;
template<class Result,class... Types> Result see(const Widget* widget,Types... values)
{
calls_seen.append(widget?"\nmethod":"\nfunction");
(write(calls_seen,values),...);
if constexpr(!std::is_void_v<Result>)return sample<Result>(result_place);
}
struct Widget{
template<class Result,class... Types> Result method(Types... values)
{
return see<Result>(this,values...);
}
};
Widget the_widget;
template<class Result,class... Types> struct Short{
static Result function(Types... values)
{
return see<Result>(nullptr,values...);
}
static Result object_first(Widget* widget,Types... values)
{
return see<Result>(widget,values...);
}
static Result object_last(Types... values,Widget* widget)
{
return see<Result>(widget,values...);
}
};
struct ShortCalls{
ScriptFixture fixture;
std::string body;
std::string expected;
int count=0;
ShortCalls()
{
asIScriptEngine* const engine=fixture.engine;
check(engine->RegisterObjectType("widget",0,asOBJ_REF|asOBJ_NOCOUNT),"widget");
check(engine->RegisterGlobalProperty("widget the_widget",&the_widget),"the_widget");
check(engine->RegisterGlobalFunction("void got(int64)",asFUNCTION(+[](asIScriptGeneric* call){write(calls_seen,static_cast<std::int64_t>(call->GetArgQWord(0)));}),asCALL_GENERIC),"got");
check(engine->RegisterGlobalFunction("void got(double)",asFUNCTION(+[](asIScriptGeneric* call){write(calls_seen,call->GetArgDouble(0));}),asCALL_GENERIC),"got");
}
template<std::size_t Pattern,std::size_t... Places> void add_pattern(std::index_sequence<Places...>)
{
constexpr std::size_t length=sizeof...(Places);
constexpr auto kind_at=[](std::size_t place){
std::size_t rest=Pattern;
while(place--)rest/=std::tuple_size_v<Kinds>;
return rest%std::tuple_size_v<Kinds>;
};
constexpr std::size_t result=(Pattern+length)%(std::tuple_size_v<Kinds>+1);
if constexpr(result==std::tuple_size_v<Kinds>)add<void,std::tuple_element_t<kind_at(Places),Kinds>...>("void",std::vector<std::string>{kind_names[kind_at(Places)]...});
else add<std::tuple_element_t<result,Kinds>,std::tuple_element_t<kind_at(Places),Kinds>...>(kind_names[result],std::vector<std::string>{kind_names[kind_at(Places)]...});
}
template<class Result,class... Types> void add(const char* result,const std::vector<std::string>& names)
{
using Called=Short<Result,Types...>;
std::string values;
std::size_t place=0;
(write(values,sample<Types>(place++)),...);
if constexpr(std::is_integral_v<Result>)write(values,std::int64_t{sample<Result>(result_place)});
else if constexpr(!std::is_void_v<Result>)write(values,sample<Result>(result_place));
add(result,names,values,asFUNCTION(Called::function),asFUNCTION(Called::object_first),asFUNCTION(Called::object_last),asSMethodPtr<sizeof(void(Widget::*)())>::Convert(&Widget::method<Result,Types...>));
}
void add(const std::string& result,const std::vector<std::string>& names,const std::string& values,const asSFuncPtr& function,const asSFuncPtr& object_first,const asSFuncPtr& object_last,const asSFuncPtr& method)
{
std::string parameters;
std::string arguments;
for(std::size_t place=0;place<names.size();++place){
parameters.append(place?", ":"").append(names[place]);
arguments.append(place?",":"").append(names[place]).append("_").append(std::to_string(place));
}
asIScriptEngine* const engine=fixture.engine;
const auto register_one=[&](const std::string& name,const asSFuncPtr& called,asDWORD convention){
const std::string numbered=name+std::to_string(count);
const std::string declaration=result+" "+numbered+"("+parameters+")";
const bool is_method=convention!=asCALL_CDECL;
check(is_method?engine->RegisterObjectMethod("widget",declaration.c_str(),called,convention):engine->RegisterGlobalFunction(declaration.c_str(),called,convention),declaration);
const std::string call=(is_method?"the_widget.":"")+numbered+"("+arguments+")";
body+=result=="void"?call+";":result.starts_with("int")?"got(int64("+call+"));":"got(double("+call+"));";
expected+=(is_method?"\nmethod":"\nfunction")+values;
};
register_one("function",function,asCALL_CDECL);
register_one("object_first",object_first,asCALL_CDECL_OBJFIRST);
register_one("object_last",object_last,asCALL_CDECL_OBJLAST);
register_one("method",method,asCALL_THISCALL);
++count;
}
template<std::size_t Length,std::size_t Step,std::size_t... Numbers> void add_length(std::index_sequence<Numbers...>)
{
(add_pattern<Numbers*Step>(std::make_index_sequence<Length>()),...);
}
void run()
{
std::string source="void main(){";
for(int place=0;place<5;++place){
const std::string number=std::to_string(place);
source+="int int_"+number+"=-70001-"+number+";int64 int64_"+number+"=int64(-5000000001)-"+number+";float float_"+number+"="+number+"-20.25f;double double_"+number+"="+number+"-20.25;int8 int8_"+number+"=dirty_int8("+std::to_string(5*256+(253-place))+");";
}
source+=body+"}";
check(fixture.engine->RegisterGlobalFunction("int8 dirty_int8(uint)",asFUNCTION(dirty),asCALL_CDECL),"dirty_int8");
calls_seen.clear();
REQUIRE(fixture.run(source.c_str(),"void main()")==asEXECUTION_FINISHED);
CHECK(calls_seen==expected);
}
};
}

TEST_CASE("a small value a native function returned has a slot with other bits above it")
{
// Else no other test here would show anything.
Calls calls;
for(const SmallType& type:calls.types){
for(const std::int64_t value:values_of(type)){
const std::uint32_t bits=dirty_bits(type,value);
const std::string source="void main(){"+type.name+" v=dirty_"+type.name+"("+std::to_string(bits)+");slot_"+type.name+"(v);}";
INFO(source);
slot=0;
REQUIRE(calls.fixture.run(source.c_str(),"void main()")==asEXECUTION_FINISHED);
CHECK(slot==bits);
CHECK(slot!=static_cast<std::uint32_t>(static_cast<std::int32_t>(value)));
}
}
}

TEST_CASE("a native function of any convention receives the small values of a script")
{
Calls().run_all("narrow",18);
}

TEST_CASE("a function of the generic convention receives the small values of a script")
{
Calls().run_all("generic",1);
}

TEST_CASE("the engine extends small arguments to 32 bits where the caller has to"*doctest::skip(!caller_extends))
{
Calls().run_all("wide",18);
}

TEST_CASE("small arguments between others leave those alone")
{
Calls calls;
asIScriptEngine* const engine=calls.fixture.engine;
check(engine->RegisterGlobalFunction((std::string("void narrow")+mixed_parameters).c_str(),asFUNCTION((receive_mixed<bool,std::int8_t,std::uint8_t,std::int16_t,std::uint16_t>)),asCALL_CDECL),"narrow");
check(engine->RegisterGlobalFunction((std::string("void wide")+mixed_parameters).c_str(),asFUNCTION((receive_mixed<int,int,int,int,int>)),asCALL_CDECL),"wide");
for(const std::string name:{"narrow","wide"}){
if(name=="wide"&&!caller_extends)continue;
CAPTURE(name);
mixed.clear();
with_dirty_values(calls.fixture,name+mixed_arguments);
CHECK(mixed==mixed_values);
}
}

TEST_CASE("small arguments among references, a \"?\", a handle and a small object are found, and those left alone")
{
Calls calls;
asIScriptEngine* const engine=calls.fixture.engine;
using Small=std::conditional_t<caller_extends,int,std::int8_t>;
using Flag=std::conditional_t<caller_extends,int,bool>;
static std::string seen;
static int counted=0;
check(engine->RegisterObjectType("counted",0,asOBJ_REF|asOBJ_NOCOUNT),"counted");
check(engine->RegisterGlobalProperty("counted the_counted",&counted),"the_counted");
check(engine->RegisterObjectType("tiny",sizeof(Tiny),asOBJ_VALUE|asOBJ_POD|asOBJ_APP_CLASS_ALLINTS|asGetTypeTraits<Tiny>()),"tiny");
check(engine->RegisterObjectProperty("tiny","int8 x",asOFFSET(Tiny,x)),"x");
check(engine->RegisterObjectProperty("tiny","int8 y",asOFFSET(Tiny,y)),"y");
constexpr void (*take)(const zodiac::String&,Flag,const void*,int,Small,const int*,Small,double,Flag,Small)=[](const zodiac::String& text,Flag a,const void* any,int any_type,Small b,const int* handle,Small c,double d,Flag e,Small f){
seen=std::string(text.bytes())+(any_type==asTYPEID_INT32?std::to_string(*static_cast<const int*>(any)):"?")+(handle==&counted?" handle":" ?");
for(const int value:{int{a},int{b},int{c},static_cast<int>(d),int{e},int{f}})seen.append(" ").append(std::to_string(value));
};
check(engine->RegisterGlobalFunction("void take(const string &in, bool, const ?&in, int8, counted@, enum_int8, double, bool, int8)",asFUNCTION(take),asCALL_CDECL),"take");
with_dirty_values(calls.fixture,"take(\"text \",b,42,i,the_counted,enum_int8(i),5,t,i);return \"\";");
CHECK(seen=="text 42 handle 0 -3 -3 5 1 -3");
constexpr void (*take_tiny)(const std::int8_t&,Tiny,Small)=[](const std::int8_t& reference,Tiny tiny,Small value){
seen=std::to_string(reference)+" "+std::to_string(tiny.x)+" "+std::to_string(tiny.y)+" "+std::to_string(value);
};
check(engine->RegisterGlobalFunction("void take_tiny(const int8 &in, tiny, int8)",asFUNCTION(take_tiny),asCALL_CDECL),"take_tiny");
with_dirty_values(calls.fixture,"tiny a;a.x=5;a.y=-6;take_tiny(i,a,i);return \"\";");
CHECK(seen=="-3 5 -6 -3");
}

TEST_CASE("small objects passed by value reach a native function whole, in registers and on the stack"*doctest::skip(!caller_extends))
{
// The arrays that take the arguments are not cleared before a call (cmake/patches/angelscript-native-call.patch).
struct Three{
int a,b,c;
};
struct Pair{
std::int64_t a,b;
};
struct Point{
float x,y,z;
};
struct Direction{
double x,y;
};
ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
constexpr asDWORD value=asOBJ_VALUE|asOBJ_POD;
constexpr asDWORD floats=asOBJ_APP_CLASS_ALLFLOATS;
constexpr asDWORD integers=asOBJ_APP_CLASS_ALLINTS;
check(engine->RegisterObjectType("three",sizeof(Three),value|integers|asGetTypeTraits<Three>()),"three");
check(engine->RegisterObjectType("pair",sizeof(Pair),value|integers|asGetTypeTraits<Pair>()),"pair");
check(engine->RegisterObjectType("point",sizeof(Point),value|floats|asGetTypeTraits<Point>()),"point");
check(engine->RegisterObjectType("direction",sizeof(Direction),value|floats|asGetTypeTraits<Direction>()),"direction");
check(engine->RegisterObjectProperty("three","int a",asOFFSET(Three,a)),"a");
check(engine->RegisterObjectProperty("three","int b",asOFFSET(Three,b)),"b");
check(engine->RegisterObjectProperty("three","int c",asOFFSET(Three,c)),"c");
check(engine->RegisterObjectProperty("pair","int64 a",asOFFSET(Pair,a)),"a");
check(engine->RegisterObjectProperty("pair","int64 b",asOFFSET(Pair,b)),"b");
check(engine->RegisterObjectProperty("point","float x",asOFFSET(Point,x)),"x");
check(engine->RegisterObjectProperty("point","float y",asOFFSET(Point,y)),"y");
check(engine->RegisterObjectProperty("point","float z",asOFFSET(Point,z)),"z");
check(engine->RegisterObjectProperty("direction","double x",asOFFSET(Direction,x)),"x");
check(engine->RegisterObjectProperty("direction","double y",asOFFSET(Direction,y)),"y");
static std::string seen;
// The six integer and the eight floating point registers are full where an object ends. An object that would be split is all on the stack in C++,
// which AngelScript does not do.
constexpr void (*take)(Three,Point,int,Pair,Direction,float,int,Point,float,Direction,Three,int,Pair,double)=[](Three a,Point b,int c,Pair d,Direction e,float f,int g,Point h,float i,Direction j,Three k,int l,Pair m,double n){
seen.clear();
for(const double number:std::initializer_list<double>{double(a.a),double(a.b),double(a.c),b.x,b.y,b.z,double(c),double(d.a),double(d.b),e.x,e.y,f,double(g),h.x,h.y,h.z,i,j.x,j.y,double(k.a),double(k.b),double(k.c),double(l),double(m.a),double(m.b),n})seen.append(std::to_string(static_cast<int>(number))).append(" ");
};
check(engine->RegisterGlobalFunction("void take(three,point,int,pair,direction,float,int,point,float,direction,three,int,pair,double)",asFUNCTION(take),asCALL_CDECL),"take");
REQUIRE(fixture.run("void main(){three a;a.a=-1;a.b=2;a.c=-3;point b;b.x=4;b.y=-5;b.z=6;pair d;d.a=-7;d.b=8;direction e;e.x=9;e.y=-10;for(int i=0;i<2;++i)take(a,b,11,d,e,12,13,b,14,e,a,15,d,16);}","void main()")==asEXECUTION_FINISHED);
CHECK(seen=="-1 2 -3 4 -5 6 11 -7 8 9 -10 12 13 4 -5 6 14 9 -10 -1 2 -3 15 -7 8 16 ");
}

TEST_CASE("a method of a template's instance receives a small argument")
{
// The engine registers the methods of an instance itself. A native one cannot take a T by value.
Calls calls;
asIScriptEngine* const engine=calls.fixture.engine;
static int box=0;
constexpr void* (*make)(asITypeInfo*)=[](asITypeInfo*)->void*{return &box;};
using Small=std::conditional_t<caller_extends,int,std::int16_t>;
static std::int64_t given=0;
constexpr void (*give)(const void*,Small,void*)=[](const void*,Small value,void*){given=value;};
check(engine->RegisterObjectType("box<class T>",0,asOBJ_REF|asOBJ_NOCOUNT|asOBJ_TEMPLATE),"box");
check(engine->RegisterObjectBehaviour("box<T>",asBEHAVE_FACTORY,"box<T>@ f(int&in)",asFUNCTION(make),asCALL_CDECL),"factory");
check(engine->RegisterObjectMethod("box<T>","void give(const T &in, int16)",asFUNCTION(give),asCALL_CDECL_OBJLAST),"give");
with_dirty_values(calls.fixture,"box<int16> x;x.give(1,s);return \"\";");
CHECK(given==-300);
}

TEST_CASE("an opAssign that is a method of another object is called on that object when the engine copies")
{
// It was called as a plain function, with the copied object in place of the other one.
struct Gauge{
std::int64_t value;
std::int64_t copies;
};
struct Setter{
std::int64_t calls=0;
bool correct=true;
const Setter* self=this;
Gauge& object_first(Gauge* object,const Gauge& other)
{
return set(*object,other);
}
Gauge& object_last(const Gauge& other,Gauge* object)
{
return set(*object,other);
}
Gauge& set(Gauge& object,const Gauge& other)
{
correct=correct&&self==this;
++calls;
object.value=other.value;
++object.copies;
return object;
}
};
for(const bool first:{true,false}){
CAPTURE(first);
ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
Setter setter;
constexpr void (*make)(Gauge*)=[](Gauge* object){*object={};};
check(engine->RegisterObjectType("gauge",sizeof(Gauge),asOBJ_VALUE|asOBJ_APP_CLASS_C|asOBJ_APP_CLASS_A|asOBJ_APP_CLASS_ALLINTS),"gauge");
check(engine->RegisterObjectBehaviour("gauge",asBEHAVE_CONSTRUCT,"void f()",asFUNCTION(make),asCALL_CDECL_OBJLAST),"constructor");
check(engine->RegisterObjectBehaviour("gauge",asBEHAVE_DESTRUCT,"void f()",asFUNCTION(+[](Gauge*){}),asCALL_CDECL_OBJLAST),"destructor");
check(engine->RegisterObjectProperty("gauge","int64 value",asOFFSET(Gauge,value)),"value");
check(engine->RegisterObjectProperty("gauge","int64 copies",asOFFSET(Gauge,copies)),"copies");
check(first?engine->RegisterObjectMethod("gauge","gauge& opAssign(const gauge&in)",asMETHOD(Setter,object_first),asCALL_THISCALL_OBJFIRST,&setter):engine->RegisterObjectMethod("gauge","gauge& opAssign(const gauge&in)",asMETHOD(Setter,object_last),asCALL_THISCALL_OBJLAST,&setter),"opAssign");
REQUIRE(fixture.run("class holder{int before=1;gauge g;int after=2;}string main(){holder x,y;y.g.value=7;x=y;holder z=x;array<holder> l;l.insert_last(z);array<gauge> v(2);v[1].value=5;array<gauge> w=v;"
"return \"\"+x.g.value+x.g.copies+x.before+x.after+z.g.value+l[0].g.value+w[0].value+w[1].value+y.g.value+y.g.copies;}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="7112770570");
CHECK(setter.correct);
CHECK(setter.calls>=5);
}
}

TEST_CASE("a factory of any kind makes and copies the objects that the engine makes itself")
{
// One that is a method of another object was called as a generic function: no object for the script, and one that nobody had.
struct Unit{
int references=1;
int number=0;
};
struct Maker{
int live=0;
const Maker* self=this;
bool correct=true;
virtual ~Maker()=default;
Unit* add(int number)
{
correct=correct&&self==this;
++live;
return new Unit{1,number};
}
Unit* make()
{
return add(1);
}
Unit* copy(const Unit& other)
{
return add(other.number);
}
virtual Unit* make_virtual()
{
return add(1);
}
virtual Unit* copy_virtual(const Unit& other)
{
return add(other.number);
}
};
// So that the maker's part of it is not at the start of the object.
struct Before{
std::int64_t values[3]={};
virtual ~Before()=default;
};
struct Both:Before,Maker{
Unit* make_virtual() override
{
return add(1);
}
};
static Both maker;
maker.live=0;
struct Way{
std::string name;
asSFuncPtr make;
asSFuncPtr copy;
asDWORD convention;
};
const Way ways[]={
{"function",asFUNCTION(+[]{return maker.make();}),asFUNCTION(+[](const Unit& other){return maker.copy(other);}),asCALL_CDECL},
{"generic",asFUNCTION(+[](asIScriptGeneric* call){call->SetReturnAddress(maker.make());}),asFUNCTION(+[](asIScriptGeneric* call){call->SetReturnAddress(maker.copy(*static_cast<const Unit*>(call->GetArgAddress(0))));}),asCALL_GENERIC},
{"method",asMETHODPR(Both,make,(),Unit*),asMETHODPR(Both,copy,(const Unit&),Unit*),asCALL_THISCALL_ASGLOBAL},
{"virtual method",asMETHODPR(Both,make_virtual,(),Unit*),asMETHODPR(Both,copy_virtual,(const Unit&),Unit*),asCALL_THISCALL_ASGLOBAL},
{"object first",asFUNCTION(+[](Both* object){return object->make();}),asFUNCTION(+[](Both* object,const Unit& other){return object->copy(other);}),asCALL_CDECL_OBJFIRST},
{"object last",asFUNCTION(+[](Both* object){return object->make();}),asFUNCTION(+[](const Unit& other,Both* object){return object->copy(other);}),asCALL_CDECL_OBJLAST},
};
for(const Way& way:ways){
CAPTURE(way.name);
{
ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
void* const object=way.convention==asCALL_CDECL||way.convention==asCALL_GENERIC?nullptr:&maker;
check(engine->RegisterObjectType("unit",0,asOBJ_REF),"unit");
check(engine->RegisterObjectBehaviour("unit",asBEHAVE_ADDREF,"void f()",asFUNCTION(+[](Unit* unit){++unit->references;}),asCALL_CDECL_OBJLAST),"addref");
check(engine->RegisterObjectBehaviour("unit",asBEHAVE_RELEASE,"void f()",asFUNCTION(+[](Unit* unit){if(--unit->references==0){--maker.live;delete unit;}}),asCALL_CDECL_OBJLAST),"release");
check(engine->RegisterObjectBehaviour("unit",asBEHAVE_FACTORY,"unit@ f()",way.make,way.convention,object),"factory");
check(engine->RegisterObjectBehaviour("unit",asBEHAVE_FACTORY,"unit@ f(const unit&in)",way.copy,way.convention,object),"copy factory");
check(engine->RegisterObjectMethod("unit","unit& opAssign(const unit&in)",asFUNCTION(+[](Unit* unit,const Unit& other){unit->number=other.number;return unit;}),asCALL_CDECL_OBJFIRST),"opAssign");
check(engine->RegisterObjectProperty("unit","int number",asOFFSET(Unit,number)),"number");
REQUIRE(fixture.run("class holder{unit u;}string main(){array<unit> a(2);a[1].number=7;a.resize(3);a.insert_last(a[1]);array<unit> b=a;holder h;h.u.number+=5;unit c;unit d=a[1];"
"return \"\"+a.length()+a[0].number+a[1].number+a[2].number+a[3].number+b[1].number+b[2].number+h.u.number+c.number+d.number;}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="4171771617");
}
CHECK(maker.live==0);
CHECK(maker.correct);
}
}

TEST_CASE("a template callback of any kind decides about an instance")
{
struct Judge{
int calls=0;
bool method(asITypeInfo* type,bool& no_collection)
{
++calls;
no_collection=true;
return type->GetSubTypeId()!=asTYPEID_INT64;
}
};
static Judge judge;
judge.calls=0;
struct Way{
std::string name;
asSFuncPtr function;
asDWORD convention;
};
const Way ways[]={
{"function",asFUNCTION(+[](asITypeInfo* type,bool& no_collection){return judge.method(type,no_collection);}),asCALL_CDECL},
{"method",asMETHOD(Judge,method),asCALL_THISCALL_ASGLOBAL},
{"object first",asFUNCTION(+[](Judge* object,asITypeInfo* type,bool& no_collection){return object->method(type,no_collection);}),asCALL_CDECL_OBJFIRST},
{"object last",asFUNCTION(+[](asITypeInfo* type,bool& no_collection,Judge* object){return object->method(type,no_collection);}),asCALL_CDECL_OBJLAST},
};
for(const Way& way:ways){
CAPTURE(way.name);
const int before=judge.calls;
ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
check(engine->RegisterObjectType("box<class T>",0,asOBJ_REF|asOBJ_NOCOUNT|asOBJ_TEMPLATE),"box");
check(engine->RegisterObjectBehaviour("box<T>",asBEHAVE_TEMPLATE_CALLBACK,"bool f(int&in, bool&out)",way.function,way.convention,way.convention==asCALL_CDECL?nullptr:&judge),"callback");
CHECK(engine->GetTypeInfoByDecl("box<int>")!=nullptr);
CHECK(judge.calls>before);
CHECK(engine->GetTypeInfoByDecl("box<int64>")==nullptr);
}
}

TEST_CASE("a bool with any byte but 0 is true to a native function, as it is to the script"*doctest::skip(!caller_extends))
{
Calls calls;
const std::string source="void main(){bool v=dirty_bool(4294967168);"+calls.functions.at("wide bool").front().call+"(v,v,v,v,v,v,v,v);}";
INFO(source);
received.fill(-1);
REQUIRE(calls.fixture.run(source.c_str(),"void main()")==asEXECUTION_FINISHED);
for(const std::int64_t value:received)CHECK(value==1);
}

TEST_CASE("a small argument the application gives a script reaches a native function")
{
Calls calls;
ScriptFixture& fixture=calls.fixture;
asIScriptModule* const module=fixture.engine->GetModule("test",asGM_ALWAYS_CREATE);
const std::string call=calls.functions.at(caller_extends?"wide int8":"narrow int8").front().call;
const std::string word_call=calls.functions.at(caller_extends?"wide int16":"narrow int16").front().call;
const std::string source="void bytes(int8 a){"+call+"(a,a,a,a,a,a,a,a);}void words(int16 a){"+word_call+"(a,a,a,a,a,a,a,a);}int8 back(int a){return dirty_int8(a);}bool back_bool(uint a){return dirty_bool(a);}";
REQUIRE(module->AddScriptSection("test",source.c_str())>=0);
REQUIRE(module->Build()>=0);
asIScriptContext* const context=fixture.engine->CreateContext();
const auto prepare=[&](const char* name){
REQUIRE(context->Prepare(module->GetFunctionByName(name))>=0);
};
// The slot holds what an earlier call left there.
prepare("bytes");
*static_cast<std::uint32_t*>(context->GetAddressOfArg(0))=0x55555555;
REQUIRE(context->SetArgByte(0,static_cast<asBYTE>(-3))>=0);
REQUIRE(context->Execute()==asEXECUTION_FINISHED);
for(const std::int64_t value:received)CHECK(value==-3);
prepare("words");
*static_cast<std::uint32_t*>(context->GetAddressOfArg(0))=0x55555555;
REQUIRE(context->SetArgWord(0,static_cast<asWORD>(-300))>=0);
REQUIRE(context->Execute()==asEXECUTION_FINISHED);
for(const std::int64_t value:received)CHECK(value==-300);
// And back: the application reads only the value's own bits.
prepare("back");
REQUIRE(context->SetArgDWord(0,0x555555FD)>=0);
REQUIRE(context->Execute()==asEXECUTION_FINISHED);
CHECK(static_cast<std::int8_t>(context->GetReturnByte())==-3);
prepare("back_bool");
REQUIRE(context->SetArgDWord(0,0x55555500)>=0);
REQUIRE(context->Execute()==asEXECUTION_FINISHED);
CHECK(context->GetReturnByte()==0);
context->Release();
}

TEST_CASE("a script computes with the value of a small variable only")
{
Calls calls;
ScriptFixture& fixture=calls.fixture;
// Numbers go to the native side as int, which has no other bits, so a wrong text is not taken for a wrong value here.
CHECK(with_dirty_values(fixture,"int a=i,c=u,d=s,e=w;return a+\",\"+c+\",\"+d+\",\"+e+\",\"+double(i)+\",\"+int64(s)+\",\"+(i*2)+\",\"+(u+1)+\",\"+int(-s)+\",\"+(w>>4);")=="-3,200,-300,60000,-3,-300,-6,201,300,3750");
CHECK(with_dirty_values(fixture,"int8 a=i;a+=1;++a;uint8 c=u;c-=1;int d=a,e=c;return d+\",\"+e+\",\"+(i<0?1:0)+(u>199?1:0)+(i==-3?1:0)+(s!=-300?1:0)+(w<=60000?1:0);")=="-1,199,11101");
CHECK(with_dirty_values(fixture,"string r;if(b)r+=\"if \";if(!b)r+=\"not \";if(b==t)r+=\"equal \";if(b!=false)r+=\"unequal \";if(b^^t)r+=\"xor \";if(b^^false)r+=\"xor2 \";if(b&&t)r+=\"and \";if(b||t)r+=\"or \";if(b||b)r+=\"or2 \";"
"r+=b?\"yes \":\"no \";while(b){r+=\"while \";break;}do{r+=\"do \";}while(b);for(;b;)r+=\"for \";switch(i){case -3:r+=\"case \";break;default:r+=\"default \";}return r;")=="not xor or no do case ");
CHECK(with_dirty_values(fixture,"return pick(b)+pick(t)+pick(same(b))+pick(same(t));","string pick(bool v){return v?\"1\":\"0\";}bool same(bool v){return v;}")=="0101");
}

TEST_CASE("what a script stores of a small variable is its value")
{
Calls calls;
ScriptFixture& fixture=calls.fixture;
const std::string globals="bool gb=true;int8 gi;int16 gs;class Kept{bool b=true;int8 i;uint8 u;int16 s;uint16 w;}string pick(bool v){return v?\"1\":\"0\";}";
CHECK(with_dirty_values(fixture,"gb=b;gi=i;gs=s;Kept k;k.b=b;k.i=i;k.u=u;k.s=s;k.w=w;Kept c=k;return pick(gb)+int(gi)+\",\"+int(gs)+\"|\"+pick(c.b)+int(c.i)+\",\"+int(c.u)+\",\"+int(c.s)+\",\"+int(c.w);",globals)=="0-3,-300|0-3,200,-300,60000");
CHECK(with_dirty_values(fixture,"array<bool> x={t,b,t};x.insert_last(b);x[0]=b;array<int8> y={5,i};y.insert_last(i);y[0]=i;array<int16> z(2,s);return pick(x[0])+pick(x[1])+pick(x[2])+pick(x[3])+x.find(b)+\"|\"+int(y[0])+int(y[1])+int(y[2])+y.find(i)+\"|\"+int(z[0])+int(z[1]);",globals)=="00100|-3-3-30|-300-300");
// The save file of a game: the dictionary, the text it serializes to, and what comes back from it, from a file too.
CHECK(with_dirty_values(fixture,"dictionary d={{\"listed\",b}};d.set(\"set\",b);d[\"index\"]=b;d.set(\"true\",t);d.set(\"i\",i);d[\"u\"]=u;d.set(\"s\",s);d[\"w\"]=w;array<bool> x={b,t};d.set(\"x\",@x);array<int8> y={i};d.set(\"y\",@y);"
"write_file(\"save.txt\",d.serialize());return read_file(\"save.txt\");",globals)=="zodiac-dictionary 1\nbool \"listed\" false\nbool \"set\" false\nbool \"index\" false\nbool \"true\" true\nint64 \"i\" -3\nint64 \"u\" 200\nint64 \"s\" -300\nint64 \"w\" 60000\narray<bool> \"x\" 2\nfalse\ntrue\narray<int8> \"y\" 1\n-3\n");
CHECK(with_dirty_values(fixture,"dictionary d;d.set(\"b\",b);d.set(\"i\",i);d.set(\"s\",s);dictionary e;e.deserialize(d.serialize());bool rb=true;int8 ri=0;int64 rs=0;e.get(\"b\",rb);e.get(\"i\",ri);e.get(\"s\",rs);return pick(rb)+int(ri)+rs;",globals)=="0-3-300");
}

TEST_CASE("the text of a small variable is that of its value")
{
Calls calls;
ScriptFixture& fixture=calls.fixture;
const std::string expected="false,true,-3,200,-300,60000";
CHECK(with_dirty_values(fixture,"return b+\",\"+t+\",\"+i+\",\"+u+\",\"+s+\",\"+w;")==expected);
CHECK(with_dirty_values(fixture,"return \"\"+b+\",\"+t+\",\"+i+\",\"+u+\",\"+s+\",\"+w;")==expected);
CHECK(with_dirty_values(fixture,"return string(b)+\",\"+string(t)+\",\"+string(i)+\",\"+string(u)+\",\"+string(s)+\",\"+string(w);")==expected);
CHECK(with_dirty_values(fixture,"string r;r+=b;r+=\",\";r+=t;r+=\",\";r+=i;r+=\",\";r+=u;r+=\",\";r+=s;r+=\",\";r+=w;return r;")==expected);
CHECK(with_dirty_values(fixture,"string f,v;f=b;v=i;return f+v;")=="false-3");
CHECK(with_dirty_values(fixture,"return format(\"{},{},{},{},{},{}\",b,t,i,u,s,w);")==expected);
// An operator of the script's own leaves such a slot too.
CHECK(with_dirty_values(fixture,"int8 a=3;uint8 c=200;return string(-a)+\",\"+string(-s)+\",\"+string(~c)+\",\"+string(~w);")=="-3,300,55,5535");
}

TEST_CASE("the kit's functions take a false option for false")
{
Calls calls;
ScriptFixture& fixture=calls.fixture;
CHECK(with_dirty_values(fixture,"return \"aaa\".replace(\"a\",\"b\",b)+\"|\"+\"x,,y\".split(\",\",b).length();")=="baa|2");
CHECK(with_dirty_values(fixture,"dictionary inner={{\"z\",1},{\"a\",2}};dictionary d={{\"y\",@inner}};d.sort_keys(b);return inner.keys().join(\"\");")=="za");
CHECK(with_dirty_values(fixture,"bool made=create_directory(\"deep/deeper\",b);return made?\"made\":last_file_error();")=="cannot create \"deep/deeper\": file not found");
// A folder with a player's files in it.
CHECK(with_dirty_values(fixture,"create_directory(\"saves\");write_file(\"saves/player.txt\",\"x\");bool gone=delete_directory(\"saves\",b);return (gone?\"deleted\":\"kept\")+read_file(\"saves/player.txt\");")=="keptx");
CHECK(with_dirty_values(fixture,"pack p;bool made=p.open(\"new.zpk\",\"k\",b);return (made?\"made\":\"not made\")+(file_exists(\"new.zpk\")?\", there\":\"\");")=="not made");
CHECK(with_dirty_values(fixture,"pack p;p.open(\"mounted.zpk\",\"k\",true);mount_pack(p,\"game:/\",b);bool written=write_file(\"game:/x.txt\",\"x\");return written?\"written\":\"read-only\";")=="read-only");
}

TEST_CASE("a plugin's native function receives small values")
{
Calls calls;
ScriptFixture& fixture=calls.fixture;
const std::string declaration=std::string("void plugin_mixed")+mixed_parameters;
REQUIRE(fixture.abi()->register_native_function(fixture.abi(),declaration.c_str(),caller_extends?reinterpret_cast<void(*)(void)>(&receive_mixed<int,int,int,int,int>):reinterpret_cast<void(*)(void)>(&receive_mixed<bool,std::int8_t,std::uint8_t,std::int16_t,std::uint16_t>))==ZODIAC_OK);
mixed.clear();
with_dirty_values(fixture,std::string("plugin_mixed")+mixed_arguments);
CHECK(mixed==mixed_values);
}

TEST_CASE("a plugin's function reads and returns small values through the host's table")
{
Calls calls;
ScriptFixture& fixture=calls.fixture;
table=fixture.abi();
// The slot of what it returns has nothing above the value but zeros; the ones it reads are dirty.
REQUIRE(table->register_function(table,"int8 plugin_int8(int8)",[](zodiac_call* call){table->ret_int32(call,table->arg_int32(call,0));},nullptr)==ZODIAC_OK);
REQUIRE(table->register_function(table,"uint8 plugin_uint8(uint8)",[](zodiac_call* call){table->ret_int64(call,table->arg_int64(call,0));},nullptr)==ZODIAC_OK);
REQUIRE(table->register_function(table,"int16 plugin_int16(int16)",[](zodiac_call* call){table->ret_double(call,table->arg_double(call,0));},nullptr)==ZODIAC_OK);
REQUIRE(table->register_function(table,"uint16 plugin_uint16(uint16)",[](zodiac_call* call){table->ret_int32(call,table->arg_int32(call,0));},nullptr)==ZODIAC_OK);
REQUIRE(table->register_function(table,"bool plugin_bool(bool)",[](zodiac_call* call){table->ret_bool(call,table->arg_bool(call,0));},nullptr)==ZODIAC_OK);
CHECK(with_dirty_values(fixture,"int8 ri=plugin_int8(i);uint8 ru=plugin_uint8(u);int16 rs=plugin_int16(s);uint16 rw=plugin_uint16(w);bool rb=plugin_bool(b),rt=plugin_bool(t);"
"return (rb?\"1\":\"0\")+(rt?\"1\":\"0\")+int(ri)+\",\"+int(ru)+\",\"+int(rs)+\",\"+int(rw)+\"|\"+rb+rt+ri+ru+rs+rw;")=="01-3,200,-300,60000|falsetrue-3200-30060000");
table=nullptr;
}

TEST_CASE("a function with a few arguments receives them and returns its value, whatever their types and their order")
{
SUBCASE("up to two arguments"){
ShortCalls calls;
calls.add_length<0,1>(std::make_index_sequence<1>());
calls.add_length<1,1>(std::make_index_sequence<5>());
calls.add_length<2,1>(std::make_index_sequence<25>());
calls.run();
}
SUBCASE("three arguments"){
ShortCalls calls;
calls.add_length<3,4>(std::make_index_sequence<31>());
calls.run();
}
SUBCASE("four and five arguments"){
ShortCalls calls;
calls.add_length<4,17>(std::make_index_sequence<36>());
calls.add_length<5,163>(std::make_index_sequence<19>());
calls.run();
}
}

TEST_CASE("a function with a few arguments receives references, a \"?\" and handles")
{
Calls calls;
asIScriptEngine* const engine=calls.fixture.engine;
static std::string seen;
static int counted=0;
check(engine->RegisterObjectType("counted",0,asOBJ_REF|asOBJ_NOCOUNT),"counted");
check(engine->RegisterGlobalProperty("counted the_counted",&counted),"the_counted");
static constexpr auto text_of=[](const void* any,int type){
return type==asTYPEID_INT32?std::to_string(*static_cast<const int*>(any)):std::string("?");
};
constexpr const int& (*any_first)(const void*,int,const int&)=[](const void* any,int type,const int& last)->const int&{
seen+=text_of(any,type)+" "+std::to_string(last)+"|";
return last;
};
check(engine->RegisterGlobalFunction("const int &any_first(const ?&in,const int &in)",asFUNCTION(any_first),asCALL_CDECL),"any_first");
constexpr void (*any_last)(const int*,int,const void*,int)=[](const int* handle,int number,const void* any,int type){
seen+=(handle==&counted?"handle ":handle?"? ":"null ")+std::to_string(number)+" "+text_of(any,type)+"|";
};
check(engine->RegisterGlobalFunction("void any_last(counted@,int,const ?&in)",asFUNCTION(any_last),asCALL_CDECL),"any_last");
// With the object and the type of the "?" it has one more than four.
constexpr std::int64_t (*any_method)(int*,int,const void*,int,std::int64_t)=[](int* object,int number,const void* any,int type,std::int64_t last)->std::int64_t{
seen+=(object==&counted?"object ":"? ")+std::to_string(number)+" "+text_of(any,type)+" "+std::to_string(last)+"|";
return last-1;
};
check(engine->RegisterObjectMethod("counted","int64 any_method(int,const ?&in,int64)",asFUNCTION(any_method),asCALL_CDECL_OBJFIRST),"any_method");
check(engine->RegisterObjectMethod("counted","void change(int &out,double &out)",asFUNCTION(+[](int& number,double& fraction,int* object){number=42;fraction=2.5;seen+=object==&counted?"object|":"?|";}),asCALL_CDECL_OBJLAST),"change");
seen.clear();
REQUIRE(calls.fixture.run("string main(){int a=5,b;double c;int r=any_first(a,7);any_last(the_counted,-1,r+1);any_last(null,-2,a);int64 l=the_counted.any_method(3,a,-5000000000);the_counted.change(b,c);return \"\"+r+\" \"+l+\" \"+b+\" \"+c;}","string main()")==asEXECUTION_FINISHED);
CHECK(calls.fixture.returned_string()=="7 -5000000001 42 2.5");
CHECK(seen=="5 7|handle -1 8|null -2 5|object 3 5 -5000000000|object|");
}

TEST_CASE("a method with a few arguments is not called on a null handle, and a C++ exception of a function becomes a script's")
{
ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
static int called=0;
check(engine->RegisterObjectType("widget",0,asOBJ_REF|asOBJ_NOCOUNT),"widget");
check(engine->RegisterObjectMethod("widget","int method(int)",asFUNCTION(+[](void*,int number){++called;return number;}),asCALL_CDECL_OBJFIRST),"method");
check(engine->RegisterGlobalFunction("int64 fail(int)",asFUNCTION(+[](int number)->std::int64_t{++called;if(number)throw number;return 5;}),asCALL_CDECL),"fail");
called=0;
CHECK(fixture.run("void main(){widget@ w;w.method(1);}","void main()")==asEXECUTION_EXCEPTION);
CHECK(called==0);
called=0;
CHECK(fixture.run("void main(){string s=\"held\";fail(0);fail(1);fail(0);}","void main()")==asEXECUTION_EXCEPTION);
CHECK(called==2);
}

namespace {
// An object of the application that only counts its references.
struct Counted{
int references=1;
};
Counted the_counted;
void register_counted(asIScriptEngine* engine)
{
the_counted={};
check(engine->RegisterObjectType("counted",0,asOBJ_REF),"counted");
check(engine->RegisterObjectBehaviour("counted",asBEHAVE_ADDREF,"void f()",asFUNCTION(+[](Counted* object){++object->references;}),asCALL_CDECL_OBJLAST),"addref");
check(engine->RegisterObjectBehaviour("counted",asBEHAVE_RELEASE,"void f()",asFUNCTION(+[](Counted* object){--object->references;}),asCALL_CDECL_OBJLAST),"release");
check(engine->RegisterGlobalProperty("counted the_counted",&the_counted),"the_counted");
}
}

TEST_CASE("a handle that the engine counts for a native function is released after the call")
{
// Such a function can have few arguments, but the shorter call has no place for what is to be done after it.
static int seen=0;
seen=0;
ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
register_counted(engine);
check(engine->RegisterGlobalFunction("void take(counted@+)",asFUNCTION(+[](Counted* object){seen+=object==&the_counted?1:100;}),asCALL_CDECL),"take");
check(engine->RegisterGlobalFunction("int take_two(int,counted@+)",asFUNCTION(+[](int number,Counted* object){seen+=object?100:10;return number+1;}),asCALL_CDECL),"take_two");
check(engine->RegisterObjectMethod("counted","void meet(counted@+)",asFUNCTION(+[](Counted* object,Counted* other){seen+=object==other?1000:100;}),asCALL_CDECL_OBJFIRST),"meet");
REQUIRE(fixture.run("string main(){for(int i=0;i<3;++i)take(the_counted);int n=take_two(1,null);the_counted.meet(the_counted);return \"\"+n;}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="2");
CHECK(seen==1013);
CHECK(the_counted.references==1);
}

TEST_CASE("an object that a native function returns although it raises an exception is released, if its type has a count")
{
// One of a type without a count was released as well, with function 0: a crash.
static Counted plain;
static asIScriptFunction* handler=nullptr;
static bool raises=false;
static constexpr auto returned=[](auto* object){
if(raises)asGetActiveContext()->SetException("raised");
return object;
};
ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
register_counted(engine);
check(engine->RegisterObjectType("plain",0,asOBJ_REF|asOBJ_NOCOUNT),"plain");
check(engine->RegisterFuncdef("int handler(int)"),"handler");
check(engine->RegisterGlobalFunction("counted@ get_counted(int)",asFUNCTION(+[](int){++the_counted.references;return returned(&the_counted);}),asCALL_CDECL),"get_counted");
check(engine->RegisterGlobalFunction("counted@+ borrow_counted(int)",asFUNCTION(+[](int){return returned(&the_counted);}),asCALL_CDECL),"borrow_counted");
check(engine->RegisterGlobalFunction("plain@ get_plain(int)",asFUNCTION(+[](int){return returned(&plain);}),asCALL_CDECL),"get_plain");
check(engine->RegisterObjectMethod("plain","plain@ next(int)",asFUNCTION(+[](Counted* object,int){return returned(object);}),asCALL_CDECL_OBJFIRST),"next");
check(engine->RegisterGlobalFunction("handler@ get_handler(int)",asFUNCTION(+[](int){handler->AddRef();return returned(handler);}),asCALL_CDECL),"get_handler");
check(engine->RegisterGlobalFunction("void keep_handler(handler@)",asFUNCTION(+[](asIScriptFunction* function){handler=function;}),asCALL_CDECL),"keep_handler");
// A script's function that runs in the same context first must leave the type of what is returned as it was.
check(engine->RegisterGlobalFunction("counted@ get_after_call(handler@)",asFUNCTION(+[](asIScriptFunction* function){
asIScriptContext* const context=asGetActiveContext();
CHECK(context->PushState()==asSUCCESS);
CHECK(context->Prepare(function)==asSUCCESS);
CHECK(context->SetArgDWord(0,1)==asSUCCESS);
CHECK(context->Execute()==asEXECUTION_FINISHED);
CHECK(context->PopState()==asSUCCESS);
function->Release();
++the_counted.references;
return returned(&the_counted);
}),asCALL_CDECL),"get_after_call");
check(engine->RegisterGlobalFunction("void raise_from_now()",asFUNCTION(+[]{raises=true;}),asCALL_CDECL),"raise_from_now");
raises=false;
REQUIRE(fixture.run(R"(
int twice(int n){return n*2;}
int all(){
int n=0;
try{get_counted(1);++n;}catch{}
try{counted@ a=borrow_counted(1);++n;}catch{}
try{get_plain(1);++n;}catch{}
try{plain@ a=get_plain(1);++n;}catch{}
try{handler@ a=get_handler(1);n+=a(2);}catch{}
try{get_after_call(twice);++n;}catch{}
return n;
}
string main(){
plain@ object=get_plain(1);
keep_handler(twice);
int finished=all();
raise_from_now();
int raised=all();
try{object.next(1);++raised;}catch{raised+=10;}
return ""+finished+" "+raised+" "+exception_info();
}
)","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="9 10 raised");
CHECK(the_counted.references==1);
handler->Release();
}

TEST_CASE("a method of another object with one number receives both objects, whatever it returns")
{
// One that returns a reference was called by the instruction for a method with one number, which passes one object only: a crash.
struct Shelf{
int numbers[4]={10,20,30,40};
};
struct Keeper{
const void* self=this;
bool correct=true;
int& first(Shelf* shelf,int index)
{
correct=correct&&self==this;
return shelf->numbers[index];
}
int& last(unsigned index,Shelf* shelf)
{
correct=correct&&self==this;
return shelf->numbers[index];
}
int value(Shelf* shelf,int index)
{
return first(shelf,index);
}
};
static Shelf shelf;
shelf={};
Keeper keeper;
ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
check(engine->RegisterObjectType("shelf",0,asOBJ_REF|asOBJ_NOCOUNT),"shelf");
check(engine->RegisterGlobalProperty("shelf the_shelf",&shelf),"the_shelf");
check(engine->RegisterObjectMethod("shelf","int& first(int)",asMETHOD(Keeper,first),asCALL_THISCALL_OBJFIRST,&keeper),"first");
check(engine->RegisterObjectMethod("shelf","const int& last(uint) const",asMETHOD(Keeper,last),asCALL_THISCALL_OBJLAST,&keeper),"last");
check(engine->RegisterObjectMethod("shelf","int value(int)",asMETHOD(Keeper,value),asCALL_THISCALL_OBJFIRST,&keeper),"value");
REQUIRE(fixture.run("string main(){the_shelf.first(1)+=5;int i=2;return \"\"+the_shelf.first(i)+\" \"+the_shelf.last(1)+\" \"+the_shelf.last(i+1)+\" \"+the_shelf.value(0);}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="30 25 40 10");
CHECK(shelf.numbers[1]==25);
CHECK(keeper.correct);
}

TEST_CASE("the instruction for a method with one number that returns a reference is used for just those with one object")
{
// Without it every call still works, only slower, so nothing but the bytecode tells. The functions of the methods of another object are only
// compiled here, as a call by that instruction would crash.
struct Shelf{
int numbers[2]={10,20};
int& at(int index)
{
return numbers[index];
}
};
struct Keeper{
int& first(Shelf* shelf,int index)
{
return shelf->numbers[index];
}
int& last(int index,Shelf* shelf)
{
return shelf->numbers[index];
}
};
static Shelf shelf;
shelf={};
Keeper keeper;
ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
check(engine->RegisterObjectType("shelf",0,asOBJ_REF|asOBJ_NOCOUNT),"shelf");
check(engine->RegisterGlobalProperty("shelf the_shelf",&shelf),"the_shelf");
check(engine->RegisterObjectMethod("shelf","int& at(int)",asMETHOD(Shelf,at),asCALL_THISCALL),"at");
check(engine->RegisterObjectMethod("shelf","int& first(int)",asMETHOD(Keeper,first),asCALL_THISCALL_OBJFIRST,&keeper),"first");
check(engine->RegisterObjectMethod("shelf","int& last(int)",asMETHOD(Keeper,last),asCALL_THISCALL_OBJLAST,&keeper),"last");
REQUIRE(fixture.run("int call_at(){return the_shelf.at(1);}\nint call_first(){return the_shelf.first(1);}\nint call_last(){return the_shelf.last(1);}","int call_at()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==20);
// How often a function of the script has the instruction for such a method, and the one for any native function.
const auto calls=[&](const char* declaration){
asIScriptFunction* const function=engine->GetModule("test")->GetFunctionByDecl(declaration);
REQUIRE(function!=nullptr);
std::pair<int,int> found{0,0};
asUINT length=0;
const asDWORD* const code=function->GetByteCode(&length);
for(asUINT at=0;at<length;){
const asBYTE instruction=*reinterpret_cast<const asBYTE*>(code+at);
found.first+=instruction==asBC_Thiscall1;
found.second+=instruction==asBC_CALLSYS;
at+=static_cast<asUINT>(asBCTypeSize[asBCInfo[instruction].type]);
}
return found;
};
CHECK(calls("int call_at()")==std::pair{1,0});
CHECK(calls("int call_first()")==std::pair{0,1});
CHECK(calls("int call_last()")==std::pair{0,1});
}

namespace {
// What a method with one number got: its object, and the number. It returns a reference to the number, or throws it if it is 13.
const void* numbered_object=nullptr;
std::int64_t numbered=0;
std::int64_t& receive_number(const void* object,std::int64_t number)
{
numbered_object=object;
numbered=number;
if(number==13)throw number;
return numbered;
}
struct Lid{
std::int64_t lid=0;
std::int64_t& member(int number)
{
return receive_number(this,number);
}
};
struct Base{
std::int64_t base=0;
};
struct SecondBase{
std::int64_t second=0;
std::int64_t& inherited(int number)
{
return receive_number(this,number);
}
};
struct Box:Base,SecondBase{
Lid lid;
Lid* other=&lid;
std::int64_t& plain(int number)
{
return receive_number(this,number);
}
std::int64_t& plain_unsigned(unsigned number)
{
return receive_number(this,number);
}
virtual std::int64_t& overridden(int)
{
return receive_number(nullptr,0);
}
virtual ~Box()=default;
};
struct FinalBox final:Box{
std::int64_t& overridden(int number) override
{
return receive_number(this,number);
}
};
}

TEST_CASE("a method with one number that returns a reference receives its object and the number, whatever its convention")
{
// The instruction for such methods calls those that only take these two at once, in either order, and every other one by its convention:
// cmake/patches/angelscript-direct-method.patch.
static FinalBox box;
ScriptFixture fixture;
asIScriptEngine* const engine=fixture.engine;
check(engine->RegisterObjectType("box",0,asOBJ_REF|asOBJ_NOCOUNT),"box");
check(engine->RegisterGlobalProperty("box the_box",static_cast<Box*>(&box)),"the_box");
struct Way{
const char* name;
const char* type;
asSFuncPtr function;
asDWORD convention;
const void* object;
int offset=0;
bool indirect=false;
};
const Box* const object=&box;
const Way ways[]={
{"plain","int",asMETHOD(Box,plain),asCALL_THISCALL,object},
{"plain_unsigned","uint",asMETHOD(Box,plain_unsigned),asCALL_THISCALL,object},
{"first","int",asFUNCTION(+[](Box* self,int number)->std::int64_t&{return receive_number(self,number);}),asCALL_CDECL_OBJFIRST,object},
{"last","int",asFUNCTION(+[](int number,Box* self)->std::int64_t&{return receive_number(self,number);}),asCALL_CDECL_OBJLAST,object},
{"last_unsigned","uint",asFUNCTION(+[](unsigned number,Box* self)->std::int64_t&{return receive_number(self,number);}),asCALL_CDECL_OBJLAST,object},
{"overridden","int",asMETHOD(Box,overridden),asCALL_THISCALL,object},
{"inherited","int",asMETHODPR(Box,inherited,(int),std::int64_t&),asCALL_THISCALL,static_cast<const SecondBase*>(object)},
{"member","int",asMETHOD(Lid,member),asCALL_THISCALL,&box.lid,static_cast<int>(asOFFSET(Box,lid))},
{"other_member","int",asMETHOD(Lid,member),asCALL_THISCALL,&box.lid,static_cast<int>(asOFFSET(Box,other)),true},
{"generic","int",asFUNCTION(+[](asIScriptGeneric* call){call->SetReturnAddress(&receive_number(call->GetObject(),static_cast<int>(call->GetArgDWord(0))));}),asCALL_GENERIC,object}};
for(const Way& way:ways){
const std::string declaration=std::string("int64& ")+way.name+"("+way.type+")";
CAPTURE(declaration);
check(engine->RegisterObjectMethod("box",declaration.c_str(),way.function,way.convention,nullptr,way.offset,way.indirect),declaration);
const bool is_unsigned=std::string_view(way.type)=="uint";
// Every bit of the number arrives, and nothing above it. What is on the stack below the two, a text and another number, stays as it is.
const std::string call=std::string("the_box.")+way.name;
const std::string numbers="string main(){string text=\"kept\";int seven=7;int64 sum="+call+"(1)+10*"+call+"(seven);return text+\" \"+sum+\" \"+"+call+"("+(is_unsigned?"0xffffffff":"-2")+")+\" \"+seven;}";
REQUIRE(fixture.run(numbers.c_str(),"string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()==(is_unsigned?"kept 71 4294967295 7":"kept 71 -2 7"));
CHECK(numbered_object==way.object);
// The value is the reference that the method returned, not a copy.
const std::string assignment="void main(){"+call+"(5)+=100;}";
REQUIRE(fixture.run(assignment.c_str(),"void main()")==asEXECUTION_FINISHED);
CHECK(numbered==105);
// A C++ exception is the script's, and leaves the script able to go on. Without an object nothing is called.
const std::string exception="string main(){string text=\"kept\";try{"+call+"(13);}catch{text+=\", caught\";}return text+\" \"+"+call+"(3);}";
REQUIRE(fixture.run(exception.c_str(),"string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="kept, caught 3");
numbered=0;
const std::string no_object=std::string("void main(){box@ none;none.")+way.name+"(1);}";
CHECK(fixture.run(no_object.c_str(),"void main()")==asEXECUTION_EXCEPTION);
CHECK(numbered==0);
}
}
