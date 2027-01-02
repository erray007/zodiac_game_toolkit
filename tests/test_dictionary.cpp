// Tests Zodiac's script dictionary (zodiac::Dictionary registered by register_dictionary, spec 8.3): the style-C API only,
// set/get/exists/remove with every kind of value, insertion order of keys() after removals and re-inserts, the d["k"] value
// proxy and its conversions, dictionary literals, 100 000 keys, the serialize() text format and its round trip (Turkish keys,
// values with newlines and quotes, nested dictionaries and arrays), malformed input that leaves the dictionary untouched, the
// "cannot serialize" errors, script callbacks that change the dictionary while it releases or copies values, and garbage
// collection of handle cycles through dictionaries (Review Focus 4).
#include "script_fixture.hpp"
#include <core/types/dictionary.hpp>
#include <core/types/string.hpp>
#include <algorithm>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

using zodiac_test::ScriptFixture;

namespace zodiac {
// Reads a dictionary's index (declared a friend by Dictionary): how far its keys sit from their home slots.
struct DictionaryTestAccess {
struct Displacement {
std::uint32_t largest=0;
std::uint64_t total=0;
};
static Displacement displacement(const Dictionary& dictionary)
{
Displacement result;
if(!dictionary.index_)return result;
for(std::uint32_t at=0;at<=dictionary.mask_;++at){
const Dictionary::Slot& slot=dictionary.index_[at];
if(!slot.entry)continue;
const std::uint32_t distance=(at-dictionary.home(slot.hash))&dictionary.mask_;
result.largest=std::max(result.largest,distance);
result.total+=distance;
}
return result;
}
static std::uint32_t index_size(const Dictionary& dictionary)
{
return dictionary.index_?dictionary.mask_+1:0;
}
static std::uint32_t used_slots(const Dictionary& dictionary)
{
std::uint32_t used=0;
for(std::uint32_t at=0;at<index_size(dictionary);++at)used+=dictionary.index_[at].entry!=0;
return used;
}
static constexpr std::size_t slot_bytes()
{
return sizeof(Dictionary::Slot);
}
static std::uint64_t generation(const Dictionary& dictionary)
{
return dictionary.generation_;
}
};
}

namespace {
// Script helpers every test source starts with: show() writes the keys in order separated by commas.
constexpr std::string_view prelude=
"class Item{int v;Item(){v=0;}Item(int x){v=x;}}\n"
"string show(const dictionary&in d){array<string>@ k=d.keys();string s;for(int i=0;i<k.length();++i){if(i>0)s+=\",\";s+=k[i];}return s;}\n";
// Runs "string main(){<body>}" after the prelude and returns the bytes of the result.
std::string value_of(ScriptFixture& fixture,std::string_view body,std::string_view globals={})
{
const std::string source=std::string(prelude)+std::string(globals)+"\nstring main(){"+std::string(body)+"}";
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
// True when "void main(){<statements>}" after the prelude compiles.
bool compiles(ScriptFixture& fixture,std::string_view statements)
{
asIScriptModule* module=fixture.engine->GetModule("test",asGM_ALWAYS_CREATE);
REQUIRE(module!=nullptr);
const std::string source=std::string(prelude)+"void main(){"+std::string(statements)+"}";
REQUIRE(module->AddScriptSection("test",source.c_str())>=0);
fixture.messages.clear();
return module->Build()>=0;
}

// Texts deserialize() must refuse, served to scripts by sample(i).
std::vector<std::string> malformed_samples()
{
const std::string header="zodiac-dictionary 1\n";
std::vector<std::string> samples={
"",
"\n",
"zodiac-dictionary 2\n",
"zodiac-dictionary 1 \n",
"zodiac-dictionary\n",
header+"\n",
header+"int64 \"a\"\n",
header+"int64 \"a\" \n",
header+"int64 \"a\" 12x\n",
header+"int64 \"a\" +5\n",
header+"int64 \"a\" -\n",
header+"int64 \"a\" 99999999999999999999\n",
header+"int64 \"a\" 1 \n",
header+"int64  \"a\" 1\n",
header+"int64 a 1\n",
header+"int64 \"a 1\n",
header+"double \"a\" 1.5e\n",
header+"double \"a\" .\n",
header+"double \"a\" infinity\n",
header+"bool \"a\" yes\n",
header+"bool \"a\" True\n",
header+"string \"a\" \"unterminated\n",
header+"string \"a\" \"bad \\q escape\"\n",
header+"string \"a\" \"short \\x4\"\n",
header+"string \"a\" \"raw\ttab\"\n",
header+"string \"a\" \"x\"y\n",
header+"string \"a\" x\n",
header+"none \"a\" 1\n",
header+"float \"a\" 1\n",
header+"Int64 \"a\" 1\n",
header+"int64 \"a\" 1\nint64 \"a\" 2\n",
header+"dictionary \"a\" 2\nint64 \"x\" 1\n",
header+"dictionary \"a\" -1\n",
header+"dictionary \"a\" 2\nint64 \"x\" 1\nint64 \"x\" 2\n",
header+"dictionary \"a\" nul\n",
header+"array<int8> \"a\" 1\n300\n",
header+"array<uint8> \"a\" 1\n-1\n",
header+"array<int8> \"a\" 1\n-129\n",
header+"array<int16> \"a\" 1\n32768\n",
header+"array<int> \"a\" 1\n2147483648\n",
header+"array<uint16> \"a\" 1\n65536\n",
header+"array<uint> \"a\" 1\n4294967296\n",
header+"array<uint64> \"a\" 1\n18446744073709551616\n",
header+"array<float> \"a\" 1\n3.4028236e+38\n",
header+"array<float> \"a\" 1\n-1e39\n",
header+"array<int> \"a\" 2\n1\n",
header+"array<int> \"a\" 1\n1\nint64 \"b\" 2 x\n",
header+"array<Item> \"a\" 0\n",
header+"array<array<int>> \"a\" 0\n",
header+"array<string> \"a\" 1\nx\n",
header+"array<dictionary@> \"a\" 1\n1\nbool \"x\" maybe\n",
header+"array<dictionary> \"a\" 1\nnull\n",
header+"array<bool> \"a\" 1000000000\ntrue\n",
header+"int64 \"ok\" 1\nbroken\n",
};
// Nesting deeper than the format allows.
std::string deep=header;
for(int level=0;level<200;++level)deep+="dictionary \"a\" 1\n";
deep+="none \"z\"\n";
samples.push_back(deep);
return samples;
}
const std::vector<std::string>& samples()
{
static const std::vector<std::string> all=malformed_samples();
return all;
}
zodiac::String sample(int index)
{
return zodiac::String(samples().at(static_cast<std::size_t>(index)));
}
int sample_count()
{
return static_cast<int>(samples().size());
}

int g_destroyed=0;
void node_destroyed()
{
++g_destroyed;
}
}

TEST_CASE("dictionary is Zodiac's dictionary with style-C names only")
{
ScriptFixture fixture;
CHECK(compiles(fixture,"dictionary d;d.set(\"a\",1);int64 i;d.get(\"a\",i);bool e=d.exists(\"a\");bool r=d.remove(\"a\");array<string>@ k=d.keys();int n=d.length();bool m=d.empty();d.clear();string s=d.serialize();bool ok=d.deserialize(s);dictionary_value v=d[\"a\"];dictionary c=d;c=d;"
"bool b1=d.move_by(\"a\",1);bool b2=d.move(\"a\",0);int p=d.index_of(\"a\");string q=d.key_at(0);"));
for(std::string_view call:{"getKeys()","isEmpty()","getSize()","delete(\"a\")","deleteAll()","size()","erase(\"a\")"}){
CAPTURE(call);
CHECK_FALSE(compiles(fixture,"dictionary d;d."+std::string(call)+";"));
}
CHECK_FALSE(compiles(fixture,"dictionaryValue v;"));
asITypeInfo* type=fixture.engine->GetTypeInfoByName("dictionary");
REQUIRE(type!=nullptr);
CHECK((type->GetFlags()&asOBJ_GC)!=0);
}

TEST_CASE("set, get, exists and remove with every kind of value")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d;d.set(\"i\",42);d.set(\"f\",1.5);d.set(\"b\",true);d.set(\"s\",\"\xC5\x9F" "ehir\");Item it(7);d.set(\"obj\",it);d.set(\"h\",@it);\n"
"int64 i;double f;bool b;string s;Item o;Item@ h;\n"
"bool all=d.get(\"i\",i)&&d.get(\"f\",f)&&d.get(\"b\",b)&&d.get(\"s\",s)&&d.get(\"obj\",o)&&d.get(\"h\",@h);\n"
"it.v=8;Item o2;d.get(\"obj\",o2);\n"
"string r=all+\",\"+i+\",\"+f+\",\"+b+\",\"+s+\",\"+o.v+\",\"+o2.v+\",\"+h.v+\",\"+(h is it);\n"
"int64 missing=5;r+=\"|\"+d.get(\"nope\",missing)+\",\"+missing;\n"
"string wrong=\"x\";r+=\",\"+d.get(\"i\",wrong)+\",\"+wrong;\n"
"Item@ none;r+=\",\"+d.get(\"i\",@none)+\",\"+(none is null);\n"
"r+=\"|\"+d.exists(\"s\")+\",\"+d.remove(\"s\")+\",\"+d.exists(\"s\")+\",\"+d.remove(\"s\")+\",\"+d.length()+\",\"+d.empty();\n"
"d.clear();r+=\",\"+d.length()+\",\"+d.empty()+\",\"+d.exists(\"i\");\n"
"return r;")
=="true,42,1.5,true,\xC5\x9F" "ehir,7,7,8,true|false,0,false,,false,true|true,true,false,false,5,false,0,true,false");
// Numbers convert to every numeric type and bool; integers are kept as int64, so large values survive.
CHECK(value_of(fixture,
"dictionary d;d.set(\"i\",42);d.set(\"f\",-2.75);d.set(\"b\",true);d.set(\"big\",int64(9007199254740993));d.set(\"u\",uint64(18446744073709551615));\n"
"int small;double wide;int trunc;bool nonzero;int8 wrapped;float narrow;uint64 u;int64 big;int from_bool;\n"
"d.get(\"i\",small);d.get(\"i\",wide);d.get(\"f\",trunc);d.get(\"i\",nonzero);d.set(\"w\",300);d.get(\"w\",wrapped);d.get(\"f\",narrow);d.get(\"u\",u);d.get(\"big\",big);d.get(\"b\",from_bool);\n"
"return small+\",\"+wide+\",\"+trunc+\",\"+nonzero+\",\"+wrapped+\",\"+narrow+\",\"+u+\",\"+big+\",\"+from_bool;")
=="42,42,-2,true,44,-2.75,18446744073709551615,9007199254740993,1");
// A setting replaces the value in place. (A failed get() writes the out value's default.)
CHECK(value_of(fixture,"dictionary d;d.set(\"k\",\"text\");d.set(\"k\",5);int64 v;string s=\"kept\";return d.get(\"k\",v)+\",\"+v+\",\"+d.get(\"k\",s)+\",\"+s.length()+\",\"+d.length();")=="true,5,false,0,1");
}

