// Tests Zodiac's script array<T> (zodiac::ScriptArray registered by register_array, spec 8.2): every method with int,
// double, string and script class elements, initializer lists, the range rules with their exact error texts, that none of
// the add-on's camelCase names is registered, the native fast paths of sort/sort_descending/find/contains/opEquals against
// the script callback path on 1 000 random arrays per element type, callback sorts that fail or change the array,
// join() on array<string>, and garbage collection of handle cycles through arrays (Review Focus 4). The SIMD find of
// primitive elements (array_fast_paths.cpp) is checked in its SSE2 and AVX2 forms at every length up to 200 from every start,
// on NaN and -0 at every path of the search (short ranges, the first unaligned vector, the steps and the tail), on a long byte
// array, on an enum with an 8-bit underlying type, and against the hardware: AVX2 must be found wherever CI says the runner has
// it (ZODIAC_EXPECT_AVX2) and, on Linux, wherever the compiler's own CPU check finds it.
#include "script_fixture.hpp"
#include <core/types/array.hpp>
#include <core/types/string.hpp>
#include <platform/cpu.hpp>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

using zodiac_test::ScriptFixture;

namespace {
// Script helpers every test source starts with: show() writes the elements separated by commas.
constexpr std::string_view prelude=
"class Item{int v;Item(){v=0;}Item(int x){v=x;}int opCmp(const Item&in o) const{return v-o.v;}bool opEquals(const Item&in o) const{return v==o.v;}}\n"
"class Bare{}\n"
"string show(const array<int>&in a){string s;for(int i=0;i<a.length();++i){if(i>0)s+=\",\";s+=a[i];}return s;}\n"
"string show(const array<double>&in a){string s;for(int i=0;i<a.length();++i){if(i>0)s+=\",\";s+=a[i];}return s;}\n"
"string show(const array<string>&in a){string s;for(int i=0;i<a.length();++i){if(i>0)s+=\",\";s+=a[i];}return s;}\n"
"string show(const array<Item>&in a){string s;for(int i=0;i<a.length();++i){if(i>0)s+=\",\";s+=a[i].v;}return s;}\n"
"string show(const array<Item@>&in a){string s;for(int i=0;i<a.length();++i){if(i>0)s+=\",\";if(a[i] is null)s+=\"null\";else s+=a[i].v;}return s;}\n";
// Runs "string main(){<body>}" after the prelude and returns the bytes of the result.
std::string value_of(ScriptFixture& fixture,std::string_view body)
{
const std::string source=std::string(prelude)+"string main(){"+std::string(body)+"}";
INFO(source);
REQUIRE(fixture.run(source.c_str(),"string main()")==asEXECUTION_FINISHED);
return fixture.returned_string();
}
// Runs "void main(){<statements>}" after the prelude, which must raise a script exception, and returns its text.
std::string error_of(ScriptFixture& fixture,std::string_view statements)
{
const std::string source=std::string(prelude)+"void main(){"+std::string(statements)+"}";
INFO(source);
REQUIRE(fixture.run(source.c_str(),"void main()")==asEXECUTION_EXCEPTION);
return fixture.exception_string();
}
// Builds source into the fixture's "test" module; true when it compiles.
bool builds(ScriptFixture& fixture,const std::string& source)
{
asIScriptModule* module=fixture.engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module!=nullptr);
REQUIRE(module->AddScriptSection("test",source.c_str())>=0);
fixture.messages.clear();
return module->Build()>=0;
}
// True when "void main(){<statements>}" after the prelude compiles.
bool compiles(ScriptFixture& fixture,std::string_view statements)
{
return builds(fixture,std::string(prelude)+"void main(){"+std::string(statements)+"}");
}
std::string replaced(std::string text,std::string_view from,std::string_view to)
{
for(std::size_t at=text.find(from);at!=std::string::npos;at=text.find(from,at+to.size()))text.replace(at,from.size(),to);
return text;
}
// One element type for the random comparison: its name, an expression making a random value with many duplicates, and the
// script less/greater comparisons the callback path sorts with.
struct RandomCase{
std::string_view type;
std::string_view make;
std::string_view less;
std::string_view greater;
};
// Compares the native paths with the callback path and plain loops on 1 000 random arrays (fixed seed) of TYPE.
constexpr std::string_view random_source=
"uint seed=20261116;\n"
"uint next(){seed=seed*1103515245+12345;return (seed>>16)&0x7FFF;}\n"
"array<string> words={\"\",\"a\",\"ab\",\"b\",\"\xC5\x9F" "ehir\",\"\xC5\x9E" "ehir\",\"\xC3\xA7" "ay\",\"Zeytin\",\"a long string that lives on the heap!\",\"a long string that lives on the heap?\"};\n"
"TYPE make(){return MAKE;}\n"
"bool same(const array<TYPE>&in a,const array<TYPE>&in b){if(a.length()!=b.length())return false;for(int i=0;i<a.length();++i)if(!(a[i]==b[i]))return false;return true;}\n"
"int linear_find(const array<TYPE>&in a,const TYPE&in v,int start){for(int i=start;i<a.length();++i)if(a[i]==v)return i;return -1;}\n"
"string main(){\n"
"for(int round=0;round<1000;++round){\n"
"array<TYPE> a;int n=int(next()%40);for(int i=0;i<n;++i)a.insert_last(make());\n"
"array<TYPE> b=a;array<TYPE> c=a;\n"
"a.sort();b.sort(function(x,y){return LESS;});\n"
"if(!same(a,b))return \"sort \"+round;\n"
"a.sort_descending();b.sort(function(x,y){return GREATER;});\n"
"if(!same(a,b))return \"sort_descending \"+round;\n"
"TYPE v=make();int start=int(next()%uint(n+1));\n"
"if(c.find(v)!=linear_find(c,v,0))return \"find \"+round;\n"
"if(c.find(v,start)!=linear_find(c,v,start))return \"find from \"+round;\n"
"if(c.contains(v)!=(linear_find(c,v,0)>=0))return \"contains \"+round;\n"
"array<TYPE> d=c;if(n>0&&next()%2==0)d[int(next()%uint(n))]=make();if(next()%5==0)d.insert_last(make());\n"
"if((c==d)!=same(c,d)||!(c==c))return \"equals \"+round;\n"
"}\n"
"return \"ok\";\n"
"}\n";
// ScriptArray::find of T elements (the SSE2 and AVX2 searches of array_fast_paths.cpp) on arrays of every length up to 200 (past a
// first vector, a whole 128-byte AVX2 step and a tail for byte elements, from every start offset) filled with zero: one at every
// position, searched from every start up to 33 (every offset of a 32-byte vector for byte elements), around it and from the end;
// the first of two ones; no one; and zero from every start. search is how: Search::find is ScriptArray::find (the search this CPU
// runs), sse2 and avx2 array_detail::find_primitive with that code. Returns how many finds were wrong.
enum class Search{find,sse2,avx2};
template<class T>
int wrong_finds(asITypeInfo* type,T zero,T one,Search search)
{
int wrong=0;
for(int length=0;length<=200;++length){
zodiac::ScriptArray* values=zodiac::ScriptArray::create(type,length,&zero);
REQUIRE(values!=nullptr);
const std::byte* data=length>0?static_cast<const std::byte*>(values->at(0)):nullptr;
auto set=[values](int index,T value){std::memcpy(values->at(index),&value,sizeof value);};
auto find=[&](const T& value,int start){
if(search==Search::find)return values->find(&value,start);
return zodiac::array_detail::find_primitive(values->kind(),data,static_cast<std::uint32_t>(start),static_cast<std::uint32_t>(length),&value,search==Search::avx2);
};
for(int at=0;at<length;++at){
set(at,one);
for(int start=0;start<=length;++start){
if(start>33&&(start<at-1||start>at+1)&&start!=length)continue;
if(find(one,start)!=(start<=at?at:-1))++wrong;
}
if(at+1<length){
set(length-1,one);
if(find(one,0)!=at||find(one,at+1)!=length-1)++wrong;
set(length-1,zero);
}
set(at,zero);
}
if(find(one,0)!=-1)++wrong;
for(int start=0;start<length;++start){
if(find(zero,start)!=start)++wrong;
}
values->release();
}
return wrong;
}
// find of value from start in values, as search says (see wrong_finds).
template<class T>
int find_with(zodiac::ScriptArray* values,const T& value,int start,Search search)
{
if(search==Search::find)return values->find(&value,start);
const std::byte* data=values->length()>0?static_cast<const std::byte*>(values->at(0)):nullptr;
return zodiac::array_detail::find_primitive(values->kind(),data,static_cast<std::uint32_t>(start),static_cast<std::uint32_t>(values->length()),&value,search==Search::avx2);
}
// Floating-point elements on arrays of every length up to 80 (short ranges searched element by element, the first unaligned
// vector, whole SSE2 and AVX2 steps and the tail vector): 1 everywhere but a zero (+0, then -0) at every position, with a NaN just
// before it. From starts 0, 1 and the zero's own: +0 and -0 both find the zero (from past it, nothing), and NaN finds nothing,
// also in an array of NaN only. Returns how many finds were wrong.
template<class T>
int wrong_float_finds(asITypeInfo* type,Search search)
{
const T one=1;
const T nan=std::numeric_limits<T>::quiet_NaN();
const T plus_zero=0;
const T minus_zero=-plus_zero;
int wrong=0;
for(int length=1;length<=80;++length){
zodiac::ScriptArray* values=zodiac::ScriptArray::create(type,length,&one);
REQUIRE(values!=nullptr);
auto set=[values](int index,T value){std::memcpy(values->at(index),&value,sizeof value);};
for(int at=0;at<length;++at){
for(const T zero:{plus_zero,minus_zero}){
set(at,zero);
if(at>0)set(at-1,nan);
for(const int start:{0,1,at}){
if(start>length)continue;
const int expected=start<=at?at:-1;
if(find_with(values,plus_zero,start,search)!=expected)++wrong;
if(find_with(values,minus_zero,start,search)!=expected)++wrong;
if(find_with(values,nan,start,search)!=-1)++wrong;
}
}
set(at,one);
if(at>0)set(at-1,one);
}
for(int at=0;at<length;++at)set(at,nan);
if(find_with(values,nan,0,search)!=-1)++wrong;
values->release();
}
return wrong;
}
// A 600-byte array (four whole 128-byte AVX2 steps and more past any alignment): a 1 at every position among zeros, found from
// the start, from itself, and not from past it. Returns how many finds were wrong.
int wrong_long_byte_finds(asITypeInfo* type,Search search)
{
constexpr int length=600;
const std::uint8_t zero=0;
const std::uint8_t one=1;
zodiac::ScriptArray* values=zodiac::ScriptArray::create(type,length,&zero);
REQUIRE(values!=nullptr);
int wrong=0;
for(int at=0;at<length;++at){
*static_cast<std::uint8_t*>(values->at(at))=one;
if(find_with(values,one,0,search)!=at||find_with(values,one,at,search)!=at||find_with(values,one,at+1,search)!=-1)++wrong;
*static_cast<std::uint8_t*>(values->at(at))=zero;
}
values->release();
return wrong;
}
int g_destroyed=0;
void node_destroyed()
{
++g_destroyed;
}
}

