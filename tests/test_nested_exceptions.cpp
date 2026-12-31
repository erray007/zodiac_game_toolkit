// Tests Zodiac's AngelScript patch cmake/patches/angelscript-nested-exception.patch and ScriptCalls' pool path
// (core/types/script_calls.hpp). Before the patch, an exception thrown in a script function a native function calls back on the
// same context (PushState) while the caller sits in a try block had its frame cleaned up twice: its live objects (heap strings,
// script objects) were destroyed twice. Each test throws in such a callback while long heap strings and counted script objects
// are alive, with a try block in the caller, and checks that the caller catches the exception with its text, goes on, and leaves
// no object alive. CI also runs this test under AddressSanitizer (ci.yml), which reports a double destruction or a leak.
// Covered: array sort(less), array find and contains through opEquals, a copy constructor run by dictionary.set and by
// dictionary.clone's phase two, opAssign run by array assignment, a constructor run by array resize, a destructor that throws,
// and dictionary sort. AngelScript's CallScriptObjectMethod (script constructors of value type templates) is not reachable from
// Zodiac's types. Also: an abort and a suspend in a callback run on a pooled context (the caller's context belongs to another
// engine) reach the caller, and the context pool reuses its contexts. And of cmake/patches/angelscript-pending-abort.patch: an abort
// outlasts the nested calls that follow it, giving up a suspended nested call leaves its caller alone, an exception wins over a
// request to suspend made by the same native function, and an array assignment ends at the first exception (test_loop has the rest). And of
// cmake/patches/angelscript-unmade-members.patch: a destructor does not run on an object whose members were not all made. And of
// cmake/patches/angelscript-null-object.patch: the arguments of a registered method called on a null object, and a handle returned by a
// function that raised, are released once, and so is every argument of a variadic function.
#include "script_fixture.hpp"
#include <core/types/array.hpp>
#include <core/types/dictionary.hpp>
#include <core/types/script_calls.hpp>
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using zodiac_test::ScriptFixture;