namespace {
// Scripts for the test below. AngelScript hands an &out argument over as a temporary of its type and copies it to the target
// after the call; a primitive temporary is not initialised, so a get that wrote nothing would hand over what the slot held.
// Before every read that finds nothing, dirty_stack() leaves non-zero values in the stack, and a successful read of the same
// type leaves one in the temporary slot the next statement reuses.
constexpr std::string_view default_scripts=R"(
enum shade{shade_none,shade_dark,shade_light}
enum Tiny:int8{tiny_none,tiny_max=127}
enum Huge:int64{huge_none,huge_max=9000000000000000000}
class Other{int v;Other(){v=1;}}
class Box{int64 i=5;double f=2.5;bool b=true;int8 small=7;shade s=shade_light;}
int64 dirty_stack(int64 seed)
{
int64 a=seed*3,b=seed*5,c=seed*7,d=seed*11,e=seed*13,f=seed*17,g=seed*19,h=seed*23;
double x=seed*1.5,y=seed*2.5,z=seed*3.5,w=seed*4.5;
bool p=true,q=true,r=true;
int8 s=int8(seed);uint16 t=uint16(seed);float u=float(seed)+0.5;
return a+b+c+d+e+f+g+h+int64(x+y+z+w)+(p&&q&&r?1:0)+s+t+int64(u);
}
string missing_defaults()
{
dictionary d;d.set("i",42);d.set("s","text");Item it(9);d.set("obj",it);d.set("h",@it);
Item keep(3);
int64 i=5;double f=2.5;bool b=true;int n=5;int8 i8=7;uint16 u16=9;uint u32=11;uint64 u64=13;float fl=1.5;shade e=shade_light;string s="x";Item@ h=keep;Item o(4);
int64 pi;double pf;bool pb;int pn;int8 pi8;uint16 pu16;uint pu32;uint64 pu64;float pfl;shade pe;string ps;Item@ ph;Item po;
dirty_stack(99);d.get("i",pi);
string r=d.get("nope",i)+":"+i+",";
dirty_stack(98);d.get("i",pf);
r+=d.get("nope",f)+":"+f+",";
dirty_stack(97);d.get("i",pb);
r+=d.get("nope",b)+":"+b+",";
dirty_stack(96);d.get("i",pn);
r+=d.get("nope",n)+":"+n+",";
dirty_stack(95);d.get("i",pi8);
r+=d.get("nope",i8)+":"+i8+",";
dirty_stack(94);d.get("i",pu16);
r+=d.get("nope",u16)+":"+u16+",";
dirty_stack(93);d.get("i",pu32);
r+=d.get("nope",u32)+":"+u32+",";
dirty_stack(92);d.get("i",pu64);
r+=d.get("nope",u64)+":"+u64+",";
dirty_stack(91);d.get("i",pfl);
r+=d.get("nope",fl)+":"+fl+",";
dirty_stack(90);d.get("i",pe);
r+=d.get("nope",e)+":"+int(e)+",";
dirty_stack(89);d.get("s",ps);
r+=d.get("nope",s)+":"+s.length()+",";
dirty_stack(88);d.get("h",@ph);
r+=d.get("nope",@h)+":"+(h is null)+",";
dirty_stack(87);d.get("obj",po);
r+=d.get("nope",o)+":"+o.v+",";
// Enums of the smallest and the largest underlying size; the int64 slot is primed with all bits set, so a 4-byte write shows.
d.set("ones",int64(-1));Tiny t8=tiny_max;Huge h64=huge_max;Tiny pt8;Huge ph64;
dirty_stack(86);d.get("i",pt8);
r+=d.get("nope",t8)+":"+int(t8)+",";
dirty_stack(85);d.get("ones",ph64);
r+=d.get("nope",h64)+":"+int64(h64);
return r;
}
string wrong_type_defaults()
{
dictionary d;d.set("i",42);d.set("s","text");Item it(9);d.set("obj",it);d.set("h",@it);Other other;d.set("other",@other);
Item keep(3);
int64 i=5;double f=2.5;bool b=true;int n=5;shade e=shade_light;string s="x";Item@ h=keep;Item@ h2=keep;Item o(4);
int64 pi;double pf;bool pb;int pn;shade pe;string ps;Item@ ph;Item po;
dirty_stack(99);d.get("i",pi);
string r=d.get("s",i)+":"+i+",";
dirty_stack(98);d.get("i",pf);
r+=d.get("s",f)+":"+f+",";
dirty_stack(97);d.get("i",pb);
r+=d.get("obj",b)+":"+b+",";
dirty_stack(96);d.get("i",pn);
r+=d.get("h",n)+":"+n+",";
dirty_stack(95);d.get("i",pe);
r+=d.get("s",e)+":"+int(e)+",";
dirty_stack(94);d.get("s",ps);
r+=d.get("i",s)+":"+s.length()+",";
dirty_stack(93);d.get("h",@ph);
r+=d.get("i",@h)+":"+(h is null)+",";
dirty_stack(92);d.get("h",@ph);
r+=d.get("other",@h2)+":"+(h2 is null)+",";
dirty_stack(91);d.get("obj",po);
r+=d.get("s",o)+":"+o.v+",";
d.set("ones",int64(-1));Tiny t8=tiny_max;Huge h64=huge_max;Tiny pt8;Huge ph64;
dirty_stack(90);d.get("i",pt8);
r+=d.get("s",t8)+":"+int(t8)+",";
dirty_stack(89);d.get("ones",ph64);
r+=d.get("obj",h64)+":"+int64(h64);
return r;
}
string target_defaults()
{
dictionary d;d.set("s","text");d.set("i",42);
Box x;array<int64> list={5,6};array<double> numbers={2.5};int64 pi;double pf;
dirty_stack(99);
d.get("i",pi);d.get("nope",x.i);d.get("i",pf);d.get("nope",x.f);d.get("s",x.b);d.get("nope",x.small);d.get("s",x.s);
dirty_stack(98);
d.get("i",pi);d.get("nope",list[1]);d.get("i",pf);d.get("s",numbers[0]);
return x.i+","+x.f+","+x.b+","+x.small+","+int(x.s)+"|"+list[0]+","+list[1]+","+numbers[0];
}
string proxy_and_neighbour_defaults()
{
dictionary d;d.set("i",42);d.set("s","text");d.set("e",shade_dark);Item it(9);d.set("h",@it);
dirty_stack(99);
Item@ ph=cast<Item>(d["h"]);
Item@ h=cast<Item>(d["i"]);
dirty_stack(98);
shade pe=shade(d["e"]);
shade e=shade(d["s"]);
string next="x",previous="y";
dirty_stack(97);
bool a=d.key_after("h",next);bool p=d.key_before("i",previous);
return (h is null)+","+int(e)+"|"+a+":"+next.length()+","+p+":"+previous.length();
}
string found_values()
{
dictionary d;d.set("i",42);d.set("f",-2.75);d.set("b",true);d.set("s",")" "\xC5\x9F" R"(ehir");Item it(9);d.set("obj",it);d.set("h",@it);d.set("e",shade_dark);
int64 i=5;double f=2.5;bool b=false;int n=5;shade e=shade_light;string s="x";Item@ h=null;Item o(4);
dirty_stack(99);
bool all=d.get("i",i)&&d.get("f",f)&&d.get("b",b)&&d.get("i",n)&&d.get("e",e)&&d.get("s",s)&&d.get("h",@h)&&d.get("obj",o);
return all+","+i+","+f+","+b+","+n+","+int(e)+","+s+","+(h is it)+","+o.v;
}
string pod_defaults()
{
dictionary d;d.set("i",42);pod_pair p;p.a=7;p.b=9;d.set("pp",p);
pod_pair q;q.a=3;q.b=4;pod_pair r;r.a=5;r.b=6;pod_pair w;w.a=8;w.b=8;
dirty_stack(99);
bool found=d.get("pp",q);
bool missing=d.get("nope",r);
dirty_stack(98);
d.get("pp",q);
bool wrong=d.get("i",w);
return found+":"+q.a+","+q.b+"|"+missing+":"+r.a+","+r.b+"|"+wrong+":"+w.a+","+w.b;
}
)";
// A POD value type without a default constructor: its &out temporary is not constructed.
struct PodPair{
std::int32_t a;
std::int32_t b;
};
}

TEST_CASE("a get or conversion that reads nothing leaves the out value at its default, whatever the stack held")
{
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterObjectType("pod_pair",sizeof(PodPair),asOBJ_VALUE|asOBJ_POD|asOBJ_APP_CLASS_ALLINTS|asGetTypeTraits<PodPair>())>=0);
REQUIRE(fixture.engine->RegisterObjectProperty("pod_pair","int a",asOFFSET(PodPair,a))>=0);
REQUIRE(fixture.engine->RegisterObjectProperty("pod_pair","int b",asOFFSET(PodPair,b))>=0);
CHECK(value_of(fixture,"return missing_defaults();",default_scripts)=="false:0,false:0,false:false,false:0,false:0,false:0,false:0,false:0,false:0,false:0,false:0,false:true,false:0,false:0,false:0");
CHECK(value_of(fixture,"return wrong_type_defaults();",default_scripts)=="false:0,false:0,false:false,false:0,false:0,false:0,false:true,false:true,false:0,false:0,false:0");
CHECK(value_of(fixture,"return target_defaults();",default_scripts)=="0,0,false,0,0|5,0,0");
CHECK(value_of(fixture,"return proxy_and_neighbour_defaults();",default_scripts)=="true,0|false:0,false:0");
CHECK(value_of(fixture,"return found_values();",default_scripts)=="true,42,-2.75,true,42,1,\xC5\x9F" "ehir,true,9");
CHECK(value_of(fixture,"return pod_defaults();",default_scripts)=="true:7,9|false:0,0|false:0,0");
// The C++ API: Dictionary::get writes the default too.
auto* dictionary=static_cast<zodiac::Dictionary*>(fixture.engine->CreateScriptObject(fixture.engine->GetTypeInfoByName("dictionary")));
REQUIRE(dictionary!=nullptr);
std::int64_t integer=7;
double number=2.5;
CHECK_FALSE(dictionary->get(zodiac::String("nope"),&integer,asTYPEID_INT64));
CHECK_FALSE(dictionary->get(zodiac::String("nope"),&number,asTYPEID_DOUBLE));
CHECK(integer==0);
CHECK(number==0.0);
// An enum out gets exactly its underlying type's size: 1 byte for Tiny (the rest of the buffer untouched), 8 for Huge.
asIScriptModule* module=fixture.engine->GetModule("test");
REQUIRE(module!=nullptr);
const int tiny=module->GetTypeIdByDecl("Tiny");
const int huge=module->GetTypeIdByDecl("Huge");
REQUIRE(tiny>asTYPEID_DOUBLE);
REQUIRE(huge>asTYPEID_DOUBLE);
unsigned char bytes[16];
std::fill(std::begin(bytes),std::end(bytes),static_cast<unsigned char>(0xAB));
CHECK_FALSE(dictionary->get(zodiac::String("nope"),bytes,tiny));
CHECK(bytes[0]==0);
CHECK(std::all_of(bytes+1,std::end(bytes),[](unsigned char byte){return byte==0xAB;}));
std::fill(std::begin(bytes),std::end(bytes),static_cast<unsigned char>(0xAB));
CHECK_FALSE(dictionary->get(zodiac::String("nope"),bytes,huge));
CHECK(std::all_of(bytes,bytes+8,[](unsigned char byte){return byte==0;}));
CHECK(std::all_of(bytes+8,std::end(bytes),[](unsigned char byte){return byte==0xAB;}));
dictionary->release();
}

TEST_CASE("keys() lists keys in insertion order after removals and re-inserts")
{
ScriptFixture fixture;
CHECK(value_of(fixture,"dictionary d;d.set(\"a\",1);d.set(\"b\",2);d.set(\"c\",3);d.set(\"d\",4);d.remove(\"b\");d.set(\"b\",5);d.set(\"a\",6);d.remove(\"d\");d.set(\"e\",7);int64 a;d.get(\"a\",a);return show(d)+\"|\"+a;")=="a,c,b,e|6");
std::string expected;
for(int i=1;i<100;i+=2)expected+="k"+std::to_string(i)+",";
for(int i=100;i<150;++i)expected+="k"+std::to_string(i)+",";
expected+="k0";
CHECK(value_of(fixture,"dictionary d;for(int i=0;i<100;++i)d.set(\"k\"+i,i);for(int i=0;i<100;i+=2)d.remove(\"k\"+i);for(int i=100;i<150;++i)d.set(\"k\"+i,i);d.set(\"k0\",0);return show(d);")==expected);
CHECK(value_of(fixture,"dictionary d;for(int i=0;i<40;++i)d.set(\"k\"+i,i);d.clear();d.set(\"x\",1);d.set(\"y\",2);d.remove(\"x\");d.set(\"x\",3);return show(d)+\"|\"+d.length();")=="y,x|2");
// Long keys (heap text, over String's 23 inline bytes) and Turkish ones come back whole and in order; an empty dictionary,
// a cleared one and one emptied by removes give an empty array.
const std::string long_key(300,'k');
CHECK(value_of(fixture,"dictionary d;string a=\""+long_key+"\";string b=a+\"\xC5\x9F\";d.set(a,1);d.set(\"short\",2);d.set(b,3);d.set(\"\xC4\xB1\xC5\x9F\xC4\xB1k\",4);"
"array<string>@ k=d.keys();return k.length()+\",\"+(k[0]==a)+\",\"+k[1]+\",\"+(k[2]==b)+\",\"+k[2].byte_length()+\",\"+k[3];")
=="4,true,short,true,302,\xC4\xB1\xC5\x9F\xC4\xB1k");
CHECK(value_of(fixture,"dictionary d;array<string>@ k=d.keys();dictionary e;e.set(\"x\",1);e.clear();array<string>@ c=e.keys();"
"dictionary f;f.set(\"y\",1);f.remove(\"y\");array<string>@ r=f.keys();k.insert_last(\"z\");return k.length()+\",\"+c.length()+\",\"+r.length()+\",\"+k[0];")
=="1,0,0,z");
// keys() is a copy.
CHECK(value_of(fixture,"dictionary d;d.set(\"a\",1);array<string>@ k=d.keys();d.set(\"b\",2);k.insert_last(\"z\");return show(d)+\"|\"+k.length();")=="a,b|2");
}

TEST_CASE("move_by moves a key by places, by one at either end, and refuses every impossible move")
{
ScriptFixture fixture;
const std::string start="dictionary d;d.set(\"a\",1);d.set(\"b\",2);d.set(\"c\",3);d.set(\"d\",4);d.set(\"e\",5);string r;\n";
// By one, at the ends and back.
CHECK(value_of(fixture,start+"r+=d.move_by(\"a\",-1)+\":\"+show(d);r+=\"|\"+d.move_by(\"e\",1)+\":\"+show(d);"
"r+=\"|\"+d.move_by(\"a\",1)+\":\"+show(d);r+=\"|\"+d.move_by(\"a\",-1)+\":\"+show(d);"
"r+=\"|\"+d.move_by(\"e\",-1)+\":\"+show(d);r+=\"|\"+d.move_by(\"e\",1)+\":\"+show(d);return r;")
=="false:a,b,c,d,e|false:a,b,c,d,e|true:b,a,c,d,e|true:a,b,c,d,e|true:a,b,c,e,d|true:a,b,c,d,e");
// Long moves, exactly to either end and one place past it.
CHECK(value_of(fixture,start+"r+=d.move_by(\"a\",4)+\":\"+show(d);r+=\"|\"+d.move_by(\"a\",-4)+\":\"+show(d);"
"r+=\"|\"+d.move_by(\"a\",5)+\":\"+show(d);r+=\"|\"+d.move_by(\"c\",-3)+\":\"+show(d);r+=\"|\"+d.move_by(\"c\",3)+\":\"+show(d);"
"r+=\"|\"+d.move_by(\"c\",-2)+\":\"+show(d);r+=\"|\"+d.move_by(\"b\",2)+\":\"+show(d);return r;")
=="true:b,c,d,e,a|true:a,b,c,d,e|false:a,b,c,d,e|false:a,b,c,d,e|false:a,b,c,d,e|true:c,a,b,d,e|true:c,a,d,e,b");
// A missing key, a zero delta, the int limits and a one-key or empty dictionary change nothing.
CHECK(value_of(fixture,start+"r+=d.move_by(\"x\",1)+\",\"+d.move_by(\"c\",0)+\",\"+d.move_by(\"c\",2147483647)+\",\"+d.move_by(\"c\",int(0x80000000))+\":\"+show(d);"
"dictionary one;one.set(\"k\",1);r+=\"|\"+one.move_by(\"k\",1)+\",\"+one.move_by(\"k\",-1)+\",\"+one.move(\"k\",0)+\":\"+show(one);"
"dictionary none;r+=\"|\"+none.move_by(\"k\",1)+\",\"+none.move(\"k\",0)+\",\"+none.index_of(\"k\");return r;")
=="false,false,false,false:a,b,c,d,e|false,false,true:k|false,false,-1");
}