TEST_CASE("array is Zodiac's array with style-C names only")
{
ScriptFixture fixture;
asITypeInfo* type=fixture.engine->GetTypeInfoByName("array");
REQUIRE(type!=nullptr);
CHECK((type->GetFlags()&(asOBJ_REF|asOBJ_GC|asOBJ_TEMPLATE))==(asOBJ_REF|asOBJ_GC|asOBJ_TEMPLATE));
std::set<std::string> names;
for(asUINT index=0;index<type->GetMethodCount();++index){
const std::string name=type->GetMethodByIndex(index)->GetName();
if(!name.starts_with("op"))names.insert(name);
}
const std::set<std::string> expected{"length","empty","resize","reserve","clear","insert_at","insert_last","remove_at","remove_last","remove_range","find","find_by_ref","contains","sort","sort_descending","reverse","slice","join","random_choice"};
CHECK(names==expected);
CHECK(compiles(fixture,"array<int> a;a.insert_last(1);int[] b={1};"));
CHECK_FALSE(compiles(fixture,"array<int> a;a.insertLast(1);"));
CHECK_FALSE(compiles(fixture,"array<int> a;a.sortAsc();"));
CHECK_FALSE(compiles(fixture,"array<int> a;a.isEmpty();"));
CHECK_FALSE(compiles(fixture,"array<int> a;a.removeAt(0);"));
}