namespace {
// The thrown text, long enough to live on the heap.
constexpr std::string_view thrown="the callback failed, with a message long enough to live on the heap";
constexpr std::string_view nested_text="An exception occurred in a nested call";
// Script helpers: live counts the Tracked objects alive; fail makes every callback throw; text() is a heap string.
constexpr std::string_view prelude=
"int live=0;bool fail=false;\n"
"const string thrown=\"the callback failed, with a message long enough to live on the heap\";\n"
"class Tracked{string text;Tracked(){++live;text=\"a tracked object holding a text long enough to live on the heap\";}~Tracked(){--live;}}\n"
"string text(const string&in what){return what+\", padded so that the string lives on the heap and not inline\";}\n"
"void throw_if_failing(){string kept=text(\"kept in the throwing frame\");Tracked t;if(fail)throw(thrown);}\n";

void suspend_now()
{
if(asIScriptContext* context=asGetActiveContext())context->Suspend();
}
void abort_now()
{
if(asIScriptContext* context=asGetActiveContext())context->Abort();
}

// Runs "string main(){<body>}" after the prelude and globals, then a full garbage collection, and returns main's result
// followed by "|live=<n>" (the Tracked objects still alive afterwards).
std::string run_rounds(ScriptFixture& fixture,std::string_view body,std::string_view globals={})
{
const std::string source=std::string(prelude)+std::string(globals)+"\nstring main(){"+std::string(body)+"}\nint alive(){return live;}\n";
INFO(source);
REQUIRE(fixture.run(source.c_str(),"string main()")==asEXECUTION_FINISHED);
std::string result=fixture.returned_string();
fixture.release_context();
REQUIRE(fixture.engine->GarbageCollect(asGC_FULL_CYCLE)>=0);
asIScriptFunction* alive=fixture.engine->GetModule("test")->GetFunctionByDecl("int alive()");
REQUIRE(alive!=nullptr);
asIScriptContext* context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(alive)>=0);
REQUIRE(context->Execute()==asEXECUTION_FINISHED);
result+="|live="+std::to_string(static_cast<int>(context->GetReturnDWord()));
context->Release();
return result;
}
// What 20 rounds of a caught text followed by ";" give.
std::string caught(std::string_view text)
{
std::string all;
for(int round=0;round<20;++round)all.append(text).append(";");
return all+"|live=0";
}
// Each round: an outer heap string alive across the try, the operation inside the try, the caught text recorded, and the outer
// string read again afterwards (a destroyed or overwritten string would show).
std::string rounds(std::string_view operation)
{
return "string r;for(int round=0;round<20;++round){string outer=text(\"outer \"+round);try{"+std::string(operation)+"r+=\"not thrown\";}"
"catch{r+=exception_info();}if(outer!=text(\"outer \"+round))r+=\"outer damaged\";r+=\";\";}return r;";
}
// A counted reference type and a value type, with methods of both calling conventions. As its declaration says, a method that is given a
// "counted@" releases it.
struct CountedTypes{
struct Counted{
int references=1;
void member_take(Counted* other){CountedTypes::release(other);}
};
struct Mark{
Mark(){++live_marks;}
Mark(const Mark&){++live_marks;}
Mark& operator=(const Mark&)=default;
~Mark(){--live_marks;}
int number=0;
};
static inline int live_counted=0;
static inline int live_marks=0;
static Counted* make()
{
++live_counted;
return new Counted();
}
static void add_ref(Counted* object)
{
++object->references;
}
static void release(Counted* object)
{
if(object&&--object->references==0){
delete object;
--live_counted;
}
}
// Every generic method: releases the "counted@" it was given, and makes the mark it is to return.
static void generic(asIScriptGeneric* call)
{
const asIScriptFunction* const function=call->GetFunction();
if(function->GetReturnTypeId()==call->GetEngine()->GetTypeIdByDecl("mark"))new(call->GetAddressOfReturnLocation()) Mark();
if(function->GetName()==std::string_view("take"))release(static_cast<Counted*>(call->GetArgObject(0)));
}
static void add(asIScriptEngine* engine)
{
REQUIRE(engine->RegisterObjectType("counted",0,asOBJ_REF)>=0);
REQUIRE(engine->RegisterObjectBehaviour("counted",asBEHAVE_FACTORY,"counted@ f()",asFUNCTION(make),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterObjectBehaviour("counted",asBEHAVE_ADDREF,"void f()",asFUNCTION(add_ref),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("counted",asBEHAVE_RELEASE,"void f()",asFUNCTION(release),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectType("mark",sizeof(Mark),asOBJ_VALUE|asOBJ_APP_CLASS_CDAK|asOBJ_APP_CLASS_ALLINTS)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f()",asFUNCTION(+[](void* place){new(place) Mark();}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_CONSTRUCT,"void f(const mark&in)",asFUNCTION(+[](const Mark& other,void* place){new(place) Mark(other);}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectBehaviour("mark",asBEHAVE_DESTRUCT,"void f()",asFUNCTION(+[](Mark* object){object->~Mark();}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectMethod("mark","mark &opAssign(const mark&in)",asMETHODPR(Mark,operator=,(const Mark&),Mark&),asCALL_THISCALL)>=0);
for(const char* declaration:{"void take(counted@)","void take_auto(counted@+)","void take_many(counted@ ...)","void take_more(counted@,counted@ ...)","void take_marks(counted@,mark ...)","void take_mark(mark)","mark give(counted@)","mark give_many(counted@ ...)","void take_number(int)","void take_text(string,counted@)","void opIndex(counted@)"}){
CAPTURE(std::string(declaration));
REQUIRE(engine->RegisterObjectMethod("counted",declaration,asFUNCTION(generic),asCALL_GENERIC)>=0);
}
REQUIRE(engine->RegisterObjectMethod("counted","void native_take(counted@)",asFUNCTION(+[](Counted*,Counted* other){release(other);}),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("counted","void native_take_auto(counted@+)",asFUNCTION(+[](Counted*,Counted*){}),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("counted","void native_take_mark(mark)",asFUNCTION(+[](Mark,Counted*){}),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(engine->RegisterObjectMethod("counted","mark native_give(counted@)",asFUNCTION(+[](Counted*,Counted* other){release(other);return Mark();}),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("counted","int native_number(int)",asFUNCTION(+[](Counted*,int number){return number;}),asCALL_CDECL_OBJFIRST)>=0);
REQUIRE(engine->RegisterObjectMethod("counted","void member_take(counted@)",asMETHOD(Counted,member_take),asCALL_THISCALL)>=0);
}
};
}

TEST_CASE("an exception in array sort's callback is caught by the caller's try block and cleaned up once")
{
ScriptFixture fixture;
CHECK(run_rounds(fixture,"fail=true;"+rounds("array<string> a={text(\"d\"),text(\"a\"),text(\"c\"),text(\"b\")};a.sort(function(x,y){string mine=x+y;Tracked t;throw_if_failing();return x<y;});"))
==caught(thrown));
}

TEST_CASE("an exception in opEquals during array find and contains is caught by the caller and cleaned up once")
{
ScriptFixture fixture;
constexpr std::string_view globals="class Key{string name;Key(){name=text(\"key\");}bool opEquals(const Key&in other)const{string mine=text(name);Tracked t;throw_if_failing();return name==other.name;}}\n";
CHECK(run_rounds(fixture,"fail=true;"+rounds("array<Key> keys(3);Key probe;probe.name=\"other\";int at=keys.find(probe);"),globals)==caught(thrown));
CHECK(run_rounds(fixture,"fail=true;"+rounds("array<Key> keys(3);Key probe;probe.name=\"other\";bool found=keys.contains(probe);"),globals)==caught(thrown));
}

TEST_CASE("a copy constructor that throws in dictionary.set and in clone's phase two is caught by the caller and cleaned up once")
{
ScriptFixture fixture;
constexpr std::string_view globals="class Fragile{string s;Fragile(){s=text(\"fragile\");}Fragile(const Fragile&in o){string mine=text(o.s);Tracked t;throw_if_failing();s=o.s;}}\n";
CHECK(run_rounds(fixture,"Fragile f;fail=true;"+rounds("dictionary d;d.set(\"f\",f);"),globals)==caught(nested_text));
CHECK(run_rounds(fixture,"Fragile f;dictionary d;d.set(\"f\",f);d.set(\"nested\",dictionary());fail=true;"+rounds("dictionary@ c=d.clone();"),globals)==caught(nested_text));
}

TEST_CASE("an opAssign that throws in array assignment and a constructor that throws in array resize are caught and cleaned up once")
{
ScriptFixture fixture;
constexpr std::string_view assignable="class Assignable{string s;Assignable(){s=text(\"assignable\");}Assignable& opAssign(const Assignable&in o){string mine=text(o.s);Tracked t;throw_if_failing();s=o.s;return this;}}\n";
CHECK(run_rounds(fixture,"array<Assignable> source(2);fail=true;"+rounds("array<Assignable> target(2);target=source;"),assignable)==caught(nested_text));
constexpr std::string_view fussy="class Fussy{string s;Fussy(){string mine=text(\"fussy\");Tracked t;throw_if_failing();s=mine;}}\n";
CHECK(run_rounds(fixture,"fail=true;"+rounds("array<Fussy> a;a.resize(3);"),fussy)==caught(nested_text));
}

TEST_CASE("a destructor that throws inside the caller's try block is ignored and cleaned up once")
{
ScriptFixture fixture;
// AngelScript ignores exceptions in destructors: the caller goes on as if nothing was thrown.
constexpr std::string_view grumpy="class Grumpy{string s;Grumpy(){s=text(\"grumpy\");}~Grumpy(){string mine=text(s);Tracked t;throw_if_failing();}}\n";
CHECK(run_rounds(fixture,"fail=true;"+rounds("{Grumpy g;}Grumpy@ h=Grumpy();@h=null;"),grumpy)
==[]{std::string all;for(int round=0;round<20;++round)all+="not thrown;";return all+"|live=0";}());
}

TEST_CASE("a class's destructor does not run on an object whose members were not all made")
{
// Tests cmake/patches/angelscript-unmade-members.patch: the destructor would use the members a constructor's exception left out. One
// whose members were all made still runs, and a member that is a null handle is no such member.
const char* classes=
"string noted;\n"
"class thrower{thrower(){if(fail)throw(thrown);}}\n"
"class base{string kept=text(\"base\");~base(){noted+=\"base \"+kept.length()+\" \";}}\n"
"class late:base{thrower first;string second=text(\"late\");~late(){noted+=\"late \"+second+\" \";}}\n"
"class ring{ring@ me;thrower first;string second=text(\"ring\");~ring(){noted+=\"ring \"+second+\" \";}}\n"
"final class plain{}\n"
"class whole{plain@ none;string text=\"whole\";whole(){throw(thrown);}~whole(){noted+=text+\" \";}}\n";
ScriptFixture fixture;
CHECK(run_rounds(fixture,"string caught;fail=true;try{late a;}catch{caught+=\"1\";}try{array<late> many(3);}catch{caught+=\"2\";}fail=false;try{whole a;}catch{caught+=\"3\";}\n"
"fail=true;try{ring a;}catch{caught+=\"4\";}return caught;",classes)=="1234|live=0");
CHECK(run_rounds(fixture,"noted=\"\";fail=true;try{late a;}catch{}noted+=\"| \";try{whole a;}catch{}noted+=\"| \";fail=false;{late b;}return noted;",classes)==
"| whole | late late, padded so that the string lives on the heap and not inline base 64 |live=0");
// An object that has its own members, but not all it inherits: a member without a value in its declaration is made before the base class's
// part, whose constructor fails here. The destructors note that they run before they use what is missing.
const char* heirs=
"string noted;\n"
"class thrower{thrower(){if(fail)throw(thrown);}}\n"
"class shaky{thrower first;string kept=text(\"kept\");}\n"
"class heir:shaky{string own;~heir(){noted+=\"heir \";noted+=own+kept.length()+\" \";}}\n"
"class grandchild:heir{~grandchild(){noted+=\"grandchild \";noted+=kept.length()+\" \";}}\n";
CHECK(run_rounds(fixture,"noted=\"\";fail=true;try{heir a;}catch{}try{grandchild a;}catch{}noted+=\"| \";fail=false;{grandchild b;}return noted;",heirs)==
"| grandchild 64 heir 64 |live=0");
// The garbage collector looks into a dictionary_value for the references it holds, also in an object that only itself keeps.
const char* knots=
"string noted;\n"
"class knot{knot@ me;int tied=tie();dictionary_value any=wanted();\n"
"int tie(){@me=this;return 1;}string wanted(){if(fail)throw(thrown);return text(\"any\");}~knot(){noted+=\"knot \"+string(any).length()+\" \";}}\n";
CHECK(run_rounds(fixture,"noted=\"\";fail=true;for(int i=0;i<3;++i){try{knot a;}catch{noted+=\"caught \";}}return noted;",knots)=="caught caught caught |live=0");
}

TEST_CASE("the arguments of a registered method called on a null object are cleaned up once")
{
// Tests cmake/patches/angelscript-null-object.patch, for both calling conventions the kit uses. Script classes, function handles and
// arguments that raise themselves were right before; they are here because the same cleaning up does them.
struct Case{
const char* globals;
const char* call;
};
for(const Case& one:{
Case{"","none.take(kept);"},
Case{"","none.take_auto(kept);"},
Case{"","none.take_many();"},
Case{"","none.take_many(kept,null,kept);"},
Case{"","none.take_more(kept,kept,kept);"},
Case{"","none.take_marks(kept,mark(),mark(),mark());"},
Case{"","none.take_mark(mark());"},
Case{"","mark m=none.give(kept);"},
Case{"","mark m=none.give_many(kept,kept);"},
Case{"","none[kept];"},
Case{"","none.take_number(1);none.take_text(text(\"a\"),kept);"},
Case{"","none.native_take(kept);"},
Case{"","none.native_take_auto(kept);"},
Case{"","none.native_take_mark(mark());"},
Case{"","mark m=none.native_give(kept);"},
Case{"","none.native_number(1);"},
Case{"","none.member_take(kept);"},
Case{"","kept.take(kept);none.take(kept);"},
Case{"class A{void f(counted@,mark){}}","A@ a;a.f(kept,mark());"},
Case{"final class A{int x;void f(counted@,mark){x=1;}}","A@ a;a.f(kept,mark());"},
Case{"interface A{void f(counted@,mark);}","A@ a;a.f(kept,mark());"},
Case{"funcdef void F(counted@,mark);","F@ f;f(kept,mark());"},
Case{"class A{counted@ c;}","A@ a;kept.take_auto(a.c);"},
Case{"void f(counted@,const counted &in,mark){}","f(kept,none,mark());"},
}){
CAPTURE(std::string(one.call));
CountedTypes::live_marks=0;
CountedTypes::live_counted=0;
{
ScriptFixture fixture;
CountedTypes::add(fixture.engine);
const std::string globals=std::string(one.globals)+"\nstring text(const string&in what){return what+\", padded so that the string lives on the heap and not inline\";}\ncounted global;\n";
const std::string body="counted@ kept=global;counted@ none;";
REQUIRE(fixture.run((globals+"int main(){"+body+"int caught=0;for(int i=0;i<10;++i){string outer=text(\"outer\");try{"+one.call+"}catch{++caught;}if(outer!=text(\"outer\"))return -1;}return caught;}\nvoid once(){"+body+one.call+"}").c_str(),"int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==10);
REQUIRE(fixture.context->Unprepare()>=0);
asIScriptModule* const module=fixture.engine->GetModule("test");
const CountedTypes::Counted* const kept=static_cast<const CountedTypes::Counted*>(module->GetAddressOfGlobalVar(static_cast<asUINT>(module->GetGlobalVarIndexByName("global"))));
CHECK(kept->references==1);
CHECK(CountedTypes::live_marks==0);
REQUIRE(fixture.context->Prepare(module->GetFunctionByDecl("void once()"))>=0);
CHECK(fixture.context->Execute()==asEXECUTION_EXCEPTION);
REQUIRE(fixture.context->Unprepare()>=0);
CHECK(kept->references==1);
CHECK(CountedTypes::live_marks==0);
}
CHECK(CountedTypes::live_counted==0);
}
}

TEST_CASE("a registered method the application calls on a null object cleans up the arguments of Prepare")
{
CountedTypes::live_counted=0;
ScriptFixture fixture;
CountedTypes::add(fixture.engine);
CountedTypes::Counted* const argument=CountedTypes::make();
for(const char* declaration:{"void take(counted@)","void native_take(counted@)"}){
CAPTURE(std::string(declaration));
asIScriptContext* const context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(fixture.engine->GetTypeInfoByName("counted")->GetMethodByDecl(declaration))>=0);
REQUIRE(context->SetArgObject(0,argument)>=0);
CHECK(argument->references==2);
CHECK(context->Execute()==asEXECUTION_EXCEPTION);
CHECK(context->Unprepare()>=0);
context->Release();
CHECK(argument->references==1);
}
CountedTypes::release(argument);
CHECK(CountedTypes::live_counted==0);
}

TEST_CASE("every argument given for a \"...\" is cleaned up once, however many there are")
{
CountedTypes::live_counted=0;
CountedTypes::live_marks=0;
{
ScriptFixture fixture;
CountedTypes::add(fixture.engine);
for(const char* declaration:{"void marks(mark ...)","void more_marks(mark,int,mark ...)","void auto_handles(counted@+ ...)","void numbers(mark,int ...)","void any(mark,const ?&in ...)"}){
CAPTURE(std::string(declaration));
REQUIRE(fixture.engine->RegisterGlobalFunction(declaration,asFUNCTION(CountedTypes::generic),asCALL_GENERIC)>=0);
}
REQUIRE(fixture.engine->RegisterObjectMethod("counted","void marks(mark ...)",asFUNCTION(CountedTypes::generic),asCALL_GENERIC)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void raise_marks(mark ...)",asFUNCTION(+[](asIScriptGeneric*){asGetActiveContext()->SetException("raised");}),asCALL_GENERIC)>=0);
for(const char* call:{"marks();","marks(mark());","marks(mark(),mark(),mark());","more_marks(mark(),1);","more_marks(mark(),1,mark());","more_marks(mark(),1,mark(),mark(),mark());","auto_handles();","auto_handles(kept);","auto_handles(kept,null,kept);",
"numbers(mark());","numbers(mark(),1,2,3);","any(mark());","any(mark(),1,kept,mark());","kept.marks();","kept.marks(mark(),mark());","raise_marks();","raise_marks(mark(),mark());"}){
CAPTURE(std::string(call));
REQUIRE(fixture.run(("counted kept;void main(){for(int i=0;i<10;++i){try{"+std::string(call)+"}catch{}}}").c_str(),"void main()")==asEXECUTION_FINISHED);
CHECK(static_cast<const CountedTypes::Counted*>(fixture.engine->GetModule("test")->GetAddressOfGlobalVar(0))->references==1);
CHECK(CountedTypes::live_marks==0);
}
}
CHECK(CountedTypes::live_counted==0);
}

TEST_CASE("a handle returned by a generic function that raised is released once, caught or not")
{
CountedTypes::live_counted=0;
{
ScriptFixture fixture;
CountedTypes::add(fixture.engine);
REQUIRE(fixture.engine->RegisterFuncdef("void callback()")>=0);
constexpr auto raise=[](asIScriptGeneric*){asGetActiveContext()->SetException("raised");};
static constexpr auto give=[](asIScriptGeneric* call){*static_cast<void**>(call->GetAddressOfReturnLocation())=CountedTypes::make();};
static asIScriptFunction* handler=nullptr;
REQUIRE(fixture.engine->RegisterGlobalFunction("counted@ raised()",asFUNCTION(+[](asIScriptGeneric* call){give(call);asGetActiveContext()->SetException("raised");}),asCALL_GENERIC)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("counted@ threw()",asFUNCTION(+[](asIScriptGeneric* call){give(call);throw 1;}),asCALL_GENERIC)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("counted@ nothing()",asFUNCTION(+raise),asCALL_GENERIC)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("counted@ fine()",asFUNCTION(+give),asCALL_GENERIC)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("counted@+ borrowed(counted@+)",asFUNCTION(+[](asIScriptGeneric* call){*static_cast<void**>(call->GetAddressOfReturnLocation())=call->GetArgObject(0);asGetActiveContext()->SetException("raised");}),asCALL_GENERIC)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("callback@ same(callback@+)",asFUNCTION(+[](asIScriptGeneric* call){
handler=static_cast<asIScriptFunction*>(call->GetArgObject(0));
handler->AddRef();
*static_cast<void**>(call->GetAddressOfReturnLocation())=handler;
asGetActiveContext()->SetException("raised");
}),asCALL_GENERIC)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("counted &reference(counted &inout)",asFUNCTION(+[](asIScriptGeneric* call){call->SetReturnAddress(call->GetArgAddress(0));asGetActiveContext()->SetException("raised");}),asCALL_GENERIC)>=0);
REQUIRE(fixture.run("int main(){int caught=0;counted kept;for(int i=0;i<10;++i){try{raised();}catch{++caught;}try{counted@ c=threw();}catch{++caught;}try{nothing();}catch{++caught;}try{borrowed(kept);}catch{++caught;}try{reference(kept);}catch{++caught;}"
"try{same(function(){});}catch{++caught;}if(fine() is null)return -1;}return caught;}\nvoid a(){raised();}void b(){threw();}void c(){counted k;borrowed(k);}","int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==60);
CHECK(CountedTypes::live_counted==0);
// The module holds the script function, and nobody else does.
REQUIRE(handler!=nullptr);
handler->AddRef();
const int module_references=handler->Release();
REQUIRE(fixture.context->Unprepare()>=0);
handler->AddRef();
CHECK(handler->Release()==module_references);
CHECK(module_references<5);
for(const char* entry:{"void a()","void b()","void c()"}){
CAPTURE(std::string(entry));
REQUIRE(fixture.context->Prepare(fixture.engine->GetModule("test")->GetFunctionByDecl(entry))>=0);
CHECK(fixture.context->Execute()==asEXECUTION_EXCEPTION);
REQUIRE(fixture.context->Unprepare()>=0);
CHECK(CountedTypes::live_counted==0);
}
}
CHECK(CountedTypes::live_counted==0);
}

TEST_CASE("an exception in dictionary sort's comparison is caught by the caller and cleaned up once")
{
ScriptFixture fixture;
CHECK(run_rounds(fixture,"fail=true;"+rounds("dictionary d={{text(\"b\"),1},{text(\"a\"),2},{text(\"c\"),3}};d.sort(function(ak,a,bk,b){string mine=ak+bk;Tracked t;throw_if_failing();return ak<bk;});"))
==caught(thrown));
}

// The patch stops the search for a catching try block at the nested call's marker frame, after the frames above it: a try block
// inside the callback (here around a helper that throws holding heap strings and a tracked object) still catches, the sort
// finishes in order, and the caller's own try block never fires.
TEST_CASE("a try block inside a nested callback still catches its own exception, and the caller's does not fire")
{
ScriptFixture fixture;
const std::string inner_try="string caught_inside=\"\";bool ordered(const string&in x,const string&in y){string mine=x+y;Tracked t;"
"try{throw_if_failing();}catch{caught_inside=exception_info();}return x<y;}\n";
CHECK(run_rounds(fixture,"fail=true;"+rounds("caught_inside=\"\";array<string> a={text(\"d\"),text(\"a\"),text(\"c\"),text(\"b\")};a.sort(ordered);"
"if(caught_inside!=thrown)r+=\"not caught inside \";if(a[0]!=text(\"a\")||a[3]!=text(\"d\"))r+=\"unsorted \";"),inner_try)
==[]{std::string all;for(int round=0;round<20;++round)all+="not thrown;";return all+"|live=0";}());
CHECK(run_rounds(fixture,"fail=true;"+rounds("caught_inside=\"\";dictionary d={{text(\"b\"),1},{text(\"a\"),2},{text(\"c\"),3}};"
"d.sort(function(ak,a,bk,b){return ordered(ak,bk);});if(caught_inside!=thrown)r+=\"not caught inside \";if(d.key_at(0)!=text(\"a\"))r+=\"unsorted \";"),inner_try)
==[]{std::string all;for(int round=0;round<20;++round)all+="not thrown;";return all+"|live=0";}());
}

namespace {
// The array and comparison of a second engine, sorted by a native function of the first: ScriptCalls then runs the comparison
// on a pooled context of the second engine, since the active context belongs to the first.
zodiac::ScriptArray* g_other_array=nullptr;
asIScriptFunction* g_other_less=nullptr;
void sort_elsewhere()
{
g_other_array->sort(g_other_less);
}
}

TEST_CASE("an abort or a suspend in a callback run on a pooled context reaches the caller")
{
ScriptFixture other;
REQUIRE(other.engine->RegisterGlobalFunction("void suspend_now()",asFUNCTION(suspend_now),asCALL_CDECL)>=0);
REQUIRE(other.engine->RegisterGlobalFunction("void abort_now()",asFUNCTION(abort_now),asCALL_CDECL)>=0);
REQUIRE(other.run("int how=0;bool hit=false;int late=0;\n"
"class watch{watch@ me;watch(){@me=this;}~watch(){if(how==3&&!hit){hit=true;abort_now();}}}\n"
"bool less(const int&in a,const int&in b){if(hit)late++;if(how==1)abort_now();if(how==2)suspend_now();if(how==3)watch();return a<b;}\n"
"array<int>@ make(){array<int> a={3,1,2};return a;}\nvoid set_how(int h){how=h;}","array<int>@ make()")==asEXECUTION_FINISHED);
g_other_array=static_cast<zodiac::ScriptArray*>(other.context->GetReturnObject());
REQUIRE(g_other_array!=nullptr);
g_other_array->add_ref();
other.release_context();
asIScriptModule* module=other.engine->GetModule("test");
g_other_less=module->GetFunctionByDecl("bool less(const int&in a,const int&in b)");
REQUIRE(g_other_less!=nullptr);
int* how=static_cast<int*>(module->GetAddressOfGlobalVar(module->GetGlobalVarIndexByName("how")));
REQUIRE(how!=nullptr);
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void sort_elsewhere()",asFUNCTION(sort_elsewhere),asCALL_CDECL)>=0);
const char* source="int after=0;\nvoid main(){sort_elsewhere();after=1;}\nstring caught(){string r;try{sort_elsewhere();r=\"sorted\";}catch{r=exception_info();}return r;}\n";
*how=1;
CHECK(fixture.run(source,"void main()")==asEXECUTION_ABORTED);
*how=2;
REQUIRE(fixture.run(source,"string caught()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="the script function did not finish");
*how=0;
REQUIRE(fixture.run(source,"string caught()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="sorted");
CHECK(*static_cast<const int*>(g_other_array->at(0))==1);
// The second engine's pool made one context for the three calls.
CHECK(zodiac::context_pool_created(other.engine)==1);
// The request comes from the garbage collection behind a comparison: there is no further one.
*how=3;
const auto number=[&](const char* name){return *static_cast<const int*>(module->GetAddressOfGlobalVar(static_cast<asUINT>(module->GetGlobalVarIndexByName(name))));};
int state=asEXECUTION_FINISHED;
for(int i=0;i<50&&state==asEXECUTION_FINISHED;++i)state=fixture.run(source,"void main()");
CHECK(state==asEXECUTION_ABORTED);
CHECK(number("late")==0);
*how=0;
fixture.release_context();
g_other_array->release();
g_other_array=nullptr;
}

TEST_CASE("an abort in one nested call is not lost when the native function goes on with others")
{
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void abort_now()",asFUNCTION(abort_now),asCALL_CDECL)>=0);
// The array destroys five objects, one nested call each: the first one aborts, the others still have to run to their end, through a
// nested call of their own as well.
CHECK(fixture.run("int g_destroyed=0;int g_after=0;\n"
"class Inner{~Inner(){++g_destroyed;}}\n"
"class Aborting{~Aborting(){array<Inner> inner(2);if(++g_destroyed==1)abort_now();inner.resize(0);++g_destroyed;}}\n"
"void drop(array<Aborting@>& all){all.resize(0);g_after=1;}\n"
"void main(){array<Aborting@> all;for(int i=0;i<5;++i)all.insert_last(Aborting());try{drop(all);g_after=2;}catch{g_after=3;}g_after=4;}\n"
,"void main()")==asEXECUTION_ABORTED);
fixture.release_context();
asIScriptModule* module=fixture.engine->GetModule("test");
const auto value=[&](const char* name){return *static_cast<const int*>(module->GetAddressOfGlobalVar(static_cast<asUINT>(module->GetGlobalVarIndexByName(name))));};
CHECK(value("g_after")==0);
// Four each from the last four objects; the first one's own statement, and its two inner objects as its stack was cleaned up.
CHECK(value("g_destroyed")==4*4+1+2);
}

namespace {
// Calls the script function nested() on the caller's context and gives it up when it suspends itself.
void call_and_give_up()
{
asIScriptContext* context=asGetActiveContext();
asIScriptFunction* function=context->GetEngine()->GetModule("test")->GetFunctionByName("nested");
REQUIRE(context->PushState()>=0);
REQUIRE(context->Prepare(function)>=0);
CHECK(context->Execute()==asEXECUTION_SUSPENDED);
CHECK(context->Abort()>=0);
CHECK(context->PopState()>=0);
}
// Calls nested() and goes on whatever became of it.
void call_and_ignore()
{
asIScriptContext* context=asGetActiveContext();
REQUIRE(context->PushState()>=0);
REQUIRE(context->Prepare(context->GetEngine()->GetModule("test")->GetFunctionByName("nested"))>=0);
CHECK(context->Execute()==asEXECUTION_ABORTED);
CHECK(context->PopState()>=0);
}
void abort_and_fail()
{
asGetActiveContext()->Abort();
zodiac::raise_script_exception("failed");
}
asIScriptObject* g_dropped=nullptr;
// Both destroy the object, whose destructor asks to stop, and raise an exception: the native function's own, or nested()'s.
void drop_and_fail()
{
std::exchange(g_dropped,nullptr)->Release();
zodiac::raise_script_exception("failed");
}
void drop_and_call()
{
std::exchange(g_dropped,nullptr)->Release();
asIScriptEngine* engine=asGetActiveContext()->GetEngine();
zodiac::ScriptCalls calls(engine,"unfinished");
CHECK(calls.prepare(engine->GetModule("test")->GetFunctionByName("nested")));
CHECK_FALSE(calls.execute());
}
// A value type whose constructor and a method with one int (the engine calls those by an instruction of their own) both ask to suspend
// and raise an exception.
struct Odd{
int value=0;
int& poke(int)
{
asGetActiveContext()->Suspend();
zodiac::raise_script_exception("poked");
return value;
}
};
int g_odd_destroyed=0;
void construct_odd(int fail,Odd* memory)
{
new(memory) Odd;
if(!fail)return;
asGetActiveContext()->Suspend();
zodiac::raise_script_exception("not made");
}
void copy_odd(const Odd&,Odd* memory)
{
construct_odd(1,memory);
}
void destroy_odd(Odd*)
{
++g_odd_destroyed;
}
}

TEST_CASE("giving up a suspended nested call does not abort its caller")
{
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void suspend_now()",asFUNCTION(suspend_now),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void call_and_give_up()",asFUNCTION(call_and_give_up),asCALL_CDECL)>=0);
CHECK(fixture.run("void nested(){string kept=\"a text long enough to live on the heap, so that a leak shows\";suspend_now();}\n"
"int main(){int n=0;for(int i=0;i<3;++i){call_and_give_up();++n;}return n;}","int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==3);
}

TEST_CASE("a native function may ignore that its nested call was aborted")
{
// The last two end with the returned string complete, and with an exception behind the request.
for(const char* body:{"abort_now();","{owner k;}","owner k;return kept;","abort_and_fail();"}){
CAPTURE(body);
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void abort_now()",asFUNCTION(abort_now),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void abort_and_fail()",asFUNCTION(abort_and_fail),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void call_and_ignore()",asFUNCTION(call_and_ignore),asCALL_CDECL)>=0);
CHECK(fixture.run((std::string("class owner{~owner(){abort_now();}}\nstring nested(){string kept=\"a text long enough to live on the heap, so that a leak shows\";")+body+"return \"\";}\n"
"int main(){int n=0;for(int i=0;i<3;++i){call_and_ignore();++n;}return n;}").c_str(),"int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==3);
}
}

TEST_CASE("an exception a native function raises behind a request to stop does not take its place")
{
// The request ends in a destructor, some behind an exception that ended there too. The object belongs to the caller's engine or to
// another, whose destructor runs on a context of its own.
const std::string classes="class owner{~owner(){abort_now();}}\nclass careless{~careless(){owner k;throw(\"ignored\");}}\n";
for(const char* type:{"owner","careless"}){
for(const char* call:{"drop_and_fail();","drop_and_call();","try{drop_and_fail();}catch{g_after=1;}","try{drop_and_call();}catch{g_after=1;}"}){
for(const bool elsewhere:{false,true}){
CAPTURE(type);
CAPTURE(call);
CAPTURE(elsewhere);
ScriptFixture other;
ScriptFixture fixture;
for(ScriptFixture* one:{&other,&fixture})REQUIRE(one->engine->RegisterGlobalFunction("void abort_now()",asFUNCTION(abort_now),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void drop_and_fail()",asFUNCTION(drop_and_fail),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void drop_and_call()",asFUNCTION(drop_and_call),asCALL_CDECL)>=0);
const std::string make=std::string(type)+"@ make(){return "+type+"();}\n";
ScriptFixture& maker=elsewhere?other:fixture;
REQUIRE(maker.run((classes+make).c_str(),(std::string(type)+"@ make()").c_str())==asEXECUTION_FINISHED);
g_dropped=static_cast<asIScriptObject*>(maker.context->GetReturnObject());
REQUIRE(g_dropped!=nullptr);
g_dropped->AddRef();
maker.release_context();
CHECK(fixture.run((classes+"void nested(){owner k;throw(\"nested\");}\nint g_after=0;\nvoid main(){"+call+"g_after=1;}\n").c_str(),"void main()")==asEXECUTION_ABORTED);
CHECK(g_dropped==nullptr);
asIScriptModule* module=fixture.engine->GetModule("test");
CHECK(*static_cast<const int*>(module->GetAddressOfGlobalVar(static_cast<asUINT>(module->GetGlobalVarIndexByName("g_after"))))==0);
}
}
}
}

TEST_CASE("an exception is not lost to a request to suspend made by the same native constructor or method")
{
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void suspend_now()",asFUNCTION(suspend_now),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterObjectType("odd",sizeof(Odd),asOBJ_VALUE|asOBJ_APP_CLASS_CD)>=0);
REQUIRE(fixture.engine->RegisterObjectBehaviour("odd",asBEHAVE_CONSTRUCT,"void f(int fail)",asFUNCTION(construct_odd),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(fixture.engine->RegisterObjectBehaviour("odd",asBEHAVE_CONSTRUCT,"void f(const odd&in)",asFUNCTION(copy_odd),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(fixture.engine->RegisterObjectBehaviour("odd",asBEHAVE_DESTRUCT,"void f()",asFUNCTION(destroy_odd),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(fixture.engine->RegisterObjectMethod("odd","int& poke(int)",asMETHOD(Odd,poke),asCALL_THISCALL)>=0);
g_odd_destroyed=0;
// In functions of their own: the engine forgets the locals of a function's second try block when an exception is caught there.
int state=fixture.run("string make(){try{odd o(1);return \"made\";}catch{return exception_info();}}\nstring poke(){try{odd o(0);o.poke(1);return \"on\";}catch{return exception_info();}}\n"
// An argument by value is copied to the heap, by another instruction.
"void take(odd o){}\nstring give(){odd made(0);try{take(made);return \"made\";}catch{return exception_info();}}\n"
"string main(){string r=make();r+=\" \"+poke();r+=\" \"+give();return r;}","string main()");
// The request still stands in the catch block.
while(state==asEXECUTION_SUSPENDED)state=fixture.context->Execute();
REQUIRE(state==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="not made poked not made");
// The two that were not made are not destroyed.
CHECK(g_odd_destroyed==2);
}

TEST_CASE("an array assignment stops at the first opAssign that throws")
{
ScriptFixture fixture;
CHECK(run_rounds(fixture,"array<Counted> source(5);array<Counted> target(5);try{target=source;}catch{}return \"\"+assigned;",
"int assigned=0;class Counted{Counted& opAssign(const Counted&in o){Tracked t;++assigned;throw(thrown);return this;}}\n")=="1|live=0");
}

TEST_CASE("the context pool gives contexts back for reuse: sorting in a loop makes at most one context per thread")
{
ScriptFixture fixture;
REQUIRE(fixture.run("dictionary@ make(int n){dictionary@ d=dictionary();for(int i=0;i<n;++i)d.set(\"k\"+((i*7)%n),i);return d;}\n"
"bool less(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){return int64(a)>int64(b);}\n"
"string loop(){string r;for(int i=0;i<200;++i){dictionary d={{\"b\",1},{\"a\",2},{\"c\",3}};d.sort(@less);r=d.key_at(0);}return r;}","string loop()")==asEXECUTION_FINISHED);
// From a script the comparison runs nested on the script's context: no context at all.
CHECK(fixture.returned_string()=="c");
CHECK(zodiac::context_pool_created(fixture.engine)==0);
fixture.release_context();
asIScriptModule* module=fixture.engine->GetModule("test");
asIScriptFunction* make=module->GetFunctionByDecl("dictionary@ make(int)");
asIScriptFunction* less=module->GetFunctionByDecl("bool less(const string &in,const dictionary_value &in,const string &in,const dictionary_value &in)");
REQUIRE((make&&less));
const auto make_dictionary=[&](int n){
asIScriptContext* context=fixture.engine->CreateContext();
REQUIRE(context->Prepare(make)>=0);
REQUIRE(context->SetArgDWord(0,static_cast<asDWORD>(n))>=0);
REQUIRE(context->Execute()==asEXECUTION_FINISHED);
auto* dictionary=static_cast<zodiac::Dictionary*>(context->GetReturnObject());
dictionary->add_ref();
context->Release();
return dictionary;
};
// From C++ (no active context) every sort takes a pooled context: 200 sorts make one.
zodiac::Dictionary* small=make_dictionary(5);
for(int i=0;i<200;++i)small->sort(less);
CHECK(zodiac::context_pool_created(fixture.engine)==1);
// The largest value, 4, is under key 4*7%5.
CHECK(*small->key_at(0)==zodiac::String("k3"));
small->release();
// Two threads sorting at once never share a context: at most one more context each.
asPrepareMultithread();
std::vector<zodiac::Dictionary*> dictionaries{make_dictionary(50),make_dictionary(50)};
std::atomic<int> wrong{0};
std::vector<std::thread> threads;
for(zodiac::Dictionary* dictionary:dictionaries){
threads.emplace_back([dictionary,less,&wrong]{
for(int i=0;i<300;++i){
dictionary->sort(less);
if(dictionary->length()!=50)++wrong;
}
asThreadCleanup();
});
}
for(std::thread& thread:threads)thread.join();
CHECK(wrong.load()==0);
CHECK(zodiac::context_pool_created(fixture.engine)<=3);
for(zodiac::Dictionary* dictionary:dictionaries){
// The largest value, 49, is under key 49*7%50.
CHECK(*dictionary->key_at(0)==zodiac::String("k43"));
dictionary->release();
}
}