TEST_CASE("move puts a key at an index, and index_of and key_at follow moves, removes and re-adds")
{
ScriptFixture fixture;
const std::string start="dictionary d;d.set(\"a\",1);d.set(\"b\",2);d.set(\"c\",3);d.set(\"d\",4);d.set(\"e\",5);string r;\n";
CHECK(value_of(fixture,start+"r+=d.move(\"a\",4)+\":\"+show(d);r+=\"|\"+d.move(\"a\",0)+\":\"+show(d);r+=\"|\"+d.move(\"d\",1)+\":\"+show(d);"
"r+=\"|\"+d.move(\"b\",3)+\":\"+show(d);r+=\"|\"+d.move(\"c\",3)+\":\"+show(d);r+=\"|\"+d.move(\"e\",4)+\":\"+show(d);"
"r+=\"|\"+d.move(\"x\",0)+\",\"+d.move(\"a\",-1)+\",\"+d.move(\"a\",5)+\":\"+show(d);return r;")
=="true:b,c,d,e,a|true:a,b,c,d,e|true:a,d,b,c,e|true:a,d,c,b,e|true:a,d,b,c,e|true:a,d,b,c,e|false,false,false:a,d,b,c,e");
CHECK(value_of(fixture,start+"d.move_by(\"e\",-4);d.remove(\"c\");d.set(\"c\",9);d.move(\"c\",1);d.remove(\"a\");d.set(\"f\",6);"
"for(int i=0;i<d.length();++i){if(i>0)r+=\",\";r+=d.key_at(i)+\"=\"+d.index_of(d.key_at(i));}r+=\"|\"+d.index_of(\"a\")+\":\"+show(d);return r;")
=="e=0,c=1,b=2,d=3,f=4|-1:e,c,b,d,f");
// Against a script model of the order: thousands of random moves, removes and re-adds on a larger dictionary.
CHECK(value_of(fixture,"return run();",
"uint seed=7;\n"
"int rnd(int n){seed=seed*1103515245+12345;return int((seed>>8)%uint(n));}\n"
"string join(const array<string>&in a){string s;for(int i=0;i<a.length();++i){if(i>0)s+=\",\";s+=a[i];}return s;}\n"
"bool consistent(const dictionary&in d,const array<string>&in m){if(show(d)!=join(m)||d.length()!=m.length())return false;"
"for(int i=0;i<m.length();++i){if(d.key_at(i)!=m[i]||d.index_of(m[i])!=i)return false;}return true;}\n"
"string run(){dictionary d;array<string> m;for(int i=0;i<60;++i){d.set(\"k\"+i,i);m.insert_last(\"k\"+i);}\n"
"for(int step=0;step<4000;++step){\n"
"if(m.length()==0||rnd(9)==0){string k=\"n\"+step;d.set(k,step);m.insert_last(k);continue;}\n"
"int at=rnd(m.length());string k=m[at];int kind=rnd(4);\n"
"if(kind==0){int delta=rnd(2)==0?rnd(3)-1:rnd(m.length()*2+1)-m.length();int to=at+delta;bool ok=d.move_by(k,delta);"
"if(ok!=(delta!=0&&to>=0&&to<m.length()))return \"move_by \"+k+\" \"+delta;if(ok){m.remove_at(at);m.insert_at(to,k);}}\n"
"else if(kind==1){int to=rnd(m.length()+2)-1;bool ok=d.move(k,to);if(ok!=(to>=0&&to<m.length()))return \"move \"+k+\" \"+to;if(ok){m.remove_at(at);m.insert_at(to,k);}}\n"
"else if(kind==2){d.remove(k);m.remove_at(at);}\n"
"else{if(d.index_of(k)!=at||d.key_at(at)!=k)return \"index \"+k;}\n"
"if(step%97==0&&!consistent(d,m))return \"step \"+step;}\n"
"return consistent(d,m)?\"ok\":\"end\";}\n")
=="ok");
}

TEST_CASE("key_at and index_of misuse, and the moved order in serialize() and keys()")
{
ScriptFixture fixture;
for(std::string_view call:{"string k=d.key_at(-1);","string k=d.key_at(3);","string k=d.key_at(2147483647);","string k=d.key_at(int(0x80000000));","d.clear();string k=d.key_at(0);"}){
CAPTURE(call);
CHECK(error_of(fixture,"dictionary d;d.set(\"a\",1);d.set(\"b\",2);d.set(\"c\",3);"+std::string(call))=="index out of range");
}
CHECK(value_of(fixture,"dictionary d;d.set(\"a\",1);d.set(\"b\",2);const dictionary@ c=d;return c.index_of(\"b\")+\",\"+c.index_of(\"z\")+\",\"+c.key_at(0);")=="1,-1,a");
// The moved order is the order of serialize()'s lines, of keys() and of a deserialized copy, nested dictionaries included.
CHECK(value_of(fixture,
"dictionary d;d.set(\"a\",1);d.set(\"b\",\"two\");dictionary inner;inner.set(\"x\",1);inner.set(\"y\",2);inner.move_by(\"y\",-1);d.set(\"n\",@inner);d.set(\"c\",3.5);\n"
"d.move(\"c\",0);d.move_by(\"a\",2);string s=d.serialize();dictionary e;bool ok=e.deserialize(s);\n"
"dictionary@ back=cast<dictionary>(e[\"n\"]);\n"
"return ok+\"|\"+show(d)+\"|\"+show(e)+\"|\"+show(back)+\"|\"+e.index_of(\"a\")+\"|\"+(e.serialize()==s)+\"|\"+s;")
=="true|c,b,n,a|c,b,n,a|y,x|3|true|zodiac-dictionary 1\ndouble \"c\" 3.5\nstring \"b\" \"two\"\ndictionary \"n\" 2\nint64 \"y\" 2\nint64 \"x\" 1\nint64 \"a\" 1\n");
}

TEST_CASE("d[key] is a value proxy with conversions")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d;d[\"n\"]=5;d[\"f\"]=2.75;d[\"s\"]=\"text\";d[\"b\"]=true;Item it(3);d[\"o\"]=it;d[\"h\"]=@it;\n"
"int n=int(d[\"n\"]);int64 n64=int64(d[\"n\"]);double nf=double(d[\"n\"]);int fi=int(d[\"f\"]);float ff=float(d[\"f\"]);string s=string(d[\"s\"]);bool b=bool(d[\"b\"]);\n"
"Item@ h=cast<Item>(d[\"h\"]);Item@ oh=cast<Item>(d[\"o\"]);it.v=4;\n"
"string r=n+\",\"+n64+\",\"+nf+\",\"+fi+\",\"+ff+\",\"+s+\",\"+b+\",\"+h.v+\",\"+(h is it)+\",\"+oh.v+\",\"+(oh is it);\n"
"string none=string(d[\"n\"]);r+=\"|\"+none.length();\n"
"int z=int(d[\"new\"]);r+=\",\"+z+\",\"+d.exists(\"new\");\n"
"d[\"copy\"]=d[\"n\"];d[\"hh\"]=d[\"h\"];r+=\",\"+int(d[\"copy\"])+\",\"+(cast<Item>(d[\"hh\"]) is it);\n"
"dictionary_value v=d[\"f\"];d[\"f\"]=1;r+=\",\"+double(v)+\",\"+int(d[\"f\"]);\n"
"d[\"n\"]=\"now text\";r+=\",\"+string(d[\"n\"]);\n"
"return r;")
=="5,5,5,2,2.75,text,true,4,true,3,false|0,0,true,5,true,2.75,1,now text");
CHECK(error_of(fixture,"dictionary d;d.set(\"a\",1);const dictionary@ c=d;int q=int(c[\"nope\"]);")=="key \"nope\" not found");
CHECK(error_of(fixture,"dictionary d;const dictionary@ c=d;int q=int(c[\"line\\nbreak\"]);")=="key \"line\\nbreak\" not found");
CHECK(value_of(fixture,"dictionary d;d.set(\"a\",7);const dictionary@ c=d;return \"\"+int(c[\"a\"]);")=="7");
// dictionary_value as a member and an array element is copied by the engine's own copies.
CHECK(value_of(fixture,"Holder a;a.v=5;Holder b=a;a.v=\"x\";array<dictionary_value> list(2);list[0]=2.5;array<dictionary_value> copy=list;list[0]=1;return int(b.v)+\",\"+string(a.v)+\",\"+double(copy[0])+\",\"+int(list[0]);","class Holder{dictionary_value v;}")=="5,x,2.5,1");
}

TEST_CASE("dictionary literals")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d={{\"a\",1},{\"b\",\"x\"},{\"c\",2.5},{\"d\",true},{\"e\",Item(4)},{\"a\",9}};\n"
"int64 a;string b;double c;bool e;Item o;d.get(\"a\",a);d.get(\"b\",b);d.get(\"c\",c);d.get(\"d\",e);d.get(\"e\",o);\n"
"return show(d)+\"|\"+a+\",\"+b+\",\"+c+\",\"+e+\",\"+o.v;")
=="a,b,c,d,e|9,x,2.5,true,4");
CHECK(value_of(fixture,"dictionary d={};dictionary h={{\"k\",1}};return d.length()+\",\"+h.length();")=="0,1");
}

TEST_CASE("100 000 keys insert, look up, remove and re-insert")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d;for(int i=0;i<100000;++i)d.set(\"key\"+i,i);\n"
"int64 sum=0;for(int i=0;i<100000;++i){int64 v;if(d.get(\"key\"+i,v))sum+=v;}\n"
"bool ok=d.length()==100000&&sum==int64(99999)*100000/2&&!d.exists(\"key100000\");\n"
"for(int i=0;i<100000;i+=2)d.remove(\"key\"+i);\n"
"array<string>@ k=d.keys();ok=ok&&d.length()==50000&&k.length()==50000&&k[0]==\"key1\"&&k[49999]==\"key99999\"&&!d.exists(\"key0\")&&d.exists(\"key1\");\n"
"for(int i=0;i<100000;i+=2)d.set(\"key\"+i,i);\n"
"@k=d.keys();ok=ok&&d.length()==100000&&k[50000]==\"key0\"&&k[99999]==\"key99998\";\n"
"sum=0;for(int i=0;i<100000;++i)sum+=int64(d[\"key\"+i]);\n"
"return ok+\",\"+(sum==int64(99999)*100000/2);")
=="true,true");
}

TEST_CASE("serialize() writes Zodiac's versioned text format")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d;d.set(\"name\",\"Ali \\\"Veli\\\"\\n\xC5\x9F" "ehir\\\\\");d.set(\"score\",42);d.set(\"speed\",1.5);d.set(\"alive\",true);\n"
"dictionary inner;inner.set(\"x\",-1);d.set(\"pos\",inner);array<int> list={1,2};d.set(\"list\",list);\n"
"array<dictionary@> ds={inner,null};d.set(\"ds\",@ds);dictionary@ nothing;d.set(\"gone\",@nothing);d[\"nothing\"];\n"
"return d.serialize();")
=="zodiac-dictionary 1\n"
"string \"name\" \"Ali \\\"Veli\\\"\\n\xC5\x9F" "ehir\\\\\"\n"
"int64 \"score\" 42\n"
"double \"speed\" 1.5\n"
"bool \"alive\" true\n"
"dictionary \"pos\" 1\n"
"int64 \"x\" -1\n"
"array<int> \"list\" 2\n"
"1\n"
"2\n"
"array<dictionary@> \"ds\" 2\n"
"1\n"
"int64 \"x\" -1\n"
"null\n"
"dictionary \"gone\" null\n"
"none \"nothing\"\n");
CHECK(value_of(fixture,"dictionary d;return d.serialize();")=="zodiac-dictionary 1\n");
CHECK(value_of(fixture,"dictionary d;d.set(\"c\",\"\\t\\r\\x01\\x7f\");return d.serialize();")=="zodiac-dictionary 1\nstring \"c\" \"\\t\\r\\x01\\x7f\"\n");
}

TEST_CASE("serialize and deserialize round trip")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d;\n"
"d.set(\"\xC5\x9F" "ehir ad\xC4\xB1\",\"\xC4\xB0stanbul \\\"merkez\\\"\\nsat\xC4\xB1r 2\\ttab\\\\back\");\n"
"d.set(\"\xC3\xA7ok\",-1234567890123456789);d.set(\"pi\",3.141592653589793);d.set(\"tiny\",5e-324);d.set(\"huge\",1e300*1e300);d.set(\"nan\",(1e300*1e300)-(1e300*1e300));d.set(\"neg0\",-0.0);d.set(\"yok\",false);\n"
"d.set(\"line\\nkey \\\"q\\\"\",\"\");\n"
"dictionary inner;inner.set(\"x\",1);inner.set(\"ad\",\"Ay\xC5\x9F" "e\");d.set(\"inner\",inner);\n"
"array<int> nums={1,-2,2147483647};d.set(\"nums\",nums);array<string> words={\"a\\nb\",\"\xC4\x9F\",\"\"};d.set(\"words\",words);\n"
"array<dictionary@> ds={inner,null};d.set(\"ds\",ds);array<dictionary> dv(2);dv[1].set(\"z\",true);d.set(\"dv\",dv);\n"
"array<double> ws={0.1,2,-1e-7};d.set(\"ws\",ws);array<float> fs={0.1f,3,3.4028235e+38f,-3.4028235e+38f,1.4e-45f};d.set(\"fs\",fs);array<bool> flags={true,false};d.set(\"flags\",flags);\n"
"array<int8> i8={-128,127};d.set(\"i8\",i8);array<int16> i16={-32768,32767};array<int> i32={-2147483647-1,2147483647};d.set(\"i32\",i32);d.set(\"i16\",i16);array<int64> i64={-9223372036854775807-1};d.set(\"i64\",i64);\n"
"array<uint8> u8={0,255};d.set(\"u8\",u8);array<uint16> u16={65535};d.set(\"u16\",u16);array<uint> u32={4294967295};d.set(\"u32\",u32);array<uint64> u64={18446744073709551615};d.set(\"u64\",u64);\n"
"array<int> empty;d.set(\"empty\",empty);array<int>@ nolist;d.set(\"nolist\",@nolist);d[\"none\"];\n"
"string text=d.serialize();\n"
"dictionary e;e.set(\"old\",1);bool ok=e.deserialize(text);\n"
"string r=ok+\",\"+(e.serialize()==text)+\",\"+(show(e)==show(d))+\",\"+e.exists(\"old\");\n"
"string city;e.get(\"\xC5\x9F" "ehir ad\xC4\xB1\",city);r+=\",\"+(city==\"\xC4\xB0stanbul \\\"merkez\\\"\\nsat\xC4\xB1r 2\\ttab\\\\back\");\n"
"int64 big;e.get(\"\xC3\xA7ok\",big);double pi;e.get(\"pi\",pi);double tiny;e.get(\"tiny\",tiny);double huge;e.get(\"huge\",huge);double nan;e.get(\"nan\",nan);double neg0;e.get(\"neg0\",neg0);\n"
"r+=\",\"+big+\",\"+(pi==3.141592653589793)+\",\"+(tiny==5e-324)+\",\"+huge+\",\"+(nan!=nan)+\",\"+(neg0==0&&text.find(\"\\\"neg0\\\" -0\\n\")>=0);\n"
"dictionary@ in2=cast<dictionary>(e[\"inner\"]);string ad;in2.get(\"ad\",ad);r+=\",\"+in2.length()+ad;\n"
"array<int>@ n2=cast<array<int>>(e[\"nums\"]);r+=\",\"+n2.length()+\":\"+n2[2];\n"
"array<string>@ w2=cast<array<string>>(e[\"words\"]);r+=\",\"+(w2[0]==\"a\\nb\")+w2[1]+w2[2].length();\n"
"array<dictionary@>@ d2=cast<array<dictionary@>>(e[\"ds\"]);r+=\",\"+d2.length()+(d2[1] is null)+int(d2[0][\"x\"]);\n"
"array<dictionary>@ v2=cast<array<dictionary>>(e[\"dv\"]);r+=\",\"+v2.length()+v2[0].length()+bool(v2[1][\"z\"]);\n"
"array<uint64>@ q=cast<array<uint64>>(e[\"u64\"]);r+=\",\"+q[0];\n"
"array<float>@ f2=cast<array<float>>(e[\"fs\"]);if(f2.length()!=5||f2[2]!=3.4028235e+38f||f2[3]!=-3.4028235e+38f||f2[4]!=1.4e-45f||f2[4]==0)r+=\",floats\";\n"
"array<int>@ n32=cast<array<int>>(e[\"i32\"]);array<int16>@ n16=cast<array<int16>>(e[\"i16\"]);array<uint8>@ n8=cast<array<uint8>>(e[\"u8\"]);array<uint>@ nu=cast<array<uint>>(e[\"u32\"]);\n"
"if(n32[0]!=-2147483647-1||n32[1]!=2147483647||n16[0]!=-32768||n16[1]!=32767||n8[1]!=255||nu[0]!=4294967295)r+=\",integers\";\n"
"r+=\",\"+(cast<array<int>>(e[\"nolist\"]) is null)+\",\"+e.exists(\"none\");\n"
"return r;")
=="true,true,true,false,true,-1234567890123456789,true,true,inf,true,true,2Ay\xC5\x9F" "e,3:2147483647,true\xC4\x9F" "0,2true1,20true,18446744073709551615,true,true");
// Windows line ends are accepted; a header alone is an empty dictionary.
CHECK(value_of(fixture,"dictionary d;d.set(\"x\",1);bool a=d.deserialize(\"zodiac-dictionary 1\\r\\nint64 \\\"k\\\" 5\\r\\n\");int64 k;d.get(\"k\",k);string s=a+\",\"+show(d)+\",\"+k;bool b=d.deserialize(\"zodiac-dictionary 1\");return s+\",\"+b+\",\"+d.length();")=="true,k,5,true,0");
}