TEST_CASE("int elements")
{
ScriptFixture fixture;
CHECK(value_of(fixture,"array<int> a={5,3,8};a.insert_last(1);a.insert_at(0,9);a.insert_at(5,7);return show(a)+\"|\"+a.length()+a[0]+a.empty();")=="9,5,3,8,1,7|69false");
CHECK(value_of(fixture,"array<int> a={1,2,3,4,5,6};a.remove_at(0);a.remove_last();a.remove_range(1,2);return show(a);")=="2,5");
CHECK(value_of(fixture,"array<int> a={1,2,3,4};a.remove_range(1);array<int> b={1,2,3};b.remove_range(1,100);array<int> c={1,2};c.remove_range(2,5);c.remove_range(0,0);return show(a)+\"|\"+show(b)+\"|\"+show(c);")=="1|1|1,2");
CHECK(value_of(fixture,"array<int> a={1,2};a.resize(4);string s=show(a);a.resize(1);a.reserve(100);return s+\"|\"+show(a)+\"|\"+a.length();")=="1,2,0,0|1|1");
CHECK(value_of(fixture,"array<int> a={1,2};a.clear();string s=a.empty()+\"\"+a.length();a.insert_last(3);return s+show(a);")=="true03");
CHECK(value_of(fixture,"array<int> a={4,2,4,1};return a.find(4)+\",\"+a.find(4,1)+\",\"+a.find(9)+\",\"+a.find(4,4)+\",\"+a.contains(1)+\",\"+a.contains(7);")=="0,2,-1,-1,true,false");
CHECK(value_of(fixture,"array<int> a={3,-1,2,2};a.sort();string s=show(a);a.sort_descending();s+=\"|\"+show(a);a.sort(function(x,y){return x<y;});s+=\"|\"+show(a);a.reverse();return s+\"|\"+show(a);")=="-1,2,2,3|3,2,2,-1|-1,2,2,3|3,2,2,-1");
CHECK(value_of(fixture,"array<int> a={1,2,3,4};return show(a.slice(1,2))+\"|\"+show(a.slice(2))+\"|\"+show(a.slice(1,100))+\"|\"+show(a.slice(4))+\"|\"+show(a.slice(0,0));")=="2,3|3,4|2,3,4||");
CHECK(value_of(fixture,"array<int> a={1,2};array<int> b;b=a;b[0]=5;array<int> c={1,2};return (a==c)+\",\"+(a==b)+\",\"+(a!=b)+\",\"+show(a)+\",\"+show(b);")=="true,false,true,1,2,5,2");
CHECK(value_of(fixture,"array<int> a={1,4};array<int> b={2,3};a.insert_at(1,b);a.insert_at(2,a);return show(a);")=="1,2,1,2,3,4,3,4");
CHECK(value_of(fixture,"array<int> a={1,2,3};int s=0;int k=0;foreach(int v,int i:a){s+=v;k+=i;}return s+\",\"+k;")=="6,3");
CHECK(value_of(fixture,"array<int> a(3);array<int> b(2,7);int[] c={8};array<int> e;return show(a)+\"|\"+show(b)+\"|\"+show(c)+\"|\"+e.length();")=="0,0,0|7,7|8|0");
CHECK(value_of(fixture,"array<int> a;for(int i=0;i<1000;++i)a.insert_last(i);a.insert_last(a[0]);int s=0;for(int i=0;i<a.length();++i)s+=a[i];return \"\"+a.length()+\",\"+s;")=="1001,499500");
CHECK(value_of(fixture,"array<int8> a={-3,5,-128,127};a.sort();array<uint64> b={18446744073709551615,0,5};b.sort();return a[0]+\",\"+a[3]+\",\"+b[0]+\",\"+b[2];")=="-128,127,0,18446744073709551615");
CHECK(value_of(fixture,"array<bool> a={true,false,true,false};a.sort();string s=a[0]+\",\"+a[3];a.sort_descending();return s+\",\"+a[0]+\",\"+a.find(false);")=="false,true,true,2");
}