TEST_CASE("deserialize() refuses malformed input and leaves the dictionary unchanged")
{
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("string sample(int)",asFUNCTION(sample),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("int sample_count()",asFUNCTION(sample_count),asCALL_CDECL)>=0);
CHECK(value_of(fixture,
"dictionary d;d.set(\"keep\",1);d.set(\"also\",\"x\");dictionary inner;inner.set(\"n\",2);d.set(\"inner\",inner);string before=d.serialize();string failures;\n"
"for(int i=0;i<sample_count();++i){if(d.deserialize(sample(i)))failures+=\"accepted \"+i+\",\";if(d.serialize()!=before)failures+=\"changed \"+i+\",\";}\n"
"return failures+d.length();")
=="3");
}

TEST_CASE("serialize() refuses values it cannot write, naming the key")
{
ScriptFixture fixture;
CHECK(error_of(fixture,"dictionary d;d.set(\"ok\",1);d.set(\"thing\",Item(1));string s=d.serialize();")=="cannot serialize \"thing\": unsupported type Item");
CHECK(error_of(fixture,"dictionary d;Item it;d.set(\"h\",@it);string s=d.serialize();")=="cannot serialize \"h\": unsupported type Item@");
CHECK(error_of(fixture,"dictionary d;array<Item@> a;d.set(\"list\",a);string s=d.serialize();")=="cannot serialize \"list\": unsupported type array<Item@>");
CHECK(error_of(fixture,"dictionary d;array<array<int>> a;d.set(\"grid\",a);string s=d.serialize();")=="cannot serialize \"grid\": unsupported type array<array<int>>");
CHECK(error_of(fixture,"dictionary d;Item it;dictionary inner;inner.set(\"deep\",@it);d.set(\"outer\",inner);string s=d.serialize();")=="cannot serialize \"deep\": unsupported type Item@");
CHECK(error_of(fixture,"dictionary@ d=dictionary();d.set(\"self\",@d);string s=d.serialize();")=="cannot serialize \"self\": the dictionary contains itself");
CHECK(error_of(fixture,"dictionary@ d=dictionary();array<dictionary@> a={d};d.set(\"loop\",@a);string s=d.serialize();")=="cannot serialize \"loop\": the dictionary contains itself");
CHECK(error_of(fixture,"dictionary d;d.set(\"line\\nbreak\",Item(1));string s=d.serialize();")=="cannot serialize \"line\\nbreak\": unsupported type Item");
const std::string long_key(70,'k');
CHECK(error_of(fixture,"dictionary d;d.set(\""+long_key+"\",Item(1));string s=d.serialize();")=="cannot serialize \""+std::string(64,'k')+"...\": unsupported type Item");
// Nesting: max_depth levels below the top round-trip, one more is refused by both directions.
const std::string chain="dictionary root;dictionary@ at=root;for(int i=0;i<LEVELS;++i){dictionary@ next=dictionary();at.set(\"n\"+i,@next);@at=next;}at.set(\"leaf\",1);";
auto with_levels=[&chain](int levels){
std::string text=chain;
text.replace(text.find("LEVELS"),6,std::to_string(levels));
return text;
};
CHECK(value_of(fixture,with_levels(zodiac::Dictionary::max_depth)+"string text=root.serialize();dictionary back;bool ok=back.deserialize(text);return ok+\",\"+(back.serialize()==text);")=="true,true");
CHECK(error_of(fixture,with_levels(zodiac::Dictionary::max_depth+1)+"string s=root.serialize();")=="cannot serialize \"n100\": nested too deeply");
}

TEST_CASE("assignment copies the values and shares the handles")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary a;Item it(1);a.set(\"v\",it);a.set(\"h\",@it);a.set(\"n\",3);dictionary b;b.set(\"old\",1);b=a;\n"
"Item@ bv=cast<Item>(b[\"v\"]);Item@ av=cast<Item>(a[\"v\"]);a=a;\n"
"return show(b)+\"|\"+(bv is av)+\",\"+(cast<Item>(b[\"h\"]) is it)+\",\"+bv.v+\",\"+show(a);")
=="v,h,n|false,true,1,v,h,n");
}

TEST_CASE("script code run while the dictionary releases or copies values cannot break it")
{
ScriptFixture fixture;
constexpr const char* globals=
"dictionary g;dictionary src;int made=0;int destroyed=0;\n"
"class Noisy{int id;Noisy(int i){id=i;++made;}~Noisy(){++destroyed;g.set(\"by\"+id,id);g.remove(\"victim\"+id);}}\n"
"class Clearer{Clearer(){++made;}~Clearer(){++destroyed;g.clear();g.set(\"after\",1);}}\n"
"class Copier{int v;Copier(){v=0;++made;}Copier(int x){v=x;++made;}Copier(const Copier&in o){v=o.v;++made;src.remove(\"drop\");g.set(\"during\",1);}~Copier(){++destroyed;}\n"
"Copier& opAssign(const Copier&in o){v=o.v;src.remove(\"drop\");g.set(\"during\",1);return this;}}\n"
"class Thief{int v;Thief(){v=0;++made;}Thief(int x){v=x;++made;}~Thief(){++destroyed;}Thief& opAssign(const Thief&in o){v=o.v;g.remove(\"t\");return this;}}\n"
"class Wiper{int v;Wiper(){v=0;++made;}Wiper(int x){v=x;++made;}Wiper(const Wiper&in o){v=o.v;++made;g.clear();}~Wiper(){++destroyed;}Wiper& opAssign(const Wiper&in o){v=o.v;g.clear();return this;}}\n"
"bool consistent(const dictionary&in d){array<string>@ k=d.keys();if(k.length()!=d.length())return false;for(int i=0;i<k.length();++i)if(!d.exists(k[i]))return false;return true;}\n";
CHECK(value_of(fixture,
"string r;\n"
"{Noisy@ n=Noisy(1);g.set(\"a\",1);g.set(\"n1\",@n);g.set(\"victim1\",2);g.set(\"z\",3);}\n"
"g.remove(\"n1\");r+=show(g)+\"|\";\n"
"{Noisy@ n=Noisy(2);g.set(\"victim2\",0);g.set(\"slot\",@n);}\n"
"g.set(\"slot\",5);r+=show(g)+\"|\"+int(g[\"slot\"])+\"|\";\n"
"{Noisy@ x=Noisy(3);Noisy@ y=Noisy(4);g.set(\"x\",@x);g.set(\"y\",@y);}\n"
"g.clear();r+=g.length()+\",\"+g.exists(\"by3\")+\",\"+g.exists(\"by4\")+\",\"+consistent(g)+\"|\";\n"
"g.clear();{Clearer@ c=Clearer();g.set(\"p\",1);g.set(\"c\",@c);Noisy@ m=Noisy(5);g.set(\"m\",@m);g.set(\"q\",2);}\n"
"g.clear();r+=g.exists(\"after\")+\",\"+g.exists(\"p\")+\",\"+g.exists(\"q\")+\",\"+consistent(g)+\"|\";\n"
"src.set(\"c\",Copier(9));src.set(\"drop\",1);src.set(\"k\",2);g.clear();g.set(\"old\",1);\n"
"g=src;Copier@ gc=cast<Copier>(g[\"c\"]);Copier@ sc=cast<Copier>(src[\"c\"]);\n"
"r+=show(g)+\",\"+show(src)+\",\"+(gc !is sc)+\",\"+gc.v+\"|\";\n"
"g.clear();g.set(\"t\",Thief(5));Thief x;bool got=g.get(\"t\",x);r+=got+\",\"+x.v+\",\"+g.exists(\"t\")+\"|\";\n"
"g.clear();g.set(\"a\",1);g[\"w\"]=Wiper(1);r+=g.length()+\",\"+consistent(g);\n"
"for(int i=0;i<40;++i)g.set(\"f\"+i,i);r+=\",\"+g.length()+\",\"+consistent(g)+\"|\";\n"
"g.clear();src.clear();@gc=null;@sc=null;\n"
"return r+(made-destroyed);",globals)
=="a,z,by1|a,z,by1,slot,by2|5|2,true,true,true|true,false,false,true|c,drop,k,c,k,true,9|true,5,false|0,true,40,true|1");
}

TEST_CASE("handle cycles through dictionaries are collected and the engine shuts down cleanly")
{
constexpr const char* source=
"class Node{dictionary d;~Node(){node_destroyed();}}\n"
"class Holder{dictionary_value v;~Holder(){node_destroyed();}}\n"
"class Leaf{~Leaf(){node_destroyed();}}\n"
"int main(){\n"
"int made=0;\n"
"for(int i=0;i<50;++i){dictionary@ d=dictionary();d.set(\"self\",@d);d[\"again\"]=@d;Leaf leaf;d.set(\"leaf\",@leaf);++made;}\n"
"for(int i=0;i<50;++i){Node n;n.d.set(\"me\",@n);++made;}\n"
"for(int i=0;i<50;++i){Holder h;h.v=@h;++made;}\n"
"for(int i=0;i<50;++i){array<dictionary@> list;dictionary d;d.set(\"list\",@list);list.insert_last(d);Leaf leaf;d[\"leaf\"]=@leaf;++made;}\n"
"return made;\n"
"}\n";
g_destroyed=0;
{
ScriptFixture fixture;
// Without the automatic collector's steps during the run, only the full cycle below can free the cycles.
REQUIRE(fixture.engine->SetEngineProperty(asEP_AUTO_GARBAGE_COLLECT,false)>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void node_destroyed()",asFUNCTION(node_destroyed),asCALL_CDECL)>=0);
REQUIRE(fixture.run(source,"int main()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnDWord()==200);
fixture.release_context();
CHECK(g_destroyed==0);
REQUIRE(fixture.engine->GarbageCollect(asGC_FULL_CYCLE)>=0);
CHECK(g_destroyed==200);
asUINT live=1;
fixture.engine->GetGCStatistics(&live);
CHECK(live==0);
}
CHECK(g_destroyed==200);
g_destroyed=0;
{
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void node_destroyed()",asFUNCTION(node_destroyed),asCALL_CDECL)>=0);
REQUIRE(fixture.run(source,"int main()")==asEXECUTION_FINISHED);
fixture.release_context();
}
// Left to the engine's shutdown, every object of every cycle is still destroyed.
CHECK(g_destroyed==200);
}

namespace {
// count keys "<prefix><n>" (n counting up from 0) whose String::hash() satisfies wanted.
template<typename Wanted>
std::vector<std::string> keys_where(std::string_view prefix,std::size_t count,Wanted wanted)
{
std::vector<std::string> keys;
std::string key(prefix);
for(std::uint64_t n=0;keys.size()<count;++n){
key.resize(prefix.size());
key+=std::to_string(n);
if(wanted(zodiac::string_detail::hash_bytes(key.data(),key.size())))keys.push_back(key);
}
return keys;
}
// key as serialize() writes it (the contract's quoting): '"' and '\' escaped, \n, \r and \t, other bytes below 0x20 and 0x7F
// as \xNN in lowercase hex, every other byte as is. (Not named quoted: with <filesystem> in, ADL would find std::quoted.)
std::string quoted_key(std::string_view key)
{
constexpr char hex[]="0123456789abcdef";
std::string out="\"";
for(const char c:key){
const auto byte=static_cast<unsigned char>(c);
if(byte=='"'||byte=='\\'){
out+='\\';
out+=c;
}
else if(byte=='\n')out+="\\n";
else if(byte=='\r')out+="\\r";
else if(byte=='\t')out+="\\t";
else if(byte<0x20||byte==0x7F){
out+="\\x";
out+=hex[byte>>4];
out+=hex[byte&0xF];
}
else out+=c;
}
return out+'"';
}
// count keys whose full 64-bit String::hash() values are all equal, found by construction: hash() is wyhash's structure
// with its public secrets, and wyhash multiplies (input word ^ secret) by another word, so an input word equal to the
// secret zeroes the product and with it everything mixed into it, whatever the seed. With secret1, wyhash's public
// 0xE7037ED1A0B428DB, as hash() uses it:
// - 16 bytes (inline storage): a = (read32(0) << 32) | read32(8) meets secret1 when bytes 0-3 hold 0xE7037ED1 and bytes 8-11
//   hold 0xA0B428DB (little-endian), so mix(a ^ secret1, b ^ seed) is 0 and the result no longer depends on b, which holds
//   bytes 4-7 and 12-15: those carry the key's number.
// - 32 bytes (heap storage): the first 16-byte step is mix(read64(0) ^ secret1, read64(8) ^ seed), so bytes 0-7 equal to
//   secret1 make the state 0 whatever bytes 8-15 (the key's number) are; bytes 16-31 are the same in every key.
std::vector<std::string> colliding_keys(std::size_t count,bool heap)
{
constexpr std::uint64_t secret1=0xE7037ED1A0B428DBu;
const auto put32=[](std::string& key,std::size_t at,std::uint32_t value){
for(int k=0;k<4;++k)key[at+static_cast<std::size_t>(k)]=static_cast<char>(value>>(8*k));
};
std::vector<std::string> keys;
keys.reserve(count);
for(std::size_t n=0;n<count;++n){
std::string digits=std::to_string(n);
digits.insert(0,8-digits.size(),'0');
std::string key(heap?32:16,'\0');
if(heap){
put32(key,0,static_cast<std::uint32_t>(secret1));
put32(key,4,static_cast<std::uint32_t>(secret1>>32));
key.replace(8,8,digits);
key.replace(16,16,"flooding a table");
}
else{
put32(key,0,static_cast<std::uint32_t>(secret1>>32));
key.replace(4,4,digits,0,4);
put32(key,8,static_cast<std::uint32_t>(secret1));
key.replace(12,4,digits,4,4);
}
keys.push_back(std::move(key));
}
return keys;
}
// Inserts keys into a fresh dictionary and checks that no probe run grows long, that every key is found, that the keys
// and serialize() keep insertion order, and the same again after every other key is removed.
void check_spread(ScriptFixture& fixture,const std::vector<std::string>& keys)
{
REQUIRE(fixture.run("dictionary@ make(){return dictionary();}","dictionary@ make()")==asEXECUTION_FINISHED);
auto* dictionary=static_cast<zodiac::Dictionary*>(fixture.context->GetReturnObject());
REQUIRE(dictionary!=nullptr);
dictionary->add_ref();
fixture.release_context();
for(std::size_t at=0;at<keys.size();++at)dictionary->set(zodiac::String(keys[at]),static_cast<std::int64_t>(at));
REQUIRE(dictionary->length()==static_cast<int>(keys.size()));
// keys.size() is a power of two: the index holds twice as many slots, so a home slot takes all its low bits.
CHECK(zodiac::DictionaryTestAccess::index_size(*dictionary)==2*keys.size());
// At load 1/2, linear probing over a uniform mapping moves a key 0.5 slots on average, and a run of L slots has a chance of
// about e^(-0.19 L), so no key moves 128 slots (measured: at most 30); keys sharing one home slot would move about
// keys.size()/2 on average and up to keys.size()-1.
constexpr std::uint32_t longest=128;
auto spread=zodiac::DictionaryTestAccess::displacement(*dictionary);
CHECK(spread.largest<=longest);
CHECK(spread.total<=3*keys.size());
std::string expected="zodiac-dictionary 1\n";
for(std::size_t at=0;at<keys.size();++at){
const zodiac::DictionaryValue* value=dictionary->find(zodiac::String(keys[at]));
REQUIRE(value!=nullptr);
std::int64_t read=-1;
CHECK(dictionary->get(zodiac::String(keys[at]),&read,asTYPEID_INT64));
CHECK(read==static_cast<std::int64_t>(at));
expected+="int64 "+quoted_key(keys[at])+" "+std::to_string(at)+"\n";
}
CHECK(dictionary->serialize().bytes()==expected);
expected="zodiac-dictionary 1\n";
for(std::size_t at=0;at<keys.size();++at){
if(at%2==0)CHECK(dictionary->remove(zodiac::String(keys[at])));
else expected+="int64 "+quoted_key(keys[at])+" "+std::to_string(at)+"\n";
}
spread=zodiac::DictionaryTestAccess::displacement(*dictionary);
CHECK(spread.largest<=longest);
CHECK(spread.total<=3*keys.size());
for(std::size_t at=0;at<keys.size();++at)CHECK(dictionary->exists(zodiac::String(keys[at]))==(at%2==1));
CHECK(dictionary->serialize().bytes()==expected);
dictionary->release();
}
}

TEST_CASE("keys chosen to collide in String::hash()'s bits do not pile up in one probe run")
{
// String::hash() is stable and visible to scripts, so a player or a save file can pick keys whose hashes share the bits a
// table of 2048 slots would use (the low 11 or the high 11); the slots are placed by String::table_hash(), keyed per
// process, so they spread like any other keys.
ScriptFixture fixture;
constexpr std::size_t count=1024;
INFO("low bits");
check_spread(fixture,keys_where("low",count,[](std::uint64_t hash){return (hash&0xFFF)==0;}));
INFO("high bits");
check_spread(fixture,keys_where("high",count,[](std::uint64_t hash){return (hash>>52)==0;}));
INFO("ordinary keys");
check_spread(fixture,keys_where("key",count,[](std::uint64_t){return true;}));
}

TEST_CASE("keys with equal String::hash() do not share a probe run")
{
// Keys whose whole 64-bit stable hashes are equal (colliding_keys builds them offline, as an attacker could) would share
// one home slot under any mapping of String::hash(); the slots use String::table_hash(), whose secrets are drawn per
// process, so equal stable hashes say nothing about the table hashes and the keys spread like any other keys.
ScriptFixture fixture;
constexpr std::size_t count=1024;
for(const bool heap:{false,true}){
const std::string what=heap?"32-byte heap keys":"16-byte inline keys";
INFO(what);
const std::vector<std::string> keys=colliding_keys(count,heap);
const std::uint64_t shared=zodiac::String(keys[0]).hash();
std::size_t equal=0;
for(const std::string& key:keys)equal+=zodiac::String(key).hash()==shared?1:0;
REQUIRE(equal==count);
REQUIRE(std::is_sorted(keys.begin(),keys.end()));
REQUIRE(std::adjacent_find(keys.begin(),keys.end())==keys.end());
check_spread(fixture,keys);
}
}

TEST_CASE("keys whose table hashes agree in the bits a slot keeps stay different keys")
{
// A slot is 8 bytes: large tables are fast because their index has few cache lines.
CHECK(zodiac::DictionaryTestAccess::slot_bytes()==8);
// It keeps the low 32 bits of String::table_hash(). Two keys that agree in them share their home slot in an index of any size, and only
// their bytes tell them apart. The hash is keyed per process, so such keys are looked for here: among n keys about n*n/2^33 pairs agree,
// so three of them, all of which belong to one dictionary below, take about 160 000 keys.
struct Pair {
std::string first,second;
};
std::vector<Pair> pairs;
std::unordered_map<std::uint32_t,std::uint32_t> seen;
for(std::uint32_t n=0;pairs.size()<3;++n){
const auto [at,added]=seen.try_emplace(static_cast<std::uint32_t>(zodiac::String("key"+std::to_string(n)).table_hash()),n);
if(!added)pairs.push_back({"key"+std::to_string(at->second),"key"+std::to_string(n)});
}
ScriptFixture fixture;
REQUIRE(fixture.run("dictionary@ make(){return dictionary();}","dictionary@ make()")==asEXECUTION_FINISHED);
auto* dictionary=static_cast<zodiac::Dictionary*>(fixture.context->GetReturnObject());
REQUIRE(dictionary!=nullptr);
dictionary->add_ref();
fixture.release_context();
const auto value_of_key=[&](const std::string& key){
std::int64_t value=-1;
return dictionary->get(zodiac::String(key),&value,asTYPEID_INT64)?value:-1;
};
for(const Pair& pair:pairs){
INFO(pair.first," and ",pair.second);
dictionary->set(zodiac::String(pair.first),std::int64_t{1});
CHECK_FALSE(dictionary->exists(zodiac::String(pair.second)));
CHECK_FALSE(dictionary->remove(zodiac::String(pair.second)));
dictionary->set(zodiac::String(pair.second),std::int64_t{2});
CHECK(value_of_key(pair.first)==1);
CHECK(value_of_key(pair.second)==2);
}
CHECK(dictionary->length()==6);
// The index grows several times: a slot's bits are all that places it again.
for(int n=0;n<5000;++n)dictionary->set(zodiac::String("other"+std::to_string(n)),std::int64_t{n});
for(const Pair& pair:pairs){
CHECK(value_of_key(pair.first)==1);
CHECK(value_of_key(pair.second)==2);
CHECK(dictionary->remove(zodiac::String(pair.first)));
CHECK(value_of_key(pair.first)==-1);
CHECK(value_of_key(pair.second)==2);
}
for(int n=0;n<5000;++n)CHECK(value_of_key("other"+std::to_string(n))==n);
CHECK(dictionary->length()==5003);
dictionary->release();
}

namespace {
// A new dictionary with count keys, short enough to be stored in the String itself.
zodiac::Dictionary* filled_dictionary(asIScriptEngine* engine,int count)
{
auto* const dictionary=static_cast<zodiac::Dictionary*>(engine->CreateScriptObject(engine->GetTypeInfoByDecl("dictionary")));
if(!dictionary)return nullptr;
for(int n=0;n<count;++n)dictionary->set(zodiac::String("k"+std::to_string(n)),std::int64_t{n});
return dictionary;
}
}

TEST_CASE("clearing a dictionary empties every slot of its index")
{
// A slot left over leads a lookup to an entry that is gone. Which keys that hurts depends on the hash, which differs in every process.
ScriptFixture fixture;
for(int count:{1,8,16,5000}){
CAPTURE(count);
zodiac::Dictionary* const dictionary=filled_dictionary(fixture.engine,count);
REQUIRE(dictionary!=nullptr);
const std::uint32_t size=zodiac::DictionaryTestAccess::index_size(*dictionary);
CHECK(zodiac::DictionaryTestAccess::used_slots(*dictionary)==static_cast<std::uint32_t>(count));
dictionary->clear();
CHECK(zodiac::DictionaryTestAccess::index_size(*dictionary)==size);
CHECK(zodiac::DictionaryTestAccess::used_slots(*dictionary)==0);
dictionary->release();
}
}

TEST_CASE("dictionaries give back exactly the memory they said they hold")
{
// They are made and dropped on a thread of their own: a thread keeps some of the blocks for its next dictionaries, and they count as held
// until it ends. More dictionaries than it keeps blocks for (16 of a kind) go back both ways.
struct Case {
int dictionaries,keys;
std::int64_t least;
};
ScriptFixture fixture;
asPrepareMultithread();
for(const Case one:{Case{40,5,40*16*8},Case{40,12,40*32*8},Case{1,100000,262144*8}}){
CAPTURE(one.dictionaries);
CAPTURE(one.keys);
const std::int64_t before=asAddHeldMemory(0);
std::int64_t held=0;
bool made=true;
std::thread([&]{
std::vector<zodiac::Dictionary*> all;
for(int n=0;n<one.dictionaries;++n){
all.push_back(filled_dictionary(fixture.engine,one.keys));
made=made&&all.back();
}
held=asAddHeldMemory(0)-before;
for(zodiac::Dictionary* dictionary:all)if(dictionary)dictionary->release();
// The collection holds a reference to each, too.
fixture.engine->GarbageCollect(asGC_FULL_CYCLE);
asThreadCleanup();
// Passes on what the thread has gathered. The caches do it for what they release as the thread ends, but AddressSanitizer's build has none.
asAddHeldMemory(0);
}).join();
CHECK(made);
CHECK(held>one.least);
CHECK(asAddHeldMemory(0)==before);
}
}

TEST_CASE("small dictionaries made and dropped in a loop and on other threads reuse their cached blocks intact")
{
// Task 5c fix round 1: a small dictionary's object, first segment and 16- or 32-slot index come from per-thread caches. Sizes 0-20
// cover every cached block (indexes of 16 and 32 slots) and uncached ones (a 64-slot index, a second segment); each round checks
// that a reused block holds nothing of its last dictionary (stale keys, stale index slots).
ScriptFixture fixture;
const char* source=
"array<dictionary@> made;\n"
"bool loop(){for(int round=0;round<300;++round){dictionary d;int count=round%21;for(int i=0;i<count;++i)d.set(\"k\"+i,int64(i*round));"
"if(d.length()!=count||d.exists(\"k\"+count))return false;for(int i=0;i<count;++i){int64 v=-1;if(!d.get(\"k\"+i,v)||v!=i*round)return false;}"
"if(count>0&&(!d.remove(\"k0\")||d.exists(\"k0\")||d.length()!=count-1))return false;}return true;}\n"
"void make(){for(int i=0;i<40;++i){dictionary@ d=dictionary();for(int k=0;k<i%19;++k)d.set(\"m\"+k,int64(k+i));made.insert_last(d);}}\n"
"void drop(){made.resize(0);}\n"
"bool check(){if(made.length()!=40)return false;for(int i=0;i<40;++i){dictionary@ d=made[i];if(d.length()!=i%19)return false;"
"for(int k=0;k<i%19;++k){int64 v=-1;if(!d.get(\"m\"+k,v)||v!=k+i)return false;}if(d.exists(\"m\"+(i%19)))return false;}return true;}\n";
REQUIRE(fixture.run(source,"bool loop()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnByte()!=0);
asIScriptModule* module=fixture.engine->GetModule("test");
REQUIRE(module!=nullptr);
asIScriptFunction* make=module->GetFunctionByDecl("void make()");
asIScriptFunction* drop=module->GetFunctionByDecl("void drop()");
asIScriptFunction* check=module->GetFunctionByDecl("bool check()");
REQUIRE((make&&drop&&check));
asPrepareMultithread();
// Runs function of the built module on the calling thread; false when it did not finish, or when it returns bool and returned false.
// The garbage collection after it (collect) frees the dropped dictionaries on that thread.
const auto call=[&fixture](asIScriptFunction* function,bool collect){
asIScriptContext* context=fixture.engine->CreateContext();
bool ok=context&&context->Prepare(function)>=0&&context->Execute()==asEXECUTION_FINISHED;
if(ok&&function->GetReturnTypeId()==asTYPEID_BOOL)ok=context->GetReturnByte()!=0;
if(context)context->Release();
if(collect)fixture.engine->GarbageCollect(asGC_FULL_CYCLE);
return ok;
};
// Each worker counts its failures (a failed REQUIRE cannot leave a thread) and the test requires none after it.
int failed=0;
// Made on a worker, then checked and freed (by the garbage collector) on this thread: their blocks go to this thread's cache.
std::thread maker([&]{
if(!call(make,false))++failed;
asThreadCleanup();
});
maker.join();
CHECK(call(check,false));
CHECK(call(drop,true));
// A thread that makes, drops and collects three times (filling its own cache from the blocks it frees) and ends: its cached blocks are
// freed with it.
std::thread filler([&]{
for(int round=0;round<3;++round){
if(!call(make,false)||!call(check,false)||!call(drop,true))++failed;
}
asThreadCleanup();
});
filler.join();
CHECK(failed==0);
// This thread then makes dictionaries from its cache and from the allocator, and they read back intact.
CHECK(call(make,false));
CHECK(call(check,false));
CHECK(call(drop,true));
REQUIRE(fixture.run(source,"bool loop()")==asEXECUTION_FINISHED);
CHECK(fixture.context->GetReturnByte()!=0);
}

// ---- The NVGT plugin's additions (Task 15): type_of, key_after/key_before, rename, sort_keys, sort, set_sorted, clone ----

namespace {
void suspend_now()
{
if(asIScriptContext* context=asGetActiveContext())context->Suspend();
}
void abort_now()
{
if(asIScriptContext* context=asGetActiveContext())context->Abort();
}
// How many objects the garbage collector holds (new and old generations).
asUINT gc_objects()
{
asUINT current=0;
if(asIScriptContext* context=asGetActiveContext())context->GetEngine()->GetGCStatistics(&current);
return current;
}
// A counted reference type whose copy (its copy factory) fails without an exception of its own while g_box_copy_fails is set.
struct TestBox {
int refs=1;
int value=0;
};
bool g_box_copy_fails=false;
int g_boxes=0;
TestBox* box_factory()
{
++g_boxes;
return new TestBox();
}
TestBox* box_copy(const TestBox& other)
{
if(g_box_copy_fails)return nullptr;
++g_boxes;
auto* box=new TestBox();
box->value=other.value;
return box;
}
void box_add_ref(TestBox* box)
{
++box->refs;
}
void box_release(TestBox* box)
{
if(--box->refs==0){
--g_boxes;
delete box;
}
}
void set_box_copy_fails(bool fails)
{
g_box_copy_fails=fails;
}
void register_sort_helpers(asIScriptEngine* engine)
{
REQUIRE(engine->RegisterGlobalFunction("void suspend_now()",asFUNCTION(suspend_now),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("void abort_now()",asFUNCTION(abort_now),asCALL_CDECL)>=0);
REQUIRE(engine->RegisterGlobalFunction("uint gc_objects()",asFUNCTION(gc_objects),asCALL_CDECL)>=0);
}
// Runs function decl of the module fixture.run built last on a new context and returns its string result.
std::string call_string(ScriptFixture& fixture,const char* decl)
{
asIScriptModule* module=fixture.engine->GetModule("test");
REQUIRE(module!=nullptr);
asIScriptFunction* function=module->GetFunctionByDecl(decl);
REQUIRE(function!=nullptr);
asIScriptContext* context=fixture.engine->CreateContext();
REQUIRE(context!=nullptr);
REQUIRE(context->Prepare(function)>=0);
const int state=context->Execute();
std::string result;
if(state==asEXECUTION_FINISHED)result=static_cast<const zodiac::String*>(context->GetAddressOfReturnValue())->bytes();
else result="state "+std::to_string(state);
context->Release();
return result;
}
// The comparisons and models the sort tests share.
constexpr std::string_view sort_globals=
"int calls=0;uint seed=12345;\n"
"int rnd(int n){seed=seed*1103515245+12345;return int((seed>>8)%uint(n));}\n"
"string join(const array<string>&in a){string s;for(int i=0;i<a.length();++i){if(i>0)s+=\",\";s+=a[i];}return s;}\n"
"bool by_value(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){++calls;return int64(a)<int64(b);}\n"
"bool by_key_down(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){++calls;return bk<ak;}\n"
"bool chaos(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){++calls;return rnd(2)==0;}\n"
"bool moody(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){++calls;return calls%3==0||(calls%7<3&&ak<bk);}\n"
"bool checked(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){++calls;if(string(a)!=ak||string(b)!=bk)throw(\"mismatch\");return ak<bk;}\n"
// The same keys, in the same order, each once.
"bool same_keys(const dictionary&in d,const array<string>&in before){array<string>@ k=d.keys();if(k.length()!=before.length()||k.length()!=d.length())return false;"
"array<string> a=before;array<string> b=k;a.sort();b.sort();if(join(a)!=join(b))return false;for(int i=0;i<k.length();++i){if(d.index_of(k[i])!=i||d.key_at(i)!=k[i])return false;}return true;}\n";
}

TEST_CASE("the NVGT plugin's additions are registered: the methods, the dictionary_type enum and the dictionary_less funcdef")
{
ScriptFixture fixture;
CHECK(compiles(fixture,"dictionary d;dictionary_type t=d.type_of(\"a\");string n;bool a=d.key_after(\"a\",n);bool b=d.key_before(\"a\",n);bool r=d.rename(\"a\",\"b\");d.sort_keys();d.sort_keys(true);"
"dictionary_less@ f=function(ak,a,bk,b){return ak<bk;};d.sort(f);d.set_sorted(\"k\",1);d.set_sorted(\"k\",int64(1));d.set_sorted(\"k\",1.5);d.set_sorted(\"k\",\"s\");dictionary@ c=d.clone();"
"const dictionary@ cd=d;t=cd.type_of(\"a\");a=cd.key_after(\"a\",n);dictionary@ cc=cd.clone();"));
// Methods that change the dictionary are not const.
for(std::string_view call:{"c.rename(\"a\",\"b\");","c.sort_keys();","c.set_sorted(\"a\",1);","c.sort(null);"}){
CAPTURE(call);
CHECK_FALSE(compiles(fixture,"dictionary d;const dictionary@ c=d;"+std::string(call)));
}
CHECK(value_of(fixture,"return \"\"+int(dt_missing)+\",\"+int(dt_none)+\",\"+int(dt_bool)+\",\"+int(dt_int64)+\",\"+int(dt_double)+\",\"+int(dt_string)+\",\"+int(dt_dictionary)+\",\"+int(dt_array)+\",\"+int(dt_object);")
=="-1,0,1,2,3,4,5,6,7");
}

TEST_CASE("type_of names the kind of every value, null handles included")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d;d.set(\"b\",true);d.set(\"i\",42);d.set(\"u8\",uint8(3));d.set(\"big\",uint64(18446744073709551615));d.set(\"e\",green);d.set(\"f\",1.5f);d.set(\"x\",2.5);d.set(\"s\",\"t\");\n"
"dictionary inner;d.set(\"dv\",inner);d.set(\"dh\",@inner);dictionary@ nd;d.set(\"dn\",@nd);const dictionary@ cd=inner;d.set(\"dc\",@cd);\n"
"array<int> a={1};d.set(\"av\",a);d.set(\"ah\",@a);array<Item@>@ na;d.set(\"an\",@na);array<Item> ai;d.set(\"ai\",ai);array<dictionary@> ad;d.set(\"ad\",ad);\n"
"Item it;d.set(\"o\",it);d.set(\"oh\",@it);Item@ none;d.set(\"on\",@none);d[\"empty\"];d[\"later\"];d[\"later\"]=\"now a string\";\n"
"array<string>@ k=d.keys();string r;for(int i=0;i<k.length();++i)r+=k[i]+\"=\"+int(d.type_of(k[i]))+\" \";\n"
"const dictionary@ c=d;return r+\"missing=\"+int(c.type_of(\"missing\"))+\" \"+(c.type_of(\"x\")==dt_double);",
"enum Color{red,green}\n")
=="b=1 i=2 u8=2 big=2 e=2 f=3 x=3 s=4 dv=5 dh=5 dn=5 dc=5 av=6 ah=6 an=6 ai=6 ad=6 o=7 oh=7 on=7 empty=0 later=4 missing=-1 true");
}

TEST_CASE("key_after and key_before give a key's neighbours, and an empty string at either end or for a missing key")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d={{\"a\",1},{\"b\",2},{\"c\",3}};\n"
"string r=after(d,\"a\")+\",\"+after(d,\"c\")+\",\"+before(d,\"c\")+\",\"+before(d,\"a\")+\",\"+after(d,\"zz\")+\",\"+before(d,\"zz\")+\"|\";\n"
"d.move(\"a\",2);d.remove(\"b\");d.set(\"b\",4);r+=show(d)+\":\"+after(d,\"c\")+\",\"+before(d,\"c\")+\",\"+after(d,\"a\")+\",\"+before(d,\"b\")+\"|\";\n"
"dictionary one={{\"k\",1}};dictionary none;r+=after(one,\"k\")+\",\"+before(one,\"k\")+\",\"+after(none,\"\")+\"|\";\n"
// A walk by key_after from the first key visits keys() in order; one by key_before from the last visits it backwards.
"dictionary w;for(int i=0;i<50;++i)w.set(\"w\"+(i*37%50),i);w.move(\"w3\",10);string forward=w.key_at(0);string at=forward;while(w.key_after(at,at))forward+=\",\"+at;\n"
"at=w.key_at(w.length()-1);array<string> back={at};while(w.key_before(at,at))back.insert_at(0,at);\n"
"array<string>@ k=w.keys();return r+(forward==join(k))+\",\"+(join(back)==join(k))+\",\"+after(w,k[0]);",
"string join(const array<string>&in a){string s;for(int i=0;i<a.length();++i){if(i>0)s+=\",\";s+=a[i];}return s;}\n"
"string after(const dictionary&in d,const string&in k){string n=\"x\";bool found=d.key_after(k,n);return found+\":\"+n;}\n"
"string before(const dictionary&in d,const string&in k){string n=\"x\";bool found=d.key_before(k,n);return found+\":\"+n;}\n")
=="true:b,false:,true:b,false:,false:,false:|c,a,b:true:a,false:,true:b,true:a|false:,false:,false:|true,true,true:w37");
}

TEST_CASE("rename checks a missing key, the same name and a taken name in that order, and keeps the value and the place")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d={{\"a\",1},{\"b\",2},{\"c\",3}};string r;\n"
"r+=d.rename(\"x\",\"y\")+\",\"+d.rename(\"x\",\"a\")+\",\"+d.rename(\"b\",\"b\")+\",\"+d.rename(\"b\",\"c\")+\",\"+d.rename(\"b\",\"B\")+\"|\";\n"
"r+=show(d)+\",\"+int(d[\"B\"])+\",\"+d.exists(\"b\")+\",\"+d.index_of(\"B\")+\"|\";\n"
"string long_name;for(int i=0;i<40;++i)long_name+=\"\xC5\x9F\";r+=d.rename(\"B\",long_name)+\",\"+d.index_of(long_name)+\",\"+int(d[long_name])+\",\"+d.rename(long_name,\"\xC4\xB1\")+\",\"+show(d)+\",\"+d.exists(long_name)+\"|\";\n"
"r+=d.rename(\"a\",\"\")+\",\"+show(d)+\",\"+int(d[\"\"])+\",\"+d.rename(\"\",\"a\");\n"
"return r;")
=="false,false,true,false,true|a,B,c,2,false,1|true,1,2,true,a,\xC4\xB1,c,false|true,,\xC4\xB1,c,1,true");
// Thousands of renames against a model: every key renamed once and half of them back, values and order kept, the index
// consistent (each old name gone, each new name found).
CHECK(value_of(fixture,
"dictionary d;array<int> m;for(int i=0;i<3000;++i){d.set(\"k\"+i,i);m.insert_last(i);}d.move(\"k7\",2000);m.remove_at(7);m.insert_at(2000,7);\n"
"for(int i=0;i<3000;++i){if(!d.rename(\"k\"+i,\"renamed key number \"+i))return \"rename \"+i;}\n"
"for(int i=0;i<3000;i+=2){if(!d.rename(\"renamed key number \"+i,\"k\"+i))return \"back \"+i;}\n"
"for(int i=0;i<3000;++i){string now=i%2==0?\"k\"+i:\"renamed key number \"+i;string old=i%2==0?\"renamed key number \"+i:\"k\"+i;if(!d.exists(now)||d.exists(old)||int(d[now])!=i)return \"key \"+i;}\n"
"for(int i=0;i<m.length();++i){int n=m[i];string now=n%2==0?\"k\"+n:\"renamed key number \"+n;if(d.key_at(i)!=now)return \"order \"+i;}\n"
"return \"ok \"+d.length();")
=="ok 3000");
}

TEST_CASE("sort_keys orders the keys by their bytes, does nothing to sorted keys, and with nested reaches every dictionary once")
{
ScriptFixture fixture;
// Unsigned byte order: upper case before lower case, a prefix before its longer keys, bytes from 0x80 (Turkish letters) last;
// keys sharing their first 8 bytes compare by the bytes after them; the empty key first. The same order as array<string>'s sort().
CHECK(value_of(fixture,
"dictionary d;array<string> keys={\"b\",\"a\",\"\xC3\xA7\",\"Z\",\"aa\",\"ab\",\"A\",\"\",\"a b\",\"same_prefix_2\",\"same_prefix_10\",\"same_prefix_1\",\"same_pre\",\"same_prefix\",\"ab\\x00\",\"ab\\x01\",\"\xC4\xB1\",\"z\"};\n"
"for(int i=0;i<keys.length();++i)d.set(keys[i],i);d.sort_keys();keys.sort();string expected;for(int i=0;i<keys.length();++i){if(i>0)expected+=\",\";expected+=keys[i];}\n"
"bool values=true;for(int i=0;i<keys.length();++i){if(d.key_at(i)!=keys[i])values=false;}\n"
"return (show(d)==expected)+\",\"+values+\",\"+show(d);")
=="true,true,,A,Z,a,a b,aa,ab,ab"+std::string("\0",1)+",ab\x01,b,same_pre,same_prefix,same_prefix_1,same_prefix_10,same_prefix_2,z,\xC3\xA7,\xC4\xB1");
// The values stay with their keys; sorted keys stay as they are; 0, 1 and 2 keys.
CHECK(value_of(fixture,
"dictionary d={{\"c\",3},{\"a\",1},{\"b\",2}};d.sort_keys();string r=show(d)+\":\"+int(d[\"a\"])+int(d[\"b\"])+int(d[\"c\"])+\"|\";d.sort_keys();r+=show(d)+\"|\";\n"
"dictionary e;e.sort_keys();dictionary one={{\"x\",1}};one.sort_keys(true);dictionary two={{\"y\",1},{\"x\",2}};two.sort_keys();return r+show(e)+\",\"+show(one)+\",\"+show(two);")
=="a,b,c:123|a,b,c|,x,x,y");
// nested: through handles, values held by value, array<dictionary@> (null elements included) and array<dictionary>, through
// cycles; without it only the dictionary itself.
const std::string build=
"dictionary root={{\"z\",1},{\"a\",2}};dictionary@ child=dictionary();child.set(\"y\",1);child.set(\"b\",2);root.set(\"child\",@child);child.set(\"parent\",@root);child.set(\"self\",@child);\n"
"array<dictionary@> list={dictionary(),null,child};list[0].set(\"q\",1);list[0].set(\"c\",2);root.set(\"list\",@list);\n"
"array<dictionary> vals(2);vals[0].set(\"n\",1);vals[0].set(\"m\",2);root.set(\"vals\",@vals);dictionary byvalue={{\"k\",1},{\"j\",2}};root.set(\"byvalue\",byvalue);\n"
"dictionary@ deep=dictionary();deep.set(\"2\",1);deep.set(\"1\",1);dictionary@ holder=dictionary();holder.set(\"deep\",@deep);list[0].set(\"holder\",@holder);\n";
CHECK(value_of(fixture,build+
"root.sort_keys(true);return show(root)+\"|\"+show(child)+\"|\"+show(list[0])+\"|\"+show(vals[0])+\"|\"+show(cast<dictionary>(root[\"byvalue\"]))+\"|\"+show(deep)+\"|\"+show(holder);")
=="a,byvalue,child,list,vals,z|b,parent,self,y|c,holder,q|m,n|j,k|1,2|deep");
CHECK(value_of(fixture,build+
"root.sort_keys();return show(root)+\"|\"+show(child)+\"|\"+show(list[0])+\"|\"+show(vals[0]);")
=="a,byvalue,child,list,vals,z|y,b,parent,self|q,c,holder|n,m");
// nested never goes through a const handle: a const dictionary@ value, an array<const dictionary@>, a const handle to an array.
CHECK(value_of(fixture,
"dictionary root={{\"z\",1},{\"a\",2}};dictionary@ inner=dictionary();inner.set(\"y\",1);inner.set(\"x\",2);const dictionary@ ci=inner;root.set(\"ci\",@ci);\n"
"dictionary@ listed=dictionary();listed.set(\"q\",1);listed.set(\"p\",2);array<const dictionary@> cl={listed};root.set(\"cl\",@cl);\n"
"dictionary@ held=dictionary();held.set(\"w\",1);held.set(\"v\",2);array<dictionary@> hl={held};const array<dictionary@>@ chl=hl;root.set(\"chl\",@chl);\n"
"root.sort_keys(true);return show(root)+\"|\"+show(inner)+\"|\"+show(listed)+\"|\"+show(held);")
=="a,chl,ci,cl,z|y,x|q,p|w,v");
}

TEST_CASE("sort_keys and a sort that keeps the order change nothing, not even the generation, when the keys are sorted")
{
ScriptFixture fixture;
REQUIRE(fixture.run("dictionary@ make(){dictionary@ d=dictionary();for(int i=0;i<100;++i)d.set(\"k\"+(1000+i),i);return d;}\n"
"bool by_key(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){return ak<bk;}","dictionary@ make()")==asEXECUTION_FINISHED);
auto* dictionary=static_cast<zodiac::Dictionary*>(fixture.context->GetReturnObject());
REQUIRE(dictionary!=nullptr);
dictionary->add_ref();
fixture.release_context();
const std::uint64_t before=zodiac::DictionaryTestAccess::generation(*dictionary);
dictionary->sort_keys(false);
dictionary->sort_keys(true);
CHECK(zodiac::DictionaryTestAccess::generation(*dictionary)==before);
// A sort by a comparison that leaves the order as it is changes nothing either (Task 16).
asIScriptFunction* by_key=fixture.engine->GetModule("test")->GetFunctionByDecl("bool by_key(const string &in,const dictionary_value &in,const string &in,const dictionary_value &in)");
REQUIRE(by_key!=nullptr);
dictionary->sort(by_key);
CHECK(zodiac::DictionaryTestAccess::generation(*dictionary)==before);
CHECK(dictionary->move(zodiac::String("k1000"),5));
const std::uint64_t moved=zodiac::DictionaryTestAccess::generation(*dictionary);
CHECK(moved!=before);
dictionary->sort_keys(false);
CHECK(zodiac::DictionaryTestAccess::generation(*dictionary)!=moved);
CHECK(*dictionary->key_at(0)==zodiac::String("k1000"));
dictionary->release();
}

TEST_CASE("sort is a stable merge sort by the comparison, and a sorted dictionary costs length()-1 calls")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d={{\"a\",2},{\"b\",1},{\"c\",2},{\"d\",1},{\"e\",0}};d.sort(@by_value);string r=show(d)+\"|\";d.sort(@by_key_down);r+=show(d)+\"|\";\n"
"dictionary s;for(int i=0;i<100;++i)s.set(\"s\"+i,i);calls=0;s.sort(@by_value);r+=calls+\",\";calls=0;s.sort(@by_key_down);int down=calls;calls=0;s.sort(@by_key_down);r+=calls+\"|\";\n"
"dictionary e;e.sort(@by_value);dictionary one={{\"x\",1}};calls=0;one.sort(@by_value);r+=show(e)+\",\"+show(one)+\",\"+calls+\"|\";\n"
"dictionary_less@ lambda=function(ak,a,bk,b){return double(a)>double(b);};dictionary f={{\"p\",1.5},{\"q\",2.5},{\"r\",0.5}};f.sort(lambda);r+=show(f)+\"|\";\n"
"Sorter sorter;sorter.down=true;dictionary g={{\"x\",1},{\"y\",3},{\"z\",2}};g.sort(dictionary_less(sorter.less));r+=show(g)+\",\"+sorter.used;\n"
"return r;",
std::string(sort_globals)+"class Sorter{bool down;int used=0;bool less(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){++used;return down?int64(a)>int64(b):int64(a)<int64(b);}}\n")
=="e,b,d,a,c|e,d,c,b,a|99,99|,x,0|q,p,r|y,z,x,4");
// 2000 random values against array<string>'s stable sort by the same comparison; the comparison sees each key with its own value.
CHECK(value_of(fixture,
"for(int i=0;i<2000;++i)model.set(\"k\"+i,int64(rnd(300)));array<string> m=model.keys();\n"
"m.sort(function(x,y){return int64(model[x])<int64(model[y]);});\n"
"calls=0;model.sort(@by_value);if(show(model)!=join(m))return \"order\";string r=\"ok \"+(calls<2000*11);\n"
"dictionary t;for(int i=0;i<500;++i){string k=\"t\"+rnd(100000);t.set(k,k);}t.sort(@checked);array<string>@ k=t.keys();for(int i=1;i<k.length();++i){if(!(k[i-1]<k[i]))return \"keys\";}\n"
"return r;",
std::string(sort_globals)+"dictionary model;\n")
=="ok true");
}

TEST_CASE("sort with random and stateful comparisons keeps every key exactly once and stays in bounds")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"string r;for(int round=0;round<30;++round){dictionary d;int n=round*37%300;for(int i=0;i<n;++i)d.set(\"k\"+rnd(1000),i);array<string> before=d.keys();\n"
"calls=0;if(round%2==0)d.sort(@chaos);else d.sort(@moody);if(!same_keys(d,before))return \"round \"+round;}\n"
// A comparison that always answers true, and one that always answers false (the order then stays as it was).
"dictionary a;for(int i=0;i<64;++i)a.set(\"a\"+i,i);array<string> before=a.keys();a.sort(function(ak,x,bk,y){return true;});r+=same_keys(a,before)+\",\";\n"
"array<string> now=a.keys();a.sort(function(ak,x,bk,y){return false;});r+=same_keys(a,before)+\",\"+(join(a.keys())==join(now));\n"
"return r;",
sort_globals)
=="true,true,true");
}