TEST_CASE("enum elements compare by their value")
{
ScriptFixture fixture;
REQUIRE(fixture.run("enum Color{red=3,green=1,blue=2} string main(){array<Color> a={red,green,blue};a.sort();return a[0]+\",\"+a[2]+\",\"+a.find(blue)+\",\"+(a==array<Color>={green,blue,red});}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="1,3,1,true");
}

TEST_CASE("double elements")
{
ScriptFixture fixture;
CHECK(value_of(fixture,"array<double> a={2.5,-1,0.125};a.insert_last(4);a.insert_at(1,1.5);return show(a);")=="2.5,1.5,-1,0.125,4");
CHECK(value_of(fixture,"array<double> a={2.5,-1,0.125,2.5};a.sort();string s=show(a);a.sort_descending();return s+\"|\"+show(a)+\"|\"+a.find(2.5)+a.find(3)+a.contains(-1);")=="-1,0.125,2.5,2.5|2.5,2.5,0.125,-1|0-1true");
CHECK(value_of(fixture,"array<double> a={1,2,3};a.resize(5);a.remove_at(0);a.remove_range(2,1);return show(a)+\"|\"+show(a.slice(1));")=="2,3,0|3,0");
CHECK(value_of(fixture,"array<double> a={0.5,1};array<double> b={0.5,1};array<double> c={0.5};return (a==b)+\",\"+(a==c)+\",\"+a.length();")=="true,false,2");
CHECK(value_of(fixture,"array<float> a={2.5f,-0.5f};a.sort();return a[0]+\",\"+a[1]+\",\"+a.find(2.5f);")=="-0.5,2.5,1");
}

TEST_CASE("string elements: find and equality at every compared length")
{
// native_find and native_equals compare strings of up to 16 bytes with two overlapping 2-, 4- or 8-byte loads and longer
// ones in 16-byte blocks: every length from 0 to 40 bytes, with the mismatch at each position, a longer and a shorter neighbour.
ScriptFixture fixture;
CHECK(value_of(fixture,R"(string base="abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJ";int bad=0;
for(int n=0;n<=40;++n){
string s=base.left(n);
array<string> a;
for(int k=0;k<n;++k)a.insert_last(s.left(k)+"#"+s.substr(k+1));
a.insert_last(s+"#");
if(n>0)a.insert_last(s.left(n-1));
if(a.find(s)!=-1)++bad;
a.insert_last(s);
if(a.find(s)!=a.length()-1)++bad;
if(a.find(s,a.length()-1)!=a.length()-1)++bad;
array<string> b=a;
if(!(a==b))++bad;
for(int k=0;k<n;++k){array<string> c=a;c[c.length()-1]=s.left(k)+"#"+s.substr(k+1);if(a==c)++bad;}
array<string> longer=a;longer[longer.length()-1]=s+"#";if(a==longer)++bad;
}
return ""+bad;)")=="0");
// The same lengths with every element, and the text looked for, in a heap block, where a shorter text assigned to a long one stays: one
// element per length, between those one shorter and one longer, and inline elements of the same length that differ in the last, first or middle byte.
CHECK(value_of(fixture,R"(string base="abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJ";int bad=0;
array<string> heap(41);
for(int n=0;n<=40;++n){heap[n]=base+base;heap[n]=base.left(n);}
string wanted=base+base;
for(int n=0;n<=40;++n){
wanted=base.left(n);
if(heap.find(wanted)!=n||heap.find(base.left(n))!=n||heap.find(wanted,n)!=n||heap.find(wanted,n+1)!=-1)++bad;
if(n==0)continue;
array<string> mixed;
mixed.insert_last(base.left(n-1)+"#");mixed.insert_last("#"+base.substr(1,n-1));mixed.insert_last(base.left(n/2)+"#"+base.substr(n/2+1,n-n/2-1));
if(mixed.find(wanted)!=-1)++bad;
mixed.insert_last(base.left(n));
if(mixed.find(wanted)!=3||mixed.find(wanted,3)!=3)++bad;
}
return ""+bad;)")=="0");
// Strings that differ only in the high bit of one byte (a raw 0xC3 byte against "C", 0x43) are different elements: 1, 2 and 9 bytes long.
CHECK(value_of(fixture,"array<string> a={\"\xC3\",\"x\xC3\",\"abcdefgh\xC3\"};array<string> b={\"C\",\"xC\",\"abcdefghC\"};array<string> c={\"\xC3\",\"x\xC3\",\"abcdefgh\xC3\"};"
"return a.find(\"C\")+\",\"+a.find(\"xC\")+\",\"+a.find(\"abcdefghC\")+\",\"+(a==b)+\",\"+(a==c)+\",\"+b.find(\"abcdefgh\xC3\")+\",\"+a.find(\"abcdefgh\xC3\");")=="-1,-1,-1,false,true,-1,2");
}

TEST_CASE("string elements")
{
ScriptFixture fixture;
CHECK(value_of(fixture,"array<string> a={\"\xC5\x9F" "ehir\",\"araba\",\"\xC3\xA7" "ay\",\"Zeytin\"};a.sort();string s=show(a);a.sort_descending();return s+\"|\"+show(a);")=="Zeytin,araba,\xC3\xA7" "ay,\xC5\x9F" "ehir|\xC5\x9F" "ehir,\xC3\xA7" "ay,araba,Zeytin");
CHECK(value_of(fixture,"array<string> a={\"a\",\"b\"};a.insert_last(\"a string long enough to live on the heap\");a.insert_at(0,\"\xC4\xB0\");a.remove_at(1);return show(a)+\"|\"+a.find(\"b\")+a.find(\"z\")+a.contains(\"a string long enough to live on the heap\");")=="\xC4\xB0,b,a string long enough to live on the heap|1-1true");
CHECK(value_of(fixture,"array<string> a={\"x\",\"y\"};array<string> b=a;b[0]+=\"!\";a.resize(3);return show(a)+\"|\"+show(b)+\"|\"+(a[2]==\"\")+(a==b);")=="x,y,|x!,y|truefalse");
CHECK(value_of(fixture,"array<string> a={\"a\",\"b\",\"c\"};array<string> b={\"a\",\"b\",\"c\"};return (a==b)+\",\"+show(a.slice(1,1))+\",\"+a.join(\"-\")+\",\"+join(a,\"+\");")=="true,b,a-b-c,a+b+c");
CHECK(value_of(fixture,"array<string> a=\"a,b\".split(\",\");a.insert_last(\"c\");a.sort_descending();return a.join(\"\")+a.length();")=="cba3");
CHECK(value_of(fixture,"array<string> a;array<string> b={\"\xC5\x9F\"};return a.join(\",\")+\"|\"+b.join(\",\");")=="|\xC5\x9F");
CHECK(value_of(fixture,"array<string> a={\"b\",\"a\"};a.sort(function(x,y){return x.length()>y.length()||(x.length()==y.length()&&x<y);});return show(a);")=="a,b");
}

TEST_CASE("join is only usable on array<string>")
{
ScriptFixture fixture;
CHECK(compiles(fixture,"array<string> a;a.join(\",\");"));
CHECK_FALSE(compiles(fixture,"array<int> a;a.join(\",\");"));
CHECK(error_of(fixture,"array<int> a={1};a.join(0);")=="join needs an array of strings");
}

TEST_CASE("script class elements")
{
ScriptFixture fixture;
CHECK(value_of(fixture,"array<Item> a(2);a.insert_last(Item(5));a.insert_at(0,Item(3));return show(a)+\"|\"+a.find(Item(5))+a.find(Item(7))+a.contains(Item(3));")=="3,0,0,5|3-1true");
CHECK(value_of(fixture,"array<Item> a={Item(4),Item(1),Item(3)};a.sort();string s=show(a);a.sort_descending();s+=\"|\"+show(a);a.sort(function(x,y){return x.v<y.v;});return s+\"|\"+show(a);")=="1,3,4|4,3,1|1,3,4");
CHECK(value_of(fixture,"Item x(3);array<Item> a={x};x.v=9;array<Item@> h={x};x.v=10;return show(a)+\"|\"+show(h);")=="3|10");
CHECK(value_of(fixture,"array<Item> a={Item(1),Item(2)};array<Item> b;b=a;b[0].v=7;array<Item> c={Item(1),Item(2)};return show(a)+\"|\"+show(b)+\"|\"+(a==c)+(a==b)+\"|\"+show(a.slice(1));")=="1,2|7,2|truefalse|2");
CHECK(value_of(fixture,"Item x(2);Item y(2);array<Item@> h={x,null,y};return \"\"+h.find_by_ref(y)+h.find_by_ref(x)+h.find(y)+h.find(null)+h.find_by_ref(y,3);")=="2001-1");
CHECK(value_of(fixture,"array<Item@> h={Item(2),null,Item(1)};h.sort();string s=show(h);h.sort_descending();return s+\"|\"+show(h);")=="null,1,2|2,1,null");
CHECK(value_of(fixture,"array<Item@> h={Item(2),Item(1)};h.reverse();h.remove_last();h.resize(3);return show(h);")=="1,null,null");
CHECK(error_of(fixture,"array<Bare> b(1);b.sort();")=="type \"Bare\" has no opCmp method");
CHECK(error_of(fixture,"array<Bare> b(1);b.find(Bare());")=="type \"Bare\" has no opEquals or opCmp method");
}

TEST_CASE("initializer lists")
{
ScriptFixture fixture;
CHECK(value_of(fixture,"array<array<int>> n={{1},{2,3},{}};return n.length()+\":\"+show(n[1])+\":\"+n[2].length();")=="3:2,3:0");
CHECK(value_of(fixture,"array<string> s={};array<string> t={\"\xC5\x9F\",\"\"};return s.length()+\",\"+t.length()+\",\"+t[0];")=="0,2,\xC5\x9F");
CHECK(value_of(fixture,"array<Item@> h={Item(1),null};array<Item> v={Item(2)};return show(h)+\"|\"+show(v);")=="1,null|2");
}

TEST_CASE("range errors use the exact texts")
{
ScriptFixture fixture;
CHECK(error_of(fixture,"array<int> a={1};a[1];")=="index out of range");
CHECK(error_of(fixture,"array<int> a={1};a[-1];")=="index out of range");
CHECK(error_of(fixture,"array<string> a;a[0];")=="index out of range");
CHECK(error_of(fixture,"array<int> a={1};a.insert_at(2,0);")=="index out of range");
CHECK(error_of(fixture,"array<int> a={1};a.insert_at(-1,0);")=="index out of range");
CHECK(error_of(fixture,"array<int> a={1};array<int> b={2};a.insert_at(3,b);")=="index out of range");
CHECK(error_of(fixture,"array<int> a={1};a.remove_at(1);")=="index out of range");
CHECK(error_of(fixture,"array<int> a;a.remove_last();")=="index out of range");
CHECK(error_of(fixture,"array<int> a={1};a.remove_range(2,1);")=="index out of range");
CHECK(error_of(fixture,"array<int> a={1};a.remove_range(-1,1);")=="index out of range");
CHECK(error_of(fixture,"array<int> a={1};a.remove_range(0,-2);")=="negative count");
CHECK(error_of(fixture,"array<int> a={1};a.slice(2);")=="index out of range");
CHECK(error_of(fixture,"array<int> a={1};a.slice(0,-2);")=="negative count");
CHECK(error_of(fixture,"array<int> a={1};a.find(1,2);")=="index out of range");
CHECK(error_of(fixture,"array<int> a={1};a.find(1,-1);")=="index out of range");
CHECK(error_of(fixture,"array<Item@> a;Item x;a.find_by_ref(x,1);")=="index out of range");
CHECK(error_of(fixture,"array<int> a;a.resize(-1);")=="negative count");
CHECK(error_of(fixture,"array<int> a;a.reserve(-1);")=="negative count");
CHECK(error_of(fixture,"array<int> a(-1);")=="negative count");
CHECK(error_of(fixture,"array<string> a(-1,\"x\");")=="negative count");
}

TEST_CASE("native fast paths match the callback path on random arrays")
{
const RandomCase cases[]={
{"bool","next()%2==0","!x&&y","x&&!y"},
{"int8","int8(int(next()%21)-10)","x<y","x>y"},
{"int16","int16(int(next()%2001)-1000)","x<y","x>y"},
{"int","int(next()%201)-100","x<y","x>y"},
{"int64","int64(next())*int64(next()%7)-int64(50000)","x<y","x>y"},
{"uint8","uint8(next()%30)","x<y","x>y"},
{"uint16","uint16(next()%3000)","x<y","x>y"},
{"uint","next()%100","x<y","x>y"},
{"uint64","uint64(next()%50)*uint64(4294967296)+uint64(next()%3)","x<y","x>y"},
{"float","float(int(next()%41)-20)/4.0f","x<y","x>y"},
{"double","double(int(next()%41)-20)/8.0","x<y","x>y"},
{"string","words[next()%uint(words.length())]","x<y","x>y"},
};
for(const RandomCase& item:cases){
INFO(item.type);
ScriptFixture fixture;
std::string source=replaced(std::string(random_source),"TYPE",item.type);
source=replaced(source,"MAKE",item.make);
source=replaced(source,"LESS",item.less);
source=replaced(source,"GREATER",item.greater);
REQUIRE(fixture.run(source.c_str(),"string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="ok");
}
}

TEST_CASE("callback sorts leave the array unchanged when the compare fails or changes it")
{
ScriptFixture fixture;
CHECK(value_of(fixture,"array<int> a={3,1,2};string e;try{a.sort(function(x,y){throw(\"boom\");return x<y;});}catch{e=exception_info();}return show(a)+\"|\"+e;")=="3,1,2|boom");
REQUIRE(fixture.run("class Bad{int v;Bad(int x){v=x;}int opCmp(const Bad&in o) const{throw(\"no order\");return 0;}} string main(){array<Bad@> a={Bad(2),Bad(1)};string e;try{a.sort();}catch{e=exception_info();}return a[0].v+e;}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="2no order");
REQUIRE(fixture.run("array<string> g={\"c\",\"a\",\"b\"}; string main(){string e;try{g.sort(function(x,y){g.remove_last();return x<y;});}catch{e=exception_info();}return g.length()+g[0]+g[1]+g[2]+e;}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="3cabthe array changed while it was sorted");
REQUIRE(fixture.run("array<int> g={3,1,2}; string main(){string e;try{g.sort(function(x,y){g.insert_last(0);return x<y;});}catch{e=exception_info();}return g[0]+e;}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="3the array changed while it was sorted");
REQUIRE(fixture.run("class Node{int v;Node(int x){v=x;}} array<Node@> g={Node(3),Node(1),Node(2)}; string main(){g.sort(function(x,y){@g[0]=Node(9);return x.v<y.v;});string s;for(int i=0;i<g.length();++i)s+=g[i].v;return s;}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="123");
}

TEST_CASE("enums with an unsigned underlying type sort and compare unsigned")
{
ScriptFixture fixture;
constexpr const char* source=
"enum Small:uint8{big=200,tiny=1}\n"
"enum Wide:uint32{huge=3000000000,little=5}\n"
"bool main(){\n"
"array<Small> a={big,tiny,big,tiny};array<Small> b=a;a.sort();b.sort(function(x,y){return x<y;});\n"
"array<Small> e=a;e.sort_descending();\n"
"array<Wide> c={huge,little,huge};array<Wide> d=c;c.sort();d.sort(function(x,y){return x<y;});\n"
"return big>tiny&&huge>little&&a[0]==tiny&&a[3]==big&&a==b&&e[0]==big&&e[3]==tiny&&c[0]==little&&c[2]==huge&&c==d&&c.find(huge)==1;\n"
"}\n";
REQUIRE(fixture.run(source,"bool main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnByte()!=0);
}

TEST_CASE("a callback cannot destroy elements of an array being sorted or searched")
{
ScriptFixture fixture;
REQUIRE(fixture.run("array<string> g={\"c\",\"a\",\"b\"}; string main(){string e;try{g.sort(function(x,y){g.remove_at(0);return x<y;});}catch{e=exception_info();}return g.length()+g[0]+g[1]+g[2]+\"|\"+e;}","string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="3cab|the array changed while it was sorted");
constexpr const char* source=
"class Val{int v;Val(){v=0;}Val(int x){v=x;}int opCmp(const Val&in o) const{g.clear();return v-o.v;}bool opEquals(const Val&in o) const{g.resize(0);return v==o.v;}}\n"
"array<Val> g={Val(3),Val(1),Val(2)};\n"
"string main(){\n"
"string s;\n"
"try{g.sort();}catch{s+=exception_info();}\n"
"s+=\"|\"+g.length()+g[0].v;\n"
"try{g.sort(function(x,y){g.remove_last();return x.v<y.v;});}catch{s+=\"|\"+exception_info();}\n"
"try{g.sort(function(x,y){g=array<Val>();return x.v<y.v;});}catch{s+=\"|\"+exception_info();}\n"
"try{g.find(Val(1));}catch{s+=\"|\"+exception_info();}\n"
"array<Val> h=g;\n"
"try{bool same=g==h;}catch{s+=\"|\"+exception_info();}\n"
"try{g.contains(Val(2));}catch{s+=\"|\"+exception_info();}\n"
"s+=\"|\"+g.length()+g[0].v+g[1].v+g[2].v;\n"
"g.remove_last();\n"
"return s+\"|\"+g.length();\n"
"}\n";
REQUIRE(fixture.run(source,"string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()=="the array changed while it was sorted|33|the array changed while it was sorted|the array changed while it was sorted|the array changed while it was searched|the array changed while it was searched|the array changed while it was searched|3312|2");
}

TEST_CASE("equality of elements without opEquals or opCmp throws like find")
{
ScriptFixture fixture;
CHECK(error_of(fixture,"array<Bare> a(1);array<Bare> b(1);bool q=a==b;")=="type \"Bare\" has no opEquals or opCmp method");
CHECK(value_of(fixture,"array<Bare> a;array<Bare> b;array<Bare> c(1);return (a==b)+\",\"+(a==c);")=="true,false");
}

TEST_CASE("the template callback rejects element types it cannot create and sets the GC flag per instance")
{
ScriptFixture fixture;
CHECK_FALSE(builds(fixture,"class NoDefault{NoDefault(int x){}} void main(){array<NoDefault> a;}"));
CHECK(builds(fixture,"class NoDefault{NoDefault(int x){}} void main(){array<NoDefault@> a;}"));
CHECK_FALSE(builds(fixture,"void main(){array<void> a;}"));
REQUIRE(builds(fixture,"final class Fin{} class Node{} void main(){array<Fin@> a;array<Node@> b;array<int> c;array<string> d;array<Fin> e;}"));
asIScriptModule* module=fixture.engine->GetModule("test",asGM_ONLY_IF_EXISTS);
REQUIRE(module!=nullptr);
auto collected=[module](const char* declaration){
asITypeInfo* type=module->GetTypeInfoByDecl(declaration);
REQUIRE(type!=nullptr);
return (type->GetFlags()&asOBJ_GC)!=0;
};
CHECK_FALSE(collected("array<int>"));
CHECK_FALSE(collected("array<string>"));
CHECK_FALSE(collected("array<Fin@>"));
CHECK(collected("array<Node@>"));
}

TEST_CASE("an array of arrays is garbage collected in a release as it is when the game runs from source")
{
// An array of arrays was given to the collector in a release whatever it held. It was made before it was known that the inner one cannot be in a ring.
struct Expected{const char* declaration;bool is_collected;};
for(const std::string source:{
"final class fin{string name;}class node{}final class owner{array<array<fin>> rows;}array<array<array<int>>> cubes;array<array<node@>> nodes;array<array<fin>@> handles;array<owner> owners;void main(){array<array<string>> texts;}",
"array<array<array<int>>> cubes;array<array<node@>> nodes;array<array<fin>@> handles;array<owner> owners;void main(){array<array<string>> texts;}final class fin{string name;}class node{}final class owner{array<array<fin>> rows;}"}){
CAPTURE(source);
ScriptFixture compiled;
// An engine of its own, as a release has: array<array<int>> is one type for all modules of an engine.
ScriptFixture loaded;
asIScriptModule* const from_source=compiled.engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(from_source->AddScriptSection("test",source.c_str())>=0);
REQUIRE(from_source->Build()>=0);
zodiac_test::ByteCode saved;
REQUIRE(from_source->SaveByteCode(&saved,true)>=0);
asIScriptModule* const from_bytecode=loaded.engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(from_bytecode->LoadByteCode(&saved)>=0);
for(const Expected& item:{Expected{"array<array<fin>>",false},Expected{"array<fin>",false},Expected{"owner",false},Expected{"array<owner>",false},Expected{"array<array<fin>@>",false},
Expected{"array<array<array<int>>>",false},Expected{"array<array<int>>",false},Expected{"array<array<string>>",false},Expected{"array<node@>",true},Expected{"array<array<node@>>",true}}){
CAPTURE(std::string(item.declaration));
for(asIScriptModule* const module:{from_source,from_bytecode}){
const asITypeInfo* const type=module->GetTypeInfoByDecl(item.declaration);
REQUIRE(type!=nullptr);
CHECK(((type->GetFlags()&asOBJ_GC)!=0)==item.is_collected);
}
}
}
}

TEST_CASE("callback sorts are stable")
{
ScriptFixture fixture;
constexpr const char* source=
"class Pair{int k;int t;Pair(){}Pair(int a,int b){k=a;t=b;}int opCmp(const Pair&in o) const{return k-o.k;}}\n"
"bool ordered(const array<Pair>&in a,bool up){for(int i=1;i<a.length();++i){if(a[i-1].k==a[i].k){if(a[i-1].t>=a[i].t)return false;}else if((a[i-1].k<a[i].k)!=up)return false;}return true;}\n"
"bool main(){\n"
"array<Pair> a;for(int i=0;i<40;++i)a.insert_last(Pair((i*7)%3,i));\n"
"array<Pair> b=a;array<Pair> c=a;\n"
"a.sort();b.sort(function(x,y){return x.k<y.k;});c.sort_descending();\n"
"array<Pair@> h;for(int i=0;i<40;++i)h.insert_last(Pair(i%4,i));h.sort();\n"
"bool handles=true;for(int i=1;i<h.length();++i)if(h[i-1].k==h[i].k&&h[i-1].t>=h[i].t)handles=false;\n"
"return a.length()==40&&ordered(a,true)&&ordered(b,true)&&ordered(c,false)&&handles;\n"
"}\n";
REQUIRE(fixture.run(source,"bool main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnByte()!=0);
}

TEST_CASE("ScriptArray from C++: NaN sorts last, element type and string detection")
{
ScriptFixture fixture;
asITypeInfo* doubles=fixture.engine->GetTypeInfoByDecl("array<double>");
REQUIRE(doubles!=nullptr);
zodiac::ScriptArray* values=zodiac::ScriptArray::create(doubles);
REQUIRE(values!=nullptr);
const double nan=std::numeric_limits<double>::quiet_NaN();
for(double value:{2.0,nan,-1.0,nan,0.5})values->insert_last(&value);
auto element=[values](int index){return *static_cast<const double*>(values->at(index));};
values->sort_ascending();
CHECK(element(0)==-1.0);
CHECK(element(1)==0.5);
CHECK(element(2)==2.0);
CHECK(std::isnan(element(3)));
CHECK(std::isnan(element(4)));
values->sort_descending();
CHECK(element(0)==2.0);
CHECK(element(2)==-1.0);
CHECK(std::isnan(element(4)));
CHECK(values->length()==5);
CHECK(values->element_type_id()==asTYPEID_DOUBLE);
CHECK_FALSE(values->holds_strings());
CHECK(values->at(5)==nullptr);
values->release();
zodiac::ScriptArray* words=zodiac::ScriptArray::create(fixture.engine->GetTypeInfoByDecl("array<string>"),2);
REQUIRE(words!=nullptr);
CHECK(words->holds_strings());
*static_cast<zodiac::String*>(words->at(1))="kanka";
CHECK(static_cast<const zodiac::String*>(words->at(1))->bytes()=="kanka");
CHECK(static_cast<const zodiac::String*>(words->at(0))->empty());
words->release();
}

TEST_CASE("ScriptArray from C++: find of primitive elements at every length, position and start")
{
ScriptFixture fixture;
auto type=[&fixture](const char* declaration){
INFO(declaration);
asITypeInfo* found=fixture.engine->GetTypeInfoByDecl(declaration);
REQUIRE(found!=nullptr);
return found;
};
std::vector<Search> searches{Search::find,Search::sse2};
// The AVX2 code only where this CPU runs it (every CI runner does, which the next test case makes sure of).
if(zodiac::array_detail::find_runs_avx2())searches.push_back(Search::avx2);
for(const Search search:searches){
INFO("search "<<static_cast<int>(search));
CHECK(wrong_finds<bool>(type("array<bool>"),false,true,search)==0);
CHECK(wrong_finds<std::int8_t>(type("array<int8>"),0,-1,search)==0);
CHECK(wrong_finds<std::uint8_t>(type("array<uint8>"),0x7F,0xFF,search)==0);
CHECK(wrong_finds<std::int16_t>(type("array<int16>"),0x0100,0x0000,search)==0);
CHECK(wrong_finds<std::uint16_t>(type("array<uint16>"),0x00FF,0xFFFF,search)==0);
CHECK(wrong_finds<std::int32_t>(type("array<int>"),3,-7,search)==0);
CHECK(wrong_finds<std::uint32_t>(type("array<uint>"),0x00010000u,0u,search)==0);
// 64-bit elements whose halves match the needle's one at a time: SSE2 compares them as two 32-bit halves.
CHECK(wrong_finds<std::int64_t>(type("array<int64>"),std::int64_t{1}<<32,0,search)==0);
CHECK(wrong_finds<std::uint64_t>(type("array<uint64>"),0x00000000FFFFFFFFull,0xFFFFFFFFFFFFFFFFull,search)==0);
CHECK(wrong_finds<float>(type("array<float>"),1.0f,-2.5f,search)==0);
CHECK(wrong_finds<double>(type("array<double>"),1.0,-2.5,search)==0);
}
// Floating point compares as numbers on every path of the search: NaN equals nothing (not even the NaN it is), -0 equals 0 both
// ways. A byte array long enough for several 128-byte AVX2 steps, and an enum of 8-bit underlying type, which searches as uint8.
REQUIRE(fixture.engine->RegisterEnum("SmallEnum","uint8")>=0);
REQUIRE(fixture.engine->RegisterEnumValue("SmallEnum","small_low",0x7F)>=0);
REQUIRE(fixture.engine->RegisterEnumValue("SmallEnum","small_high",0xFF)>=0);
asITypeInfo* small_enums=type("array<SmallEnum>");
for(const Search search:searches){
INFO("search "<<static_cast<int>(search));
CHECK(wrong_float_finds<float>(type("array<float>"),search)==0);
CHECK(wrong_float_finds<double>(type("array<double>"),search)==0);
CHECK(wrong_long_byte_finds(type("array<uint8>"),search)==0);
CHECK(wrong_finds<std::uint8_t>(small_enums,0x7F,0xFF,search)==0);
}
const std::uint8_t low=0x7F;
zodiac::ScriptArray* enums=zodiac::ScriptArray::create(small_enums,1,&low);
REQUIRE(enums!=nullptr);
CHECK(enums->kind()==zodiac::ScriptArray::Kind::uint8);
enums->release();
}

TEST_CASE("find runs its AVX2 search wherever the CPU and the operating system run AVX2")
{
// The array search keeps the shared test's answer (platform/cpu.hpp), which pack/crypto.cpp's dispatches use too.
#if defined(__SSE2__)&&(defined(__x86_64__)||defined(__i386__))
CHECK(zodiac::array_detail::find_runs_avx2()==zodiac::platform::cpu_runs_avx2());
#else
CHECK_FALSE(zodiac::array_detail::find_runs_avx2());
#endif
#if defined(__linux__)&&(defined(__x86_64__)||defined(__i386__))
// An independent check: the compiler runtime's own (libgcc or compiler-rt), which also needs the operating system to save YMM.
__builtin_cpu_init();
CHECK(zodiac::platform::cpu_runs_avx2()==(__builtin_cpu_supports("avx2")!=0));
#endif
// CI sets ZODIAC_EXPECT_AVX2=1 on its x86-64 runners, which all run AVX2: a detection that broke would otherwise turn the AVX2
// search, and its tests above, off without failing anything.
if(const char* expected=std::getenv("ZODIAC_EXPECT_AVX2");expected&&std::string_view(expected)=="1"){
CHECK(zodiac::platform::cpu_runs_avx2());
CHECK(zodiac::array_detail::find_runs_avx2());
}
}

TEST_CASE("arrays made on one thread are freed on another, and a thread ends with a full block cache")
{
ScriptFixture fixture;
asPrepareMultithread();
asITypeInfo* strings=fixture.engine->GetTypeInfoByDecl("array<string>");
asITypeInfo* ints=fixture.engine->GetTypeInfoByDecl("array<int>");
REQUIRE(strings!=nullptr);
REQUIRE(ints!=nullptr);
zodiac::ArrayCache* cache=zodiac::ScriptArray::cache_for(strings);
REQUIRE(cache!=nullptr);
// More arrays than one thread's cache holds (32), so both the cache and the allocator take some of them.
constexpr int count=80;
std::vector<zodiac::ScriptArray*> made(count,nullptr);
std::thread maker([&]{
for(int i=0;i<count;++i){
if(i%2==0){
made[i]=zodiac::ScriptArray::create_strings(strings,2,cache);
if(made[i]){
made[i]->append_string(zodiac::String("kanka"));
made[i]->append_string(zodiac::String(std::string(100,'x')));
}
}else{
made[i]=zodiac::ScriptArray::create(ints,3);
}
}
asThreadCleanup();
});
maker.join();
for(int i=0;i<count;++i){
REQUIRE(made[i]!=nullptr);
CHECK(made[i]->length()==(i%2==0?2:3));
if(i%2==0)CHECK(static_cast<const zodiac::String*>(made[i]->at(1))->byte_length()==100);
}
// Freed here, so they fill this thread's cache (and the rest go to the allocator).
for(zodiac::ScriptArray* array:made)array->release();
// A thread that fills its own cache and ends: its blocks are freed with it, and arrays it freed earlier are reused meanwhile.
// A failed REQUIRE cannot leave a worker thread (it throws), so the thread counts failures and the test requires none after it.
int failed=0;
std::thread filler([&]{
std::vector<zodiac::ScriptArray*> mine;
for(int round=0;round<3;++round){
for(int i=0;i<count;++i)mine.push_back(zodiac::ScriptArray::create(ints,1));
for(zodiac::ScriptArray* array:mine){
if(!array){
++failed;
continue;
}
array->release();
}
mine.clear();
}
asThreadCleanup();
});
filler.join();
REQUIRE(failed==0);
// This thread's cache still hands out usable arrays.
for(int i=0;i<count;++i){
zodiac::ScriptArray* array=zodiac::ScriptArray::create_strings(strings,1,cache);
REQUIRE(array!=nullptr);
CHECK(array->append_string(zodiac::String("x")));
CHECK(array->length()==1);
array->release();
}
}

TEST_CASE("handle cycles through arrays are collected and the engine shuts down cleanly")
{
constexpr const char* source=
"class Node{array<Node@> links;~Node(){node_destroyed();}}\n"
"class Owner{array<Owner@>@ list;~Owner(){node_destroyed();}}\n"
"int main(){\n"
"int made=0;\n"
"for(int i=0;i<50;++i){Node a;Node b;a.links.insert_last(b);b.links.insert_last(a);a.links.insert_last(a);made+=2;}\n"
"array<Owner@> list;for(int i=0;i<50;++i){Owner o;@o.list=@list;list.insert_last(o);++made;}\n"
"return made;\n"
"}\n";
g_destroyed=0;
{
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void node_destroyed()",asFUNCTION(node_destroyed),asCALL_CDECL)>=0);
REQUIRE(fixture.run(source,"int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==150);
fixture.release_context();
CHECK(g_destroyed==0);
REQUIRE(fixture.engine->GarbageCollect(asGC_FULL_CYCLE)>=0);
CHECK(g_destroyed==150);
asUINT live=1;
fixture.engine->GetGCStatistics(&live);
CHECK(live==0);
}
CHECK(g_destroyed==150);
g_destroyed=0;
{
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void node_destroyed()",asFUNCTION(node_destroyed),asCALL_CDECL)>=0);
REQUIRE(fixture.run(source,"int main()")==asEXECUTION_FINISHED);
fixture.release_context();
}
// Left to the engine's shutdown, every node of every cycle is still destroyed.
CHECK(g_destroyed==150);
}

TEST_CASE("script code that a method of an array runs may drop the last handle to the array and to the other one")
{
// The method went on with a destroyed array (AddressSanitizer sees it in CI).
const std::string head=R"(
bool armed=false;
final class thing{string name="a name that does not fit into the string itself";
thing(){drop();}thing(int n){name+=n;}thing(const thing&in o){drop();name=o.name;}~thing(){drop();}
thing& opAssign(const thing&in o){drop();name=o.name;return this;}
int opCmp(const thing&in o) const{drop();return name<o.name?-1:1;}
bool opEquals(const thing&in o) const{drop();return name==o.name;}
}
bool less(const thing&in a,const thing&in b){drop();return a.name<b.name;}
array<thing>@ list;array<thing>@ other;
void drop(){if(armed){armed=false;@list=null;@other=null;}}
string main(){@list=array<thing>={thing(3),thing(1),thing(2)};@other=array<thing>={thing(3),thing(1),thing(4)};thing seven(7);string result;armed=true;
)";
ScriptFixture fixture;
struct Case{std::string code,result;};
for(const Case& item:{
Case{"list.insert_last(seven);",""},
Case{"list.insert_last(list[0]);",""},
Case{"list.insert_at(0,list[2]);",""},
Case{"list.insert_at(1,other);",""},
Case{"list.insert_at(1,list);",""},
Case{"list.sort();",""},
Case{"list.sort_descending();",""},
Case{"list.sort(less);",""},
Case{"result=\"\"+list.find(seven);","-1"},
Case{"result=\"\"+list.contains(seven);","false"},
Case{"result=\"\"+(list==other);","false"},
Case{"list=other;",""},
Case{"list[0]=other[1];",""},
Case{"list.resize(40);",""},
Case{"list.resize(1);",""},
Case{"list.clear();",""},
Case{"list.remove_at(1);",""},
Case{"list.remove_last();",""},
Case{"list.remove_range(0,2);",""},
Case{"array<thing> part=list.slice(1);result=\"\"+part.length()+part[0].name.length();","248"},
Case{"array<thing> copy=list;result=\"\"+copy.length()+copy[2].name.length();","348"},
}){
CAPTURE(item.code);
REQUIRE(fixture.run((head+item.code+"return result+(list is null)+(other is null)+armed;}").c_str(),"string main()")==asEXECUTION_FINISHED);
CHECK(fixture.returned_string()==item.result+"truetruefalse");
}
}

TEST_CASE("the destructors of the elements of a global array find it empty when the game ends")
{
// They got elements that were destroyed already, and destroyed the array again through a handle to it.
struct Case{std::string use;int destroyed;};
for(const Case& item:{
Case{"g_sum+=list.length();",3},
Case{"list.resize(0);list.clear();",3},
Case{"foreach(auto entry:list)g_sum+=entry.name.length();",3},
Case{"array<thing>@ again=list;g_sum+=again.length();@again=null;",3},
// What they add goes as well: twice an object, its copy in the array and one that resize makes.
Case{"if(more>0){--more;list.insert_last(thing());list.resize(list.length()+1);}",9},
}){
CAPTURE(item.use);
g_destroyed=0;
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void node_destroyed()",asFUNCTION(node_destroyed),asCALL_CDECL)>=0);
const std::string source="int g_sum=0;int more=2;final class thing{string name=\"a name that does not fit into the string itself\";~thing(){node_destroyed();"+item.use+"}}\n"
"array<thing> list;void main(){list.resize(3);}";
REQUIRE(fixture.run(source.c_str(),"void main()")==asEXECUTION_FINISHED);
fixture.release_context();
CHECK(g_destroyed==0);
fixture.engine->GetModule("test")->Discard();
CHECK(g_destroyed==item.destroyed);
}
}

TEST_CASE("an array that a destructor of its elements keeps lives on, empty, as long as it is kept")
{
// It was destroyed all the same, and the handle led to freed memory. Global variables go in the order of their
// declaration, so the destructor of one_last sees what is left.
struct Case{std::string declarations,use,body,notes;};
for(const Case& item:{
Case{"array<thing> list;last one_last;array<thing>@ keep;","@keep=list;","list.resize(3);","list 0 list 0 list 0 kept 0 "},
Case{"array<thing@> list;last one_last;array<thing@>@ keep;","@keep=list;","list.resize(3);@list[0]=thing();@list[2]=thing();","list 0 list 0 kept 0 "},
// What a destructor puts into it stays in it while it is kept. When that goes at last, list is null already.
Case{"int more=1;array<thing> list;last one_last;array<thing>@ keep;","@keep=list;if(more>0){--more;list.insert_last(thing());}","list.resize(2);","list 0 list 1 list 1 kept 1 "},
// A dictionary that the collector destroys later.
Case{"array<thing> list;last one_last;array<thing>@ keep;","dictionary both;both[\"copy\"]=list;@both[\"list\"]=list;throw(\"failed\");","list.resize(3);","list 0 list 0 list 0 kept -1 "},
Case{"final class owner{array<thing> list;}owner one;last one_last;array<thing>@ keep;","@keep=one.list;","one.list.resize(2);","list 0 list 0 kept 0 "},
}){
CAPTURE(item.declarations);
CAPTURE(item.use);
static std::string notes;
notes.clear();
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void note(const string&in)",asFUNCTION(+[](const zodiac::String& text){notes.append(text.bytes()).push_back(' ');}),asCALL_CDECL)>=0);
const std::string list=item.declarations.contains("owner")?"one.list":"list";
const std::string source=item.declarations+"final class thing{string name=\"a name that does not fit into the string itself\";~thing(){note(\"list \"+"+list+".length());"+item.use+"}}\n"
"final class last{~last(){note(\"kept \"+(keep is null?-1:keep.length()));@keep=null;}}void main(){"+item.body+"}";
REQUIRE(fixture.run(source.c_str(),"void main()")==asEXECUTION_FINISHED);
fixture.release_context();
CHECK(notes.empty());
fixture.engine->GetModule("test")->Discard();
CHECK(notes==item.notes);
}
}

TEST_CASE("what a destructor puts into a global variable that is declared earlier goes as well when the game ends")
{
// That variable had been cleared before, and nothing cleared it again.
struct Case{std::string source;int destroyed;};
for(const Case& item:{
Case{"final class thing{~thing(){node_destroyed();}}final class owner{thing@ held=thing();~owner(){@keep=held;}}thing@ keep;owner one;void main(){}",1},
// Three, and twice an object and its copy in the array.
Case{"int more=2;final class thing{~thing(){node_destroyed();if(!(list is null)){@keep=list;if(more>0){--more;list.insert_last(thing());}}}}array<thing>@ keep;array<thing> list;void main(){list.resize(3);}",7},
// Each puts one more into it: the variables were cleared twice and no more.
Case{"final class thing{int left;thing(int k){left=k;}~thing(){node_destroyed();if(left>0)@keep=thing(left-1);}}thing@ keep;thing one(20);void main(){}",21},
}){
CAPTURE(item.source);
g_destroyed=0;
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void node_destroyed()",asFUNCTION(node_destroyed),asCALL_CDECL)>=0);
REQUIRE(fixture.run(item.source.c_str(),"void main()")==asEXECUTION_FINISHED);
fixture.release_context();
fixture.engine->GetModule("test")->Discard();
CHECK(g_destroyed==item.destroyed);
}
}

TEST_CASE("the destructors of the elements of a global array that is garbage collected find it gone when the game ends")
{
static std::string notes;
notes.clear();
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void note(const string&in)",asFUNCTION(+[](const zodiac::String& text){notes.append(text.bytes()).push_back(';');}),asCALL_CDECL)>=0);
REQUIRE(fixture.run("class thing{thing@ other;~thing(){try{note(\"\"+list.length());}catch{note(exception_info());}}}array<thing> list;void main(){list.resize(2);}","void main()")==asEXECUTION_FINISHED);
fixture.release_context();
fixture.engine->GetModule("test")->Discard();
fixture.engine->GarbageCollect(asGC_FULL_CYCLE);
CHECK(notes=="Null pointer access;Null pointer access;");
}