TEST_CASE("a failed sort leaves the dictionary as it was: null, an exception, a suspend and an abort")
{
ScriptFixture fixture;
register_sort_helpers(fixture.engine);
constexpr const char* globals=
"dictionary g;int calls=0;int stop_at=5;int how=0;\n"
"bool failing(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){\n"
"if(++calls==stop_at){if(how==0)throw(\"the comparison failed: \\\"\"+ak+\"\\\"\\nsecond line\");if(how==1)suspend_now();if(how==2)abort_now();}return int64(a)<int64(b);}\n"
"void fill(){g.clear();for(int i=0;i<20;++i)g.set(\"k\"+i,20-i);}\n"
"string order(){return show(g);}\n";
CHECK(value_of(fixture,
"string r;dictionary_less@ none;for(int n=0;n<4;++n){dictionary d;for(int i=0;i<n;++i)d.set(\"k\"+i,i);try{d.sort(none);r+=\"sorted \";}catch{r+=exception_info()+\"|\";}}\n"
"try{g.sort(null);}catch{r+=exception_info()+\"|\";}\n"
"fill();string before=show(g);how=0;calls=0;try{g.sort(@failing);r+=\"sorted|\";}catch{r+=exception_info()+\"|\";}r+=(show(g)==before)+\"|\";\n"
"how=1;calls=0;try{g.sort(@failing);r+=\"sorted|\";}catch{r+=exception_info()+\"|\";}r+=(show(g)==before)+\"|\";\n"
// After a suspended comparison the caller goes on normally, and the next sort works.
"how=9;calls=0;g.sort(@failing);r+=show(g)+\"|\"+calls;\n"
"return r;",globals)
=="the comparison is null|the comparison is null|the comparison is null|the comparison is null|the comparison is null|"
"the comparison failed: \"k9\"\nsecond line|true|the comparison did not finish|true|k19,k18,k17,k16,k15,k14,k13,k12,k11,k10,k9,k8,k7,k6,k5,k4,k3,k2,k1,k0|49");
// An aborted comparison aborts the caller; the dictionary keeps its order.
REQUIRE(fixture.run((std::string(prelude)+globals+"void main(){fill();how=2;g.sort(@failing);g.set(\"after\",1);}").c_str(),"void main()")==asEXECUTION_ABORTED);
CHECK(call_string(fixture,"string order()")=="k0,k1,k2,k3,k4,k5,k6,k7,k8,k9,k10,k11,k12,k13,k14,k15,k16,k17,k18,k19");
}

TEST_CASE("a comparison that throws with live objects inside the caller's try block is cleaned up once")
{
// The comparison runs nested on the caller's context: unpatched, AngelScript would see the caller's try block, clean the throwing
// frame up at once and again when the state is popped, destroying these heap strings twice (cmake/patches/
// angelscript-nested-exception.patch; test_nested_exceptions covers the other nested calls).
ScriptFixture fixture;
CHECK(value_of(fixture,
"string r;for(int round=0;round<40;++round){dictionary d;for(int i=0;i<10;++i)d.set(\"key number \"+i+\" of a round\",i);\n"
"try{d.sort(function(ak,a,bk,b){string first=ak+\" compared with \"+bk;string second=first+\" in a comparison that throws\";if(int64(a)>3)throw(second);return ak<bk;});}\n"
"catch{r+=exception_info().length()+\",\";}string filler=\"a string that lives on the heap, round \"+round;r+=filler.length()+\";\";}\n"
"return r;")
==[]{std::string expected;for(int round=0;round<40;++round)expected+=round<10?"89,40;":"89,41;";return expected;}());
}

TEST_CASE("a sort whose comparison changes the entries fails and leaves the change alone, a remove followed by an insert included")
{
ScriptFixture fixture;
constexpr const char* globals=
"dictionary g;int mode=0;bool fired=false;\n"
"bool by_key_down(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){return bk<ak;}\n"
"bool meddle(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){\n"
"if(!fired){fired=true;\n"
"if(mode==1)g.remove(\"c\");else if(mode==2)g.set(\"new\",9);else if(mode==3){g.remove(\"c\");g.set(\"c\",3);}else if(mode==4){g.remove(\"c\");g.set(\"x\",3);}\n"
"else if(mode==5)g.clear();else if(mode==6)g.rename(\"c\",\"cc\");else if(mode==7)g.move_by(\"e\",1);else if(mode==8)g.set_sorted(\"aa\",1);\n"
"else if(mode==9)g.deserialize(g.serialize());else if(mode==10){dictionary o={{\"o\",1}};g=o;}else if(mode==11)g.sort(@by_key_down);else if(mode==12)g.sort_keys();\n"
"else if(mode==13)g[\"e\"]=100;else if(mode==14)g[\"new_key\"];else if(mode==15)g.move(\"a\",0);else if(mode==16){g.remove(\"zzz\");g.move(\"e\",0);g.move_by(\"a\",1);g.rename(\"c\",\"c\");g.rename(\"c\",\"d\");g.set(\"c\",33);}\n"
"}\n"
"return int64(a)<int64(b);}\n";
CHECK(value_of(fixture,
"string r;for(mode=0;mode<=16;++mode){g.clear();g.set(\"e\",5);g.set(\"d\",4);g.set(\"c\",3);g.set(\"b\",2);g.set(\"a\",1);fired=false;string msg;\n"
"try{g.sort(@meddle);}catch{msg=exception_info();}r+=mode+\":\"+(msg==\"\"?\"sorted\":msg==\"the dictionary changed during sort\"?\"changed\":msg)+\":\"+show(g)+\"\\n\";}\n"
"return r;",globals)
=="0:sorted:a,b,c,d,e\n"
"1:changed:e,d,b,a\n"
"2:changed:e,d,c,b,a,new\n"
"3:changed:e,d,b,a,c\n"
"4:changed:e,d,b,a,x\n"
"5:changed:\n"
"6:changed:e,d,cc,b,a\n"
"7:changed:d,e,c,b,a\n"
"8:changed:aa,e,d,c,b,a\n"
"9:changed:e,d,c,b,a\n"
"10:changed:o\n"
"11:sorted:a,b,c,d,e\n"
"12:changed:a,b,c,d,e\n"
"13:sorted:a,b,c,d,e\n"
"14:changed:e,d,c,b,a,new_key\n"
"15:changed:a,e,d,c,b\n"
"16:sorted:a,b,d,e,c\n");
}

TEST_CASE("a comparison may drop the last reference to the dictionary it sorts")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"@g=dictionary();for(int i=0;i<30;++i)g.set(\"k\"+i,30-i);dictionary@ keep=g;g.sort(@dropper);string r=(g is null)+\",\"+keep.key_at(0)+\"|\";\n"
"@keep=null;@g=dictionary();for(int i=0;i<30;++i)g.set(\"k\"+i,30-i);g.sort(@dropper);return r+(g is null);",
"dictionary@ g;\n"
"bool dropper(const string &in ak,const dictionary_value &in a,const string &in bk,const dictionary_value &in b){@g=null;return int64(a)<int64(b);}\n")
=="true,k29|true");
}

TEST_CASE("set_sorted keeps a sorted dictionary sorted, replaces values in place, and in an unsorted one inserts before the first later key")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary d;string expected;for(int i=0;i<1000;++i){d.set_sorted(pad(i),i);if(i>0)expected+=\",\";expected+=pad(i);}string r=d.length()+\",\"+(show(d)==expected)+\",\"+int(d[pad(999)])+\"|\";\n"
"dictionary e;for(int i=0;i<600;++i)e.set_sorted(\"r\"+rnd(5000),i);array<string>@ ek=e.keys();bool ok=true;for(int i=1;i<ek.length();++i){if(!(ek[i-1]<ek[i]))ok=false;}r+=ok+\"|\";\n"
"dictionary f={{\"b\",1},{\"a\",2}};f.set_sorted(\"b\",5);r+=show(f)+\":\"+int(f[\"b\"])+\"|\";\n"
"dictionary u={{\"z\",1},{\"a\",2}};u.set_sorted(\"m\",3);r+=show(u)+\";\";u.set_sorted(\"zz\",4);r+=show(u)+\";\";u.set_sorted(\"b\",5);r+=show(u)+\"|\";\n"
"dictionary o;o.set_sorted(\"c\",int64(3));o.set_sorted(\"a\",1.5);o.set_sorted(\"b\",\"two\");Item it(4);o.set_sorted(\"d\",@it);\n"
"r+=show(o)+\":\"+int64(o[\"c\"])+\",\"+double(o[\"a\"])+\",\"+string(o[\"b\"])+\",\"+(cast<Item>(o[\"d\"]) is it);\n"
"return r;",
"uint seed=99;int rnd(int n){seed=seed*1103515245+12345;return int((seed>>8)%uint(n));}\n"
"string pad(int i){return \"p\"+(i<10?\"000\":i<100?\"00\":i<1000?\"0\":\"\")+i;}\n")
=="1000,true,999|true|b,a:5|m,z,a;m,z,a,zz;b,m,z,a,zz|a,b,c,d:3,1.5,two,true");
// Against a model of the plugin's rule (before the first key from the front that sorts after the new one) while other changes
// come in between: set at the back, removes, moves, renames and sort_keys, so the remembered largest key is checked as it goes
// stale.
CHECK(value_of(fixture,"return run();",
"uint seed=7;int rnd(int n){seed=seed*1103515245+12345;return int((seed>>8)%uint(n));}\n"
"string join(const array<string>&in a){string s;for(int i=0;i<a.length();++i){if(i>0)s+=\",\";s+=a[i];}return s;}\n"
"string run(){dictionary d;array<string> m;\n"
"for(int step=0;step<4000;++step){int kind=rnd(12);string k=\"s\"+rnd(300);\n"
"if(kind<6){int at=m.find(k);if(at<0){at=m.length();for(int i=0;i<m.length();++i){if(k<m[i]){at=i;break;}}m.insert_at(at,k);}d.set_sorted(k,step);if(int(d[k])!=step)return \"value \"+step;}\n"
"else if(kind==6){if(m.find(k)<0){d.set(k,step);m.insert_last(k);}}\n"
"else if(kind==7&&m.length()>0){int at=rnd(m.length());d.remove(m[at]);m.remove_at(at);}\n"
"else if(kind==8&&m.length()>1){int at=rnd(m.length());int to=rnd(m.length());string moved=m[at];d.move(moved,to);m.remove_at(at);m.insert_at(to,moved);}\n"
"else if(kind==9&&m.length()>0){int at=rnd(m.length());if(m.find(k)<0){d.rename(m[at],k);m[at]=k;}}\n"
"else if(kind==10&&rnd(30)==0){d.sort_keys();m.sort();}\n"
"else if(kind==11&&rnd(50)==0){d.clear();m.resize(0);}\n"
"if(step%5==0&&show(d)!=join(m))return \"step \"+step;}\n"
"return show(d)==join(m)?\"ok\":\"end\";}\n")
=="ok");
}

TEST_CASE("clone is a deep copy that keeps shared and cyclic structure, shares other handles and copies other objects")
{
ScriptFixture fixture;
CHECK(value_of(fixture,
"dictionary@ d=dictionary();d.set(\"n\",1);d.set(\"s\",\"text\");d.set(\"f\",2.5);d.set(\"b\",true);d[\"empty\"];\n"
"dictionary@ shared=dictionary();shared.set(\"x\",1);d.set(\"one\",@shared);d.set(\"two\",@shared);d.set(\"self\",@d);shared.set(\"back\",@d);dictionary@ nothing;d.set(\"null\",@nothing);\n"
"dictionary byvalue={{\"v\",1}};d.set(\"byvalue\",byvalue);\n"
"array<int> nums={1,2,3};d.set(\"nums\",@nums);d.set(\"nums_again\",@nums);d.set(\"nums_copy\",nums);array<string> words={\"a\",\"b\"};d.set(\"words\",@words);array<int>@ no_nums;d.set(\"no_nums\",@no_nums);\n"
"array<dictionary@> list={shared,null};d.set(\"list\",@list);array<dictionary> vals(2);vals[0].set(\"k\",1);d.set(\"vals\",@vals);@d[\"val0\"]=vals[0];\n"
"Item it(5);d.set(\"handle\",@it);d.set(\"object\",it);array<Item@> items={it};d.set(\"items\",@items);\n"
"dictionary@ c=d.clone();\n"
"string r=show(c)+\"|\"+(c !is d)+\",\"+(cast<dictionary>(c[\"self\"]) is c)+\",\";\n"
"dictionary@ one=cast<dictionary>(c[\"one\"]);r+=(one is cast<dictionary>(c[\"two\"]))+\",\"+(one !is shared)+\",\"+(cast<dictionary>(one[\"back\"]) is c)+\",\"+(cast<dictionary>(c[\"null\"]) is null)+\",\"+c.type_of(\"null\")+\",\";\n"
"dictionary@ bv=cast<dictionary>(c[\"byvalue\"]);r+=(bv !is cast<dictionary>(d[\"byvalue\"]))+\",\"+int(bv[\"v\"])+\"|\";\n"
"array<dictionary@>@ l=cast<array<dictionary@>>(c[\"list\"]);r+=(l !is list)+\",\"+(l[0] is one)+\",\"+(l[1] is null)+\",\";\n"
"array<dictionary>@ v=cast<array<dictionary>>(c[\"vals\"]);dictionary@ v0=v[0];dictionary@ o0=vals[0];r+=(v !is vals)+\",\"+(v0 is cast<dictionary>(c[\"val0\"]))+\",\"+(v0 !is o0)+\",\"+v[0].length()+v[1].length()+\"|\";\n"
"array<int>@ cn=cast<array<int>>(c[\"nums\"]);r+=(cn !is nums)+\",\"+(cn is cast<array<int>>(c[\"nums_again\"]))+\",\"+(cast<array<int>>(c[\"nums_copy\"]) !is cn)+\",\"+(cast<array<int>>(c[\"no_nums\"]) is null)+\",\"+c.type_of(\"no_nums\")+\",\";\n"
"cn[0]=100;array<string>@ cw=cast<array<string>>(c[\"words\"]);cw[1]=\"changed\";r+=nums[0]+\",\"+words[1]+\",\"+cn.length()+cw[0]+\"|\";\n"
"Item@ co=cast<Item>(c[\"object\"]);r+=(cast<Item>(c[\"handle\"]) is it)+\",\"+(co !is cast<Item>(d[\"object\"]))+\",\"+co.v+\",\"+(cast<array<Item@>>(c[\"items\"]) is items)+\"|\";\n"
"one.set(\"x\",2);v[0].set(\"k\",9);r+=int(shared[\"x\"])+\",\"+int(vals[0][\"k\"])+\",\"+int(c[\"n\"])+string(c[\"s\"])+double(c[\"f\"])+bool(c[\"b\"])+int(c.type_of(\"empty\"))+\"|\";\n"
// A serializable dictionary's clone writes the same text; a long chain clones without recursion; an empty one clones empty.
"dictionary e={{\"a\",1},{\"t\",\"x\\ny\"}};dictionary inner={{\"q\",2.5}};e.set(\"in\",@inner);array<dictionary@> ds={inner,null};e.set(\"ds\",ds);array<dictionary> dv(2);dv[1].set(\"z\",true);e.set(\"dv\",dv);array<uint8> bytes={0,255};e.set(\"bytes\",bytes);\n"
"r+=(e.clone().serialize()==e.serialize())+\",\";\n"
"dictionary chain;dictionary@ at=chain;for(int i=0;i<5000;++i){dictionary@ next=dictionary();at.set(\"next\",@next);@at=next;}at.set(\"leaf\",7);\n"
"dictionary@ cc=chain.clone();int depth=0;@at=cc;while(at.exists(\"next\")){@at=cast<dictionary>(at[\"next\"]);++depth;}r+=depth+\",\"+int(at[\"leaf\"])+\",\";\n"
"dictionary empty;dictionary@ ce=empty.clone();const dictionary@ constant=e;r+=ce.length()+\",\"+(ce !is empty)+\",\"+constant.clone().length();\n"
"return r;")
=="n,s,f,b,empty,one,two,self,null,byvalue,nums,nums_again,nums_copy,words,no_nums,list,vals,val0,handle,object,items|true,true,"
"true,true,true,true,5,true,1|true,true,true,true,true,true,10|true,true,true,true,6,1,b,3a|true,true,5,true|1,1,1text2.5true0|"
"true,5000,7,0,true,6");
}

TEST_CASE("a failed clone throws, returns null and leaves nothing for the garbage collector; a clone registers only its own objects")
{
ScriptFixture fixture;
// Without the collector's automatic steps its object count shows exactly what each clone registered.
REQUIRE(fixture.engine->SetEngineProperty(asEP_AUTO_GARBAGE_COLLECT,false)>=0);
register_sort_helpers(fixture.engine);
REQUIRE(fixture.engine->RegisterObjectType("box",0,asOBJ_REF)>=0);
REQUIRE(fixture.engine->RegisterObjectBehaviour("box",asBEHAVE_FACTORY,"box@ f()",asFUNCTION(box_factory),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterObjectBehaviour("box",asBEHAVE_FACTORY,"box@ f(const box &in)",asFUNCTION(box_copy),asCALL_CDECL)>=0);
REQUIRE(fixture.engine->RegisterObjectBehaviour("box",asBEHAVE_ADDREF,"void f()",asFUNCTION(box_add_ref),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(fixture.engine->RegisterObjectBehaviour("box",asBEHAVE_RELEASE,"void f()",asFUNCTION(box_release),asCALL_CDECL_OBJLAST)>=0);
REQUIRE(fixture.engine->RegisterObjectProperty("box","int value",asOFFSET(TestBox,value))>=0);
REQUIRE(fixture.engine->RegisterGlobalFunction("void set_box_copy_fails(bool)",asFUNCTION(set_box_copy_fails),asCALL_CDECL)>=0);
g_boxes=0;
g_box_copy_fails=false;
CHECK(value_of(fixture,
// 6 dictionaries (the root, child, the 3 elements of vals and the new one in hs) and 2 arrays of dictionaries are registered;
// the flat arrays are not garbage collected.
"dictionary root;dictionary child;root.set(\"child\",@child);array<dictionary> vals(3);root.set(\"vals\",@vals);array<dictionary@> hs={vals[0],dictionary()};root.set(\"hs\",@hs);\n"
"array<int> flat={1};root.set(\"flat\",@flat);array<string> words={\"w\"};root.set(\"words\",words);\n"
"uint before=gc_objects();dictionary@ c=root.clone();uint added=gc_objects()-before;string r=added+\"|\";\n"
// A copy that fails without an exception of its own, after phase one made the nested dictionaries: nothing reaches the collector.
"box b;b.value=3;dictionary failing;failing.set(\"nested\",@root);failing.set(\"box\",b);dictionary inner;inner.set(\"deep\",dictionary());failing.set(\"inner\",inner);\n"
"dictionary@ f;string message;set_box_copy_fails(true);before=gc_objects();try{@f=failing.clone();}catch{message=exception_info();}set_box_copy_fails(false);\n"
"r+=message+\",\"+(f is null)+\",\"+(gc_objects()-before)+\",\"+failing.length()+\"|\";\n"
// A copy constructor that throws: its own exception stays.
"Fragile frail;dictionary fd;fd.set(\"frail\",frail);fd.set(\"more\",dictionary());fail_copies=true;before=gc_objects();try{@f=fd.clone();}catch{message=exception_info();}fail_copies=false;\n"
"r+=message+\",\"+(f is null)+\",\"+(gc_objects()-before)+\"|\";\n"
"set_box_copy_fails(false);dictionary@ ok=failing.clone();box@ copied=cast<box>(ok[\"box\"]);r+=copied.value+\",\"+(copied !is cast<box>(failing[\"box\"]));\n"
"return r;",
"bool fail_copies=false;\n"
"class Fragile{int v=1;Fragile(){}Fragile(const Fragile&in o){if(fail_copies)throw(\"no copies today\");v=o.v;}}\n")
=="8|cannot copy a value of type box,true,0,3|An exception occurred in a nested call,true,0|3,true");
fixture.release_context();
REQUIRE(fixture.engine->GarbageCollect(asGC_FULL_CYCLE)>=0);
asUINT live=1;
fixture.engine->GetGCStatistics(&live);
CHECK(live==0);
CHECK(g_boxes==0);
}

TEST_CASE("script code that a method of a dictionary runs may drop the last handle to the dictionary")
{
// The method went on with a destroyed dictionary (AddressSanitizer sees it in CI). The collector holds each dictionary too, so it is asked to let go.
ScriptFixture fixture;
REQUIRE(fixture.engine->RegisterGlobalFunction("void collect()",asFUNCTION(+[](){asGetActiveContext()->GetEngine()->GarbageCollect(asGC_FULL_CYCLE);}),asCALL_CDECL)>=0);
const std::string declarations=R"(
bool armed=false;dictionary@ table;dictionary@ other;
final class thing{string name="a name that does not fit into the string itself";
thing(){}thing(const thing&in o){drop();name=o.name;}~thing(){drop();}thing& opAssign(const thing&in o){drop();name=o.name;return this;}
}
bool less(const string&in a_key,const dictionary_value&in a,const string&in b_key,const dictionary_value&in b){drop();return a_key<b_key;}
void drop(){if(armed){armed=false;@table=null;@other=null;collect();}}
void fill(){@table=dictionary();@other=dictionary();for(int i=0;i<20;++i){table["k"+i]=thing();other["o"+i]=thing();}}
)";
for(const std::string code:{"table.set(\"k1\",seven);","table.set(\"new\",seven);","table[\"k1\"]=seven;","table[\"new\"]=seven;","table.set_sorted(\"k1\",seven);","table.set_sorted(\"new\",seven);",
"table.set(\"k1\",1);","table[\"k1\"]=1;","table.set_sorted(\"k1\",1);","table.set(\"k1\",2.5);","table.set(\"k1\",\"text\");",
"table.remove(\"k1\");","table.clear();","table=other;","table.deserialize(\"zodiac-dictionary 1\\nint64 \\\"a\\\" 1\\n\");","table.sort(less);",
"dictionary@ copy=table.clone();","dictionary copy=table;","thing value;table.get(\"k1\",value);","table[\"k2\"]=table[\"k1\"];"}){
CAPTURE(code);
CHECK(value_of(fixture,"fill();thing seven;armed=true;"+code+"return \"\"+(table is null)+armed;",declarations)=="truefalse");
}
// It can also fail after that. The value that get could not copy is the default one then.
const std::string failing=R"(
bool armed=false;dictionary@ table;
final class thing{string name="a name that does not fit into the string itself";thing(){}thing(const thing&in o){drop();}~thing(){}thing& opAssign(const thing&in o){drop();return this;}}
bool less(const string&in a_key,const dictionary_value&in a,const string&in b_key,const dictionary_value&in b){drop();return a_key<b_key;}
void drop(){if(armed){armed=false;@table=null;collect();throw("failed");}}
void fill(){@table=dictionary();for(int i=0;i<20;++i)table["k"+i]=thing();}
)";
for(const std::string code:{"table.get(\"k1\",seven);","table.get(\"k1\",value);","table.get(\"row\",row);",
"table.set(\"k1\",seven);","table[\"k1\"]=seven;","table.set_sorted(\"k1\",seven);","table.sort(less);","dictionary@ copy=table.clone();","dictionary copy=table;","table[\"k2\"]=table[\"k1\"];"}){
CAPTURE(code);
CHECK(value_of(fixture,"fill();thing seven;dictionary_value value;array<thing> row={seven};table[\"row\"]=row;armed=true;try{"+code+"return \"not failed\";}catch{}return \"\"+(table is null)+armed;",failing)=="truefalse");
}
}
