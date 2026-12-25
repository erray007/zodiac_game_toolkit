// Tests the pack format, PackStorage and the script pack object (src/core/pack/pack_format.hpp, pack_storage.hpp, the pack object
// of src/core/vfs/files.hpp; spec 8.2, 8.3 and 9 of the library-and-packs design):
// - entries at the chunk edges (Review Focus 3) and an index entry past 4 GiB through the encoder;
// - the security tests of spec 9: a wrong key, every byte of a flushed pack flipped, the same plaintext in two packs, a known OGG
//   header, and crafted key derivation settings;
// - a pack inside a window of a larger file, the registry, deletion markers, metadata, a reader across compact, wasted bytes,
//   crash truncation (spec 8.3);
// - the nonce rule: new ids for a replacement, a re-add and after a recovery, a fresh nonce for every index, and (in a
//   ZODIAC_TEST_HOOKS tree) no (file key, nonce) pair sealed twice in a stress run;
// - a create's temporary name: a crash's leftover, a create in progress, something that is no file, and (Windows) a name that
//   is delete pending;
// - the script pack object through ScriptFixture's Vfs.
// The C++ tests use 64 KiB, 1 pass Argon2id or raw keys for speed; the script tests use the defaults, at most three key
// derivations each.
#include "script_fixture.hpp"
#include <core/pack/crypto.hpp>
#include <core/pack/pack_format.hpp>
#include <core/pack/pack_storage.hpp>
#include <core/path_utf8.hpp>
#include <core/vfs/vfs.hpp>
#include <platform/file.hpp>
#include <platform/process.hpp>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace pack=zodiac::pack;
namespace crypto=zodiac::crypto;
namespace fs=std::filesystem;
using zodiac::vfs::EntryKind;
using zodiac::vfs::FileError;
using zodiac_test::ScriptFixture;

namespace {
const pack::PackOptions kFast{64,1,16};

// A folder of its own, removed at the end.
struct TempDir{
fs::path path;
TempDir():path(zodiac_test::unique_temp_folder())
{
fs::create_directories(path);
}
~TempDir()
{
std::error_code error;
fs::remove_all(path,error);
}
TempDir(const TempDir&)=delete;
TempDir& operator=(const TempDir&)=delete;
};

crypto::Key test_key(std::uint8_t seed)
{
crypto::Key key;
for(std::size_t i=0;i<key.size();++i)key[i]=static_cast<std::uint8_t>(seed+i*7);
return key;
}
std::span<const std::byte> span_of(std::string_view text)
{
return {reinterpret_cast<const std::byte*>(text.data()),text.size()};
}
std::span<std::byte> writable(std::string& text)
{
return {reinterpret_cast<std::byte*>(text.data()),text.size()};
}
// size pseudo-random bytes of a seed.
std::string data_of(std::size_t size,std::uint64_t seed)
{
std::mt19937_64 random(seed);
std::string bytes(size,'\0');
for(char& c:bytes)c=static_cast<char>(random()>>56);
return bytes;
}
std::string file_bytes(const fs::path& path)
{
std::ifstream in(path,std::ios::binary);
REQUIRE(in.good());
return std::string(std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>());
}
void put_bytes(const fs::path& path,std::string_view bytes)
{
fs::create_directories(path.parent_path());
std::ofstream out(path,std::ios::binary|std::ios::trunc);
out.write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
REQUIRE(out.good());
}
std::shared_ptr<pack::PackStorage> make(const fs::path& path,const pack::KeySource& key,const pack::PackOptions& options=kFast)
{
auto storage=pack::PackStorage::open(path,key,true,options);
REQUIRE_MESSAGE(storage,(storage?std::string():storage.error().failure.message));
return std::move(*storage);
}
std::shared_ptr<pack::PackStorage> reopen(const fs::path& path,const pack::KeySource& key,std::optional<pack::PackLocation> window={})
{
auto storage=pack::PackStorage::open(path,key,false,{},window);
REQUIRE_MESSAGE(storage,(storage?std::string():storage.error().failure.message+" / "+std::string(zodiac::vfs::reason_text(storage.error().failure.code))));
return std::move(*storage);
}
// The text of a failed open: the pack's own text, else the reason.
std::string open_error(const fs::path& path,const pack::KeySource& key,std::optional<pack::PackLocation> window={})
{
auto storage=pack::PackStorage::open(path,key,false,{},window);
REQUIRE_FALSE(storage);
const zodiac::vfs::Failure& failure=storage.error().failure;
return failure.message.empty()?std::string(zodiac::vfs::reason_text(failure.code)):failure.message;
}
void add(pack::PackStorage& storage,std::string_view name,std::string_view bytes)
{
REQUIRE(storage.add(name,span_of(bytes),0));
}
std::expected<std::string,FileError> read_entry(const pack::PackStorage& storage,std::string_view name)
{
auto reader=storage.open_reader(name);
if(!reader)return std::unexpected(reader.error());
std::string bytes(static_cast<std::size_t>((*reader)->size()),'\0');
std::size_t done=0;
while(done<bytes.size()){
const std::int64_t got=(*reader)->read_at(done,writable(bytes).subspan(done));
if(got<0)return std::unexpected(zodiac::vfs::read_error(got));
if(got==0)break;
done+=static_cast<std::size_t>(got);
}
bytes.resize(done);
return bytes;
}
std::string read_ok(const pack::PackStorage& storage,std::string_view name)
{
auto bytes=read_entry(storage,name);
INFO(name);
REQUIRE(bytes);
return *bytes;
}
std::span<const std::byte,pack::kHeaderSize> header_span(const std::string& file)
{
return std::span<const std::byte,pack::kHeaderSize>(reinterpret_cast<const std::byte*>(file.data()),pack::kHeaderSize);
}
std::span<const std::byte,pack::kFooterSize> footer_span(const std::string& file,std::size_t at)
{
return std::span<const std::byte,pack::kFooterSize>(reinterpret_cast<const std::byte*>(file.data()+at),pack::kFooterSize);
}
// The index the complete footer at the end of file names, opened with raw key key.
pack::Index index_of(const std::string& file,const crypto::Key& key)
{
REQUIRE(file.size()>=pack::kHeaderSize+pack::kMinIndexLength+pack::kFooterSize);
const auto header=pack::decode_header(header_span(file));
REQUIRE(header);
crypto::Key derived;
crypto::derive_file_key(key,header->salt,derived);
crypto::Key file_key;
crypto::derive_index_key(derived,file_key);
pack::Footer footer;
REQUIRE(pack::inspect_footer(footer_span(file,file.size()-pack::kFooterSize),file.size()-pack::kFooterSize,footer)==pack::FooterState::complete);
std::string plain=file.substr(static_cast<std::size_t>(footer.index_offset),static_cast<std::size_t>(footer.index_length-pack::kTagSize));
crypto::Tag tag;
std::memcpy(tag.data(),file.data()+footer.index_offset+plain.size(),tag.size());
REQUIRE(crypto::open(file_key,footer.nonce,header_span(file),span_of(plain),tag,writable(plain)));
auto index=pack::decode_index(span_of(plain));
REQUIRE(index);
return std::move(*index);
}
pack::IndexEntry entry_of(const pack::Index& index,std::string_view name)
{
for(const pack::IndexEntry& entry:index.entries)if(entry.name==name)return entry;
FAIL("no entry "<<name);
return {};
}
// The nonces of every complete footer in file.
std::vector<crypto::Nonce> footer_nonces(const std::string& file)
{
std::vector<crypto::Nonce> nonces;
for(std::size_t at=file.find(pack::kFooterMagic);at!=std::string::npos;at=file.find(pack::kFooterMagic,at+1)){
if(at+pack::kFooterMagic.size()<pack::kFooterSize)continue;
const std::size_t start=at+pack::kFooterMagic.size()-pack::kFooterSize;
pack::Footer footer;
if(pack::inspect_footer(footer_span(file,start),start,footer)==pack::FooterState::complete)nonces.push_back(footer.nonce);
}
return nonces;
}
std::vector<std::string> names_of(const pack::PackStorage& storage)
{
return storage.list();
}
}

TEST_CASE("entries at the chunk edges read back exactly, and reads inside and across chunks give the right bytes")
{
TempDir dir;
const fs::path path=dir.path/"edges.zpk";
const crypto::Key key=test_key(1);
std::map<std::string,std::string> data;
for(const std::size_t size:{std::size_t{0},std::size_t{1},std::size_t{65535},std::size_t{65536},std::size_t{65537},std::size_t{196615}})data["e"+std::to_string(size)]=data_of(size,size+1);
{
// chunk_log2 16 explicitly, so the edges stay at 64 KiB whatever the default becomes.
const auto storage=make(path,key,pack::PackOptions{64,1,16});
for(const auto& [name,bytes]:data)add(*storage,name,bytes);
for(const auto& [name,bytes]:data)CHECK(read_ok(*storage,name)==bytes);
REQUIRE(storage->flush());
}
const auto storage=reopen(path,key);
for(const auto& [name,bytes]:data){
CHECK(read_ok(*storage,name)==bytes);
const auto info=storage->stat(name);
REQUIRE(info);
CHECK(info->size==bytes.size());
}
const std::string& big=data["e196615"];
const auto reader=*storage->open_reader("e196615");
std::string three(3,'\0');
CHECK(reader->read_at(65535,writable(three))==3);
CHECK(three==big.substr(65535,3));
std::string at_edge(10,'\0');
CHECK(reader->read_at(65536,writable(at_edge))==10);
CHECK(at_edge==big.substr(65536,10));
// Chunks 0, 1 and 2 in one read.
std::string spanning(2*65536+10,'\0');
CHECK(reader->read_at(65530,writable(spanning))==static_cast<std::int64_t>(spanning.size()));
CHECK(spanning==big.substr(65530,spanning.size()));
// Byte by byte across an edge (the cached chunk), then the end.
for(std::uint64_t at=131070;at<131074;++at){
std::string one(1,'\0');
CHECK(reader->read_at(at,writable(one))==1);
CHECK(one[0]==big[static_cast<std::size_t>(at)]);
}
CHECK(reader->read_at(196613,writable(three))==2);
CHECK(three.substr(0,2)==big.substr(196613,2));
CHECK(reader->read_at(196615,writable(three))==0);
CHECK(reader->read_at(1u<<30,writable(three))==0);
}

TEST_CASE("an index entry past 4 GiB round-trips through the encoder and decoder")
{
pack::Index index;
index.generation=7;
index.wasted_bytes=0x1'2345'6789;
index.metadata="build=ab\n";
pack::IndexEntry entry;
entry.name="music/long.ogg";
entry.id=0x0123'4567'89AB'CDEF;
entry.size=0x2'0000'0000;
entry.offset=0x1'0000'0010;
entry.modified_utc_ms=-5;
index.entries.push_back(entry);
pack::IndexEntry marker;
marker.name="gone.txt";
marker.deleted=true;
index.entries.push_back(marker);
const std::vector<std::byte> plain=pack::encode_index(index);
const auto decoded=pack::decode_index(plain);
REQUIRE(decoded);
CHECK(decoded->generation==7);
CHECK(decoded->wasted_bytes==0x1'2345'6789);
CHECK(decoded->metadata=="build=ab\n");
REQUIRE(decoded->entries.size()==2);
CHECK(decoded->entries[0].name==entry.name);
CHECK(decoded->entries[0].id==entry.id);
CHECK(decoded->entries[0].size==0x2'0000'0000);
CHECK(decoded->entries[0].offset==0x1'0000'0010);
CHECK(decoded->entries[0].modified_utc_ms==-5);
CHECK_FALSE(decoded->entries[0].deleted);
CHECK(decoded->entries[1].deleted);
// The data region decides: 8 GiB of chunks from past 4 GiB fit below 2^40, not below 2^33.
CHECK(pack::validate_index(*decoded,16,std::uint64_t{1}<<40));
CHECK_FALSE(pack::validate_index(*decoded,16,std::uint64_t{1}<<33));
CHECK(*pack::stored_size(0x2'0000'0000,16)==0x2'0000'0000+(0x2'0000'0000>>16)*16);
// A broken structure is refused: every cut and a byte too many.
for(std::size_t cut=0;cut<plain.size();++cut)CHECK_FALSE(pack::decode_index(std::span(plain).first(cut)));
std::vector<std::byte> longer=plain;
longer.push_back(std::byte{0});
CHECK_FALSE(pack::decode_index(longer));
}

TEST_CASE("a wrong key fails at open")
{
TempDir dir;
const fs::path raw=dir.path/"raw.zpk";
const fs::path password=dir.path/"password.zpk";
{
const auto storage=make(raw,test_key(1));
add(*storage,"a","alpha");
REQUIRE(storage->flush());
const auto other=make(password,std::string("right"));
add(*other,"a","alpha");
REQUIRE(other->flush());
}
CHECK(open_error(raw,test_key(2))==pack::kWrongKeyText);
CHECK(open_error(raw,std::string("right"))==pack::kWrongKeyText);
CHECK(open_error(password,std::string("wrong"))==pack::kWrongKeyText);
CHECK(open_error(password,test_key(1))==pack::kWrongKeyText);
CHECK(read_ok(*reopen(password,std::string("right")),"a")=="alpha");
CHECK(open_error(dir.path/"missing.zpk",test_key(1))=="file not found");
}

// Every byte of a flushed two-entry pack flipped in turn: the open fails with the wrong key text (a version byte reads as a
// newer format), or every entry reads exactly its bytes or fails with damaged data; a byte of the header, of the live entries,
// index or footer always gives one of the failures, so the pack never opens at an older generation. Only the superseded empty
// index and footer of the creation are dead bytes. The one exception is the newest footer's magic: a broken magic is exactly what
// a flush leaves when the crash comes before its magic reached the device (the Durability rule), so the pack opens at its
// previous flush (here the creation's empty state), as spec 8.3 asks of an unfinished flush.
TEST_CASE("flipping any byte of a flushed pack is refused and never returns other bytes")
{
TempDir dir;
const fs::path path=dir.path/"flip.zpk";
const crypto::Key key=test_key(3);
const std::string a=data_of(300,1);
const std::string b=data_of(5000,2);
{
const auto storage=make(path,key,pack::PackOptions{64,1,12});
add(*storage,"a",a);
add(*storage,"b",b);
REQUIRE(storage->flush());
}
const std::string good=file_bytes(path);
// The creation's empty index (no metadata, no entry) and its footer.
const std::size_t dead_begin=pack::kHeaderSize;
const std::size_t dead_end=pack::kHeaderSize+pack::kMinIndexLength+pack::kFooterSize;
std::size_t refused=0;
// One byte changed in place, and put back after: the file is never rewritten whole.
auto patch=zodiac::platform::File::open(path,zodiac::platform::FileAccess::read_write);
REQUIRE(patch);
const auto put_byte=[&](std::size_t at,char value){
const std::byte byte{static_cast<unsigned char>(value)};
REQUIRE(patch->write_at(at,std::span(&byte,1)));
};
// Whether the pack with byte at flipped refused it (at open or on a read).
const auto refuses=[&](std::size_t at){
CAPTURE(at);
// A window of the whole file: the same open, read only (so no system scans a file opened for writing each time).
auto storage=pack::PackStorage::open(path,key,false,{},pack::PackLocation{0,good.size()});
const bool dead=at>=dead_begin&&at<dead_end;
if(at>=good.size()-pack::kFooterMagic.size()){
REQUIRE(storage);
CHECK(names_of(**storage).empty());
return false;
}
if(!storage){
const bool version=at>=8&&at<12;
CHECK(storage.error().failure.message==(version?pack::kNewerFormatText:pack::kWrongKeyText));
CHECK_FALSE(dead);
return true;
}
bool damaged=false;
for(const auto& [name,bytes]:{std::pair<const char*,const std::string*>{"a",&a},{"b",&b}}){
const auto read=read_entry(**storage,name);
if(read)CHECK(*read==*bytes);
else{
CHECK(read.error()==FileError::damaged);
damaged=true;
}
}
CHECK((dead||damaged));
return damaged;
};
for(std::size_t at=0;at<good.size();++at){
put_byte(at,static_cast<char>(good[at]^0xFF));
refused+=refuses(at);
put_byte(at,good[at]);
}
CHECK(file_bytes(path)==good);
CHECK(refused==good.size()-(dead_end-dead_begin)-pack::kFooterMagic.size());
}

// The Durability rule from the reader's side, on copies of a pack after a's flush and b's: a flush whose magic never reached the
// device (missing or cut magic, whatever its other bytes and whether b's chunks did) opens at the previous flush; a whole magic
// over a footer whose other bytes are wrong cannot be a crash (the magic is written last) and is refused, also when junk after it
// hides it from the end of the file.
TEST_CASE("an unfinished flush opens at the previous flush, and a changed footer is refused even behind junk")
{
TempDir dir;
const crypto::Key key=test_key(4);
const std::string a=data_of(3000,61);
const std::string b=data_of(10000,62);
const fs::path path=dir.path/"torn.zpk";
std::size_t after_a=0;
{
const auto storage=make(path,key,pack::PackOptions{64,1,12});
add(*storage,"a",a);
REQUIRE(storage->flush());
after_a=static_cast<std::size_t>(fs::file_size(path));
add(*storage,"b",b);
REQUIRE(storage->flush());
}
const std::string good=file_bytes(path);
const std::size_t footer=good.size()-pack::kFooterSize;
const std::size_t magic=footer+pack::kFooterMagicOffset;
int copy=0;
const auto variant=[&](std::string bytes){
const fs::path file=dir.path/("torn"+std::to_string(++copy)+".zpk");
put_bytes(file,bytes);
return file;
};
const auto opens_at_a=[&](const fs::path& file){
const auto storage=reopen(file,key);
CHECK(names_of(*storage)==std::vector<std::string>{"a"});
CHECK(read_ok(*storage,"a")==a);
};
// The magic missing (zeros where it was not yet written), or cut after 4 of its bytes.
std::string missing=good;
std::fill(missing.begin()+static_cast<std::ptrdiff_t>(magic),missing.end(),'\0');
opens_at_a(variant(missing));
std::string cut=good;
std::fill(cut.begin()+static_cast<std::ptrdiff_t>(magic+4),cut.end(),'\0');
opens_at_a(variant(cut));
// The first device flush did not finish either: b's chunks and the index never arrived (zeros), the magic neither.
std::string lost=good;
std::fill(lost.begin()+static_cast<std::ptrdiff_t>(after_a),lost.begin()+static_cast<std::ptrdiff_t>(magic),'\0');
std::fill(lost.begin()+static_cast<std::ptrdiff_t>(magic),lost.end(),'\0');
opens_at_a(variant(lost));
// A whole magic over garbage (a torn footer cannot look like this): refused, not recovered from.
std::string garbage=good;
for(std::size_t i=footer;i<magic;++i)garbage[i]=static_cast<char>(garbage[i]^0x5A);
CHECK(open_error(variant(garbage),key)==pack::kWrongKeyText);
// A flipped byte of the newest footer with 40 junk bytes after it: the scan meets that footer's magic first and refuses it.
for(const std::size_t at:{footer,footer+9,footer+20,footer+29}){
CAPTURE(at);
std::string changed=good;
changed[at]=static_cast<char>(changed[at]^0xFF);
CHECK(open_error(variant(changed+data_of(40,at)),key)==pack::kWrongKeyText);
}
// A complete newest footer over an index that fails authentication, behind junk: the scan takes that footer and refuses it,
// never skipping to an older one.
for(const std::size_t back:{std::size_t{1},std::size_t{17},std::size_t{30}}){
CAPTURE(back);
std::string changed=good;
changed[footer-back]=static_cast<char>(changed[footer-back]^0x01);
CHECK(open_error(variant(changed+data_of(40,back)),key)==pack::kWrongKeyText);
}
// Junk after an unchanged pack (a crash in the next append): the newest flush, untouched.
const auto storage=reopen(variant(good+data_of(40,9)),key);
CHECK(names_of(*storage)==std::vector<std::string>{"a","b"});
CHECK(read_ok(*storage,"b")==b);
}

TEST_CASE("the same plaintext in two packs with the same password gives different ciphertext")
{
TempDir dir;
const std::string plain=data_of(1000,9);
std::string first;
std::string second;
for(const char* name:{"one.zpk","two.zpk"}){
{
const auto storage=make(dir.path/name,std::string("same password"));
add(*storage,"same.bin",plain);
REQUIRE(storage->flush());
}
// The first entry starts right after the creation's index and footer.
const std::string file=file_bytes(dir.path/name);
(first.empty()?first:second)=file.substr(pack::kHeaderSize+pack::kMinIndexLength+pack::kFooterSize,plain.size()+pack::kTagSize);
}
CHECK(first!=second);
CHECK(first.substr(0,plain.size())!=plain);
}

// Known plaintext (spec 9): two entries start with one real 27-byte OGG page header and go on with different data over three
// chunks. The keystream that entry 1's header gives away decrypts no other 27-byte window of either entry.
TEST_CASE("a known OGG page header reveals no other bytes")
{
TempDir dir;
const fs::path path=dir.path/"ogg.zpk";
const crypto::Key key=test_key(5);
// "OggS", version 0, the first page's header type, granule 0, a serial number, page 0, its CRC, one segment.
static constexpr unsigned char header[27]={'O','g','g','S',0x00,0x02,0,0,0,0,0,0,0,0,0x3A,0x74,0x1B,0x59,0,0,0,0,0x8C,0x6F,0x52,0xD4,0x01};
const std::string ogg(reinterpret_cast<const char*>(header),sizeof header);
const std::size_t size=2*65536+5000;
const std::string one=ogg+data_of(size-ogg.size(),11);
const std::string two=ogg+data_of(size-ogg.size(),12);
{
const auto storage=make(path,key,pack::PackOptions{64,1,16});
add(*storage,"one.ogg",one);
add(*storage,"two.ogg",two);
REQUIRE(storage->flush());
}
const std::string file=file_bytes(path);
const pack::Index index=index_of(file,key);
// Each entry's ciphertext without its tags.
const auto cipher_of=[&](const pack::IndexEntry& entry){
std::string cipher;
for(std::uint64_t at=0;at<entry.size;at+=65536){
const auto length=static_cast<std::size_t>(std::min<std::uint64_t>(65536,entry.size-at));
cipher.append(file,static_cast<std::size_t>(entry.offset+(at/65536)*(65536+pack::kTagSize)),length);
}
return cipher;
};
const std::string c1=cipher_of(entry_of(index,"one.ogg"));
const std::string c2=cipher_of(entry_of(index,"two.ogg"));
REQUIRE(c1.size()==size);
REQUIRE(c2.size()==size);
std::string keystream(27,'\0');
for(std::size_t i=0;i<27;++i)keystream[i]=static_cast<char>(c1[i]^ogg[i]);
const auto reveals=[&](const std::string& cipher,const std::string& plain,std::size_t at){
for(std::size_t i=0;i<27;++i)if(static_cast<char>(cipher[at+i]^keystream[i])!=plain[at+i])return false;
return true;
};
std::size_t windows=0;
std::size_t revealed=0;
for(std::size_t at=1;at+27<=size;++at,++windows)revealed+=reveals(c1,one,at);
for(std::size_t at=0;at+27<=size;++at,++windows)revealed+=reveals(c2,two,at);
CHECK(windows==2*(size-26)-1);
CHECK(revealed==0);
CHECK(c2.substr(0,27)!=c1.substr(0,27));
}

TEST_CASE("crafted key derivation settings are refused as damage, and the largest allowed ones open")
{
TempDir dir;
const fs::path path=dir.path/"kdf.zpk";
{
const auto storage=make(path,std::string("pw"));
add(*storage,"a","alpha");
REQUIRE(storage->flush());
}
const std::string good=file_bytes(path);
const auto patched=[&](std::size_t at,std::uint32_t value,std::size_t width){
std::string bytes=good;
for(std::size_t i=0;i<width;++i)bytes[at+i]=static_cast<char>(value>>(8*i));
return bytes;
};
// kdf_kib at 20, kdf_passes at 24, chunk_log2 at 16.
for(const auto& bytes:{patched(20,65537,4),patched(24,9,4),patched(16,30,1),patched(16,11,1),patched(20,7,4),patched(24,0,4)}){
put_bytes(path,bytes);
CHECK(open_error(path,std::string("pw"))==pack::kWrongKeyText);
}
const fs::path largest=dir.path/"largest.zpk";
{
const auto storage=make(largest,std::string("pw"),pack::PackOptions{65536,8,16});
add(*storage,"a","alpha");
REQUIRE(storage->flush());
}
const auto storage=reopen(largest,std::string("pw"));
CHECK(read_ok(*storage,"a")=="alpha");
CHECK_THROWS_AS(pack::PackStorage::open(dir.path/"too_much.zpk",std::string("pw"),true,pack::PackOptions{65537,1,16}),std::invalid_argument);
CHECK_FALSE(fs::exists(dir.path/"too_much.zpk"));
}

TEST_CASE("a pack inside a window of a larger file opens there, and never reads outside it")
{
TempDir dir;
const fs::path path=dir.path/"window.zpk";
const crypto::Key key=test_key(7);
const std::string e1=data_of(3000,21);
const std::string e2=data_of(70000,22);
std::string two_flushes;
std::string later_footer;
{
const auto storage=make(path,key);
add(*storage,"e1",e1);
REQUIRE(storage->flush());
add(*storage,"e2",e2);
REQUIRE(storage->flush());
two_flushes=file_bytes(path);
add(*storage,"e3","three");
REQUIRE(storage->flush());
const std::string three=file_bytes(path);
later_footer=three.substr(three.size()-pack::kFooterSize);
}
// 4096 bytes before, then 60 bytes and a later flush's footer after.
const fs::path container=dir.path/"container.bin";
put_bytes(container,data_of(4096,23)+two_flushes+data_of(60,24)+later_footer);
const std::uint64_t size=two_flushes.size();
{
const auto storage=reopen(container,key,pack::PackLocation{4096,size});
CHECK(storage->read_only());
CHECK(names_of(*storage)==std::vector<std::string>{"e1","e2"});
CHECK(read_ok(*storage,"e1")==e1);
CHECK(read_ok(*storage,"e2")==e2);
CHECK(storage->add("x",span_of("x"),0).error()==FileError::access_denied);
}
{
// One byte short: the last footer is incomplete, so the pack opens at its own previous flush inside the window.
const auto storage=reopen(container,key,pack::PackLocation{4096,size-1});
CHECK(names_of(*storage)==std::vector<std::string>{"e1"});
CHECK(read_ok(*storage,"e1")==e1);
}
CHECK(open_error(container,key,pack::PackLocation{4096,size+200})==pack::kWrongKeyText);
// The registry keys on the offset: a small pack at 0 and this one at 4096 of one file are two storages.
const fs::path small=dir.path/"small.zpk";
{
const auto storage=make(small,key);
add(*storage,"s","small");
REQUIRE(storage->flush());
}
std::string first=file_bytes(small);
REQUIRE(first.size()<=4096);
const std::uint64_t small_size=first.size();
first.resize(4096,'\0');
const fs::path both=dir.path/"both.bin";
put_bytes(both,first+two_flushes);
const auto at_zero=reopen(both,key,pack::PackLocation{0,small_size});
const auto at_4096=reopen(both,key,pack::PackLocation{4096,size});
CHECK(at_zero.get()!=at_4096.get());
CHECK(reopen(both,key,pack::PackLocation{4096,size}).get()==at_4096.get());
CHECK(names_of(*at_zero)==std::vector<std::string>{"s"});
CHECK(names_of(*at_4096)==std::vector<std::string>{"e1","e2"});
}

TEST_CASE("a deletion marker is stat's deleted kind, left out of list and count, and survives a reopen")
{
TempDir dir;
const fs::path path=dir.path/"marker.zpk";
const crypto::Key key=test_key(8);
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
add(*storage,"b","beta");
REQUIRE(storage->add_deletion_marker("b"));
CHECK(storage->stat("b")->kind==EntryKind::deleted);
CHECK(storage->stat("B")->kind==EntryKind::deleted);
CHECK(storage->open_reader("b").error()==FileError::not_found);
CHECK(names_of(*storage)==std::vector<std::string>{"a"});
CHECK(storage->count()==1);
REQUIRE(storage->flush());
}
const auto storage=reopen(path,key);
CHECK(storage->stat("b")->kind==EntryKind::deleted);
CHECK(storage->stat("a")->kind==EntryKind::file);
CHECK(names_of(*storage)==std::vector<std::string>{"a"});
CHECK(storage->count()==1);
CHECK(storage->add_deletion_marker("../x").error()==FileError::bad_path);
// A marker is no file: remove refuses it, and it stays.
CHECK_FALSE(*storage->remove("b"));
CHECK(storage->stat("b")->kind==EntryKind::deleted);
// An add over it replaces it with the file.
add(*storage,"b","back");
CHECK(read_ok(*storage,"b")=="back");
CHECK(storage->count()==2);
REQUIRE(*storage->remove("b"));
CHECK_FALSE(storage->stat("b"));
}

TEST_CASE("metadata survives a flush and a reopen exactly")
{
TempDir dir;
const fs::path path=dir.path/"meta.zpk";
const crypto::Key key=test_key(9);
{
const auto storage=make(path,key);
CHECK(storage->metadata().empty());
REQUIRE(storage->set_metadata("build=ab\n"));
REQUIRE(storage->flush());
}
CHECK(reopen(path,key)->metadata()=="build=ab\n");
}

TEST_CASE("the registry shares one storage per file and checks the key")
{
TempDir dir;
const fs::path path=dir.path/"shared.zpk";
const auto first=make(path,std::string("pw"));
const auto second=reopen(path,std::string("pw"));
CHECK(first.get()==second.get());
// Another spelling of the same file.
CHECK(reopen(dir.path/"."/"shared.zpk",std::string("pw")).get()==first.get());
CHECK(open_error(path,std::string("other"))==pack::kWrongKeyText);
CHECK(open_error(path,test_key(1))==pack::kWrongKeyText);
// Closed, it leaves the registry: the next open is a storage of its own.
add(*first,"a","alpha");
REQUIRE(first->close());
CHECK_FALSE(second->is_open());
CHECK(second->stat("a").error()==FileError::not_found);
const auto third=reopen(path,std::string("pw"));
CHECK(third.get()!=first.get());
CHECK(read_ok(*third,"a")=="alpha");
}

TEST_CASE("the registry keys on the window too, and loads one storage for opens racing on one file")
{
TempDir dir;
const fs::path path=dir.path/"keyed.zpk";
const auto writable=make(path,std::string("pw"));
add(*writable,"a","alpha");
REQUIRE(writable->flush());
const std::uint64_t size=fs::file_size(path);
// The whole file as a window at offset 0 is a read-only storage of its own, never the writable one.
const auto windowed=reopen(path,std::string("pw"),pack::PackLocation{0,size});
CHECK(windowed.get()!=writable.get());
CHECK(windowed->read_only());
CHECK_FALSE(writable->read_only());
CHECK(read_ok(*windowed,"a")=="alpha");
CHECK(reopen(path,std::string("pw"),pack::PackLocation{0,size}).get()==windowed.get());
// Four threads opening a pack no one has open: one load, one storage for all.
const fs::path racing=dir.path/"racing.zpk";
{
const auto storage=make(racing,std::string("pw"));
add(*storage,"r","race");
REQUIRE(storage->flush());
}
std::vector<std::shared_ptr<pack::PackStorage>> opened(4);
std::vector<std::thread> threads;
for(std::size_t i=0;i<opened.size();++i)threads.emplace_back([&,i]{
auto storage=pack::PackStorage::open(racing,std::string("pw"),false);
if(storage)opened[i]=std::move(*storage);
});
for(std::thread& thread:threads)thread.join();
for(const auto& storage:opened){
REQUIRE(storage);
CHECK(storage.get()==opened[0].get());
}
CHECK(read_ok(*opened[0],"r")=="race");
}

TEST_CASE("a pack open for writing is locked against other programs, and read-only opens are not")
{
TempDir dir;
const fs::path path=dir.path/"locked.zpk";
const crypto::Key key=test_key(16);
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
REQUIRE(storage->flush());
}
const std::uint64_t size=fs::file_size(path);
{
// Another program's lock (an independent open of the file: the lock belongs to the open, as flock and LockFileEx do).
auto other=zodiac::platform::File::open(path,zodiac::platform::FileAccess::read_write);
REQUIRE(other);
REQUIRE(*other->lock_exclusive());
const auto refused=pack::PackStorage::open(path,key,false);
REQUIRE_FALSE(refused);
CHECK(refused.error().in_use);
const std::string& text=refused.error().failure.message;
CHECK(text.front()=='"');
CHECK(text.ends_with(std::string("\"")+pack::kInUseText));
// Reading is never refused for the lock.
CHECK(read_ok(*reopen(path,key,pack::PackLocation{0,size}),"a")=="alpha");
}
// Released, the pack opens for writing and holds the lock itself, also over the file compact makes.
const auto storage=reopen(path,key);
const auto try_lock=[&]{
auto probe=zodiac::platform::File::open(path,zodiac::platform::FileAccess::read);
REQUIRE(probe);
return *probe->lock_exclusive();
};
CHECK_FALSE(try_lock());
add(*storage,"b","beta");
REQUIRE(storage->compact());
CHECK_FALSE(try_lock());
CHECK(read_ok(*storage,"b")=="beta");
REQUIRE(storage->close());
CHECK(try_lock());
}

// close wipes the storage's keys under its exclusive lock, and a reader copies the file key under the shared lock it checks closed_
// under, so a reader opened while the pack closes either is refused (not found) or reads the entry's real bytes, never bytes
// opened with a wiped key (damaged). The window is a few instructions wide, so many rounds race close against a loop of opens.
TEST_CASE("readers opened while the pack closes read its bytes or are refused, never a wiped key")
{
TempDir dir;
const fs::path path=dir.path/"closing.zpk";
const crypto::Key key=test_key(53);
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
}
int refused=0;
int read=0;
for(int round=0;round<200;++round){
const auto storage=reopen(path,key);
std::atomic<bool> stop{false};
std::atomic<int> bad{0};
std::atomic<int> opened{0};
std::atomic<int> missing{0};
std::thread readers([&]{
while(!stop.load(std::memory_order_relaxed)){
for(const bool mounted:{false,true}){
auto reader=mounted?storage->open_mounted("a",nullptr):storage->open_reader("a");
if(!reader){
if(reader.error()!=FileError::not_found)bad.fetch_add(1);
missing.fetch_add(1);
continue;
}
std::string bytes(5,'\0');
if((*reader)->read_at(0,writable(bytes))!=5||bytes!="alpha")bad.fetch_add(1);
opened.fetch_add(1);
}
}
});
// Stops and joins the readers whatever happens, so a failed check never leaves a joinable thread (std::terminate).
struct Join{
std::atomic<bool>& stop;
std::thread& thread;
~Join()
{
stop.store(true);
if(thread.joinable())thread.join();
}
} join{stop,readers};
while(opened.load()==0&&missing.load()==0)std::this_thread::yield();
CHECK(storage->close());
stop.store(true);
readers.join();
// Every outcome a correct pack allows is counted; only a damaged read or another error is bad, so this cannot fail by chance.
CHECK(bad.load()==0);
refused+=missing.load();
read+=opened.load();
}
MESSAGE("readers that read: "<<read<<", refused after close: "<<refused);
}

#if defined(ZODIAC_TEST_HOOKS)
namespace {
void close_storage(void* storage)
{
static_cast<void>(static_cast<pack::PackStorage*>(storage)->close());
}
}

// The open-while-closing branch of PackStorage::open, forced (testing::set_pack_hook): an open of a pack that is open already
// shares that storage, unless it closes between the registry's lock and the key compare, as here. The open then waits for the
// close and loads the pack again; it never compares its key against the closed storage's wiped one (a wrong key).
TEST_CASE("an open that meets the same pack closing waits for it and loads it again, never taking the right key for a wrong one")
{
TempDir dir;
const fs::path path=dir.path/"reopened.zpk";
const crypto::Key key=test_key(54);
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
}
for(const pack::PackLock lock:{pack::PackLock::at_open,pack::PackLock::at_first_change}){
const auto first=reopen(path,key);
const std::uint64_t before=pack::testing::pack_open_closing_count();
pack::testing::set_pack_hook(pack::testing::PackHookPoint::open_compare,close_storage,first.get());
const auto again=pack::PackStorage::open(path,key,false,{},std::nullopt,lock);
pack::testing::set_pack_hook(pack::testing::PackHookPoint::open_compare,nullptr,nullptr);
REQUIRE_MESSAGE(again,(again?std::string():again.error().failure.message));
CHECK(pack::testing::pack_open_closing_count()==before+1);
CHECK_FALSE(first->is_open());
CHECK(again->get()!=first.get());
CHECK(read_ok(**again,"a")=="alpha");
}
std::printf("pack open closing branch checked\n");
}

// A reader copies the file key under the lock it checks closed_ under: a close right after that copy (forced through the hook)
// leaves the reader its own key, so it reads the entry's bytes, never bytes opened with the wiped key.
TEST_CASE("a reader made just as the pack closes keeps the key it copied under the lock")
{
TempDir dir;
const fs::path path=dir.path/"snapshot.zpk";
const crypto::Key key=test_key(56);
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
}
for(const bool mounted:{false,true}){
const auto storage=reopen(path,key);
pack::testing::set_pack_hook(pack::testing::PackHookPoint::reader_snapshot,close_storage,storage.get());
auto reader=mounted?storage->open_mounted("a",nullptr):storage->open_reader("a");
pack::testing::set_pack_hook(pack::testing::PackHookPoint::reader_snapshot,nullptr,nullptr);
REQUIRE(reader);
REQUIRE(*reader);
CHECK_FALSE(storage->is_open());
CHECK(pack::testing::pack_keys_wiped(*storage));
std::string bytes(5,'\0');
CHECK((*reader)->read_at(0,writable(bytes))==5);
CHECK(bytes=="alpha");
}
std::printf("pack reader key checked\n");
}
#endif

#ifndef _WIN32
// The delete-pending remap of PackStorage::open (029bb18) is for that case only: a create whose folder cannot be read for real
// (a folder with no permissions) keeps its access denied, and is never told not found.
TEST_CASE("a create in a folder this program may not read keeps access denied")
{
if(::geteuid()==0){
MESSAGE("root reads every folder; the check was skipped");
return;
}
TempDir dir;
const fs::path closed=dir.path/"closed";
fs::create_directories(closed/"inner");
REQUIRE(::chmod(closed.c_str(),0)==0);
const auto refused=pack::PackStorage::open(closed/"inner"/"save.zpk",test_key(55),true,kFast);
::chmod(closed.c_str(),0700);
REQUIRE_FALSE(refused);
CHECK(refused.error().failure.code==FileError::access_denied);
}
#endif

// The lock covers the writable life only: a reader that outlives close (a file object reading an entry) keeps the file open
// but not locked, so the pack reopens for writing at once; while it is open for writing, another open still finds it locked.
TEST_CASE("a reader that outlives close keeps no lock, and the pack reopens for writing")
{
TempDir dir;
const fs::path path=dir.path/"reopen.zpk";
const crypto::Key key=test_key(18);
std::shared_ptr<zodiac::vfs::Reader> reader;
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
REQUIRE(storage->flush());
reader=*storage->open_reader("a");
REQUIRE(storage->close());
}
const auto try_lock=[&]{
auto probe=zodiac::platform::File::open(path,zodiac::platform::FileAccess::read);
REQUIRE(probe);
return *probe->lock_exclusive();
};
CHECK(try_lock());
const auto reopened=pack::PackStorage::open(path,key,false);
REQUIRE(reopened);
CHECK_FALSE((*reopened)->read_only());
CHECK_FALSE(try_lock());
add(**reopened,"b","beta");
REQUIRE((*reopened)->flush());
// The reader still reads its snapshot of the old open.
std::string bytes(5,'\0');
CHECK(reader->read_at(0,writable(bytes))==5);
CHECK(bytes=="alpha");
// The compacted file is locked and the old one (still read by reader) is not.
auto old_handle=zodiac::platform::File::open(path,zodiac::platform::FileAccess::read);
REQUIRE(old_handle);
REQUIRE((*reopened)->compact());
CHECK(*old_handle->lock_exclusive());
old_handle->unlock();
CHECK_FALSE(try_lock());
}

// The writer mutex: a lookup never waits for a write's I/O. A thread keeps finding and reading a small entry while another adds a
// large one and compacts, and makes progress all along.
TEST_CASE("lookups go on while a large entry is added and the pack is compacted")
{
TempDir dir;
const fs::path path=dir.path/"busy.zpk";
const auto storage=make(path,test_key(17));
add(*storage,"probe","small");
REQUIRE(storage->flush());
const std::string big=data_of(24u<<20,71);
std::atomic<bool> writing{false};
std::atomic<bool> stop{false};
std::atomic<bool> failed{false};
std::atomic<std::uint64_t> during{0};
std::thread lookups([&]{
while(!stop.load()){
const auto info=storage->stat("probe");
auto reader=storage->open_reader("probe");
std::string bytes(5,'\0');
if(!info||!reader||(*reader)->read_at(0,writable(bytes))!=5||bytes!="small")failed=true;
if(writing.load())++during;
}
});
writing=true;
const auto added=storage->add("big",span_of(big),0);
const std::uint64_t during_add=during.load();
const auto compacted=storage->compact();
writing=false;
stop=true;
lookups.join();
REQUIRE(added);
REQUIRE(compacted);
CHECK_FALSE(failed.load());
// Hundreds of lookups fit in a write of 24 MiB; a lookup blocked for the whole write would make at most one or two.
CHECK(during_add>20);
CHECK(during.load()-during_add>20);
CHECK(read_ok(*storage,"big")==big);
}

TEST_CASE("a reader opened before compact and a replacement reads its own bytes")
{
TempDir dir;
const fs::path path=dir.path/"snapshot.zpk";
const crypto::Key key=test_key(10);
const std::string a=data_of(200000,31);
const auto storage=make(path,key);
add(*storage,"a",a);
add(*storage,"b",data_of(5000,32));
REQUIRE(storage->flush());
const auto reader=*storage->open_reader("a");
REQUIRE(storage->remove("b"));
REQUIRE(storage->compact());
add(*storage,"a","replaced");
REQUIRE(storage->flush());
std::string got(a.size(),'\0');
CHECK(reader->read_at(0,writable(got))==static_cast<std::int64_t>(a.size()));
CHECK(got==a);
CHECK(read_ok(*storage,"a")=="replaced");
}

TEST_CASE("replacements, removals and flushes waste bytes, and compact reclaims them")
{
TempDir dir;
const fs::path path=dir.path/"wasted.zpk";
const crypto::Key key=test_key(11);
const std::uint64_t first_index=pack::kMinIndexLength+pack::kFooterSize;
const std::uint64_t a_stored=*pack::stored_size(1000,16);
const std::uint64_t b_stored=*pack::stored_size(70000,16);
const auto storage=make(path,key);
CHECK(storage->wasted_bytes()==0);
add(*storage,"a",data_of(1000,41));
add(*storage,"b",data_of(70000,42));
add(*storage,"c","sea");
REQUIRE(storage->flush());
// The creation's empty index and footer.
CHECK(storage->wasted_bytes()==first_index);
const std::string file=file_bytes(path);
const pack::Index index=index_of(file,key);
pack::Footer footer;
REQUIRE(pack::inspect_footer(footer_span(file,file.size()-pack::kFooterSize),file.size()-pack::kFooterSize,footer)==pack::FooterState::complete);
CHECK(index.wasted_bytes==first_index);
add(*storage,"a","new a");
CHECK(storage->wasted_bytes()==first_index+a_stored);
REQUIRE(storage->remove("b"));
CHECK(storage->wasted_bytes()==first_index+a_stored+b_stored);
CHECK_FALSE(*storage->remove("b"));
REQUIRE(storage->flush());
CHECK(storage->wasted_bytes()==first_index+a_stored+b_stored+footer.index_length+pack::kFooterSize);
// Nothing changed: nothing written, nothing wasted.
const std::uint64_t size=fs::file_size(path);
REQUIRE(storage->flush());
CHECK(fs::file_size(path)==size);
REQUIRE(storage->compact());
CHECK(storage->wasted_bytes()==0);
CHECK(names_of(*storage)==std::vector<std::string>{"a","c"});
CHECK(read_ok(*storage,"a")=="new a");
CHECK(read_ok(*storage,"c")=="sea");
CHECK_FALSE(fs::exists(dir.path/"wasted.zpk.compact.tmp"));
CHECK(fs::file_size(path)<size);
// Nothing but the header, the two entries, one index and its footer.
const std::string after=file_bytes(path);
const pack::Index compacted=index_of(after,key);
CHECK(compacted.wasted_bytes==0);
REQUIRE(pack::inspect_footer(footer_span(after,after.size()-pack::kFooterSize),after.size()-pack::kFooterSize,footer)==pack::FooterState::complete);
CHECK(footer.index_offset==pack::kHeaderSize+*pack::stored_size(5,16)+*pack::stored_size(3,16));
CHECK(std::min(entry_of(compacted,"a").offset,entry_of(compacted,"c").offset)==pack::kHeaderSize);
}

// Spec 8.3: add a, flush, add b. Copy A before b's flush, copy B after it. Every truncation of either that cuts into what came
// after a's flush opens at exactly {a}; one inside the creation's footer leaves no complete footer and is damaged, and one inside
// a's footer opens at the creation's empty state, the last complete flush.
TEST_CASE("a crash-truncated pack opens at its last flush, and the first write after truncates the file")
{
TempDir dir;
const fs::path path=dir.path/"crash.zpk";
const crypto::Key key=test_key(12);
const std::string a=data_of(3000,51);
const std::string b=data_of(10000,52);
std::string copy_a;
std::string copy_b;
std::size_t after_a=0;
{
const auto storage=make(path,key,pack::PackOptions{64,1,12});
add(*storage,"a",a);
REQUIRE(storage->flush());
after_a=static_cast<std::size_t>(fs::file_size(path));
add(*storage,"b",b);
copy_a=file_bytes(path);
REQUIRE(storage->flush());
copy_b=file_bytes(path);
}
const std::size_t b_stored=static_cast<std::size_t>(*pack::stored_size(b.size(),12));
REQUIRE(copy_a.size()==after_a+b_stored);
int copy=0;
const auto open_cut=[&](const std::string& source,std::size_t size){
const fs::path cut=dir.path/("cut"+std::to_string(++copy)+".zpk");
put_bytes(cut,std::string_view(source).substr(0,size));
return cut;
};
for(const auto& [source,size]:{std::pair<const std::string*,std::size_t>{&copy_a,after_a},{&copy_a,after_a+1},{&copy_a,after_a+b_stored/2},{&copy_b,copy_a.size()},{&copy_b,copy_b.size()-1}}){
CAPTURE(size);
const auto storage=reopen(open_cut(*source,size),key);
CHECK(names_of(*storage)==std::vector<std::string>{"a"});
CHECK(read_ok(*storage,"a")==a);
}
const std::size_t first_footer=pack::kHeaderSize+pack::kMinIndexLength;
CHECK(open_error(open_cut(copy_a,first_footer+20),key)==pack::kWrongKeyText);
CHECK(names_of(*reopen(open_cut(copy_a,after_a-20),key)).empty());
// After a recovery from the middle of b's chunks, the first write truncates the file to a's footer.
const fs::path recovered=open_cut(copy_a,after_a+b_stored/2);
{
const auto storage=reopen(recovered,key);
add(*storage,"c","sea");
REQUIRE(storage->flush());
}
const std::string file=file_bytes(recovered);
pack::Footer footer;
REQUIRE(pack::inspect_footer(footer_span(file,file.size()-pack::kFooterSize),file.size()-pack::kFooterSize,footer)==pack::FooterState::complete);
CHECK(footer.index_offset==after_a+*pack::stored_size(3,12));
const auto storage=reopen(recovered,key);
CHECK(names_of(*storage)==std::vector<std::string>{"a","c"});
CHECK(read_ok(*storage,"a")==a);
CHECK(read_ok(*storage,"c")=="sea");
}

TEST_CASE("a replacement and a re-add after remove take new ids, and so do entries added after a recovery")
{
TempDir dir;
const fs::path path=dir.path/"ids.zpk";
const crypto::Key key=test_key(13);
const auto storage=make(path,key);
add(*storage,"x","one");
REQUIRE(storage->flush());
const std::uint64_t first=entry_of(index_of(file_bytes(path),key),"x").id;
add(*storage,"x","two");
REQUIRE(storage->flush());
const std::uint64_t replaced=entry_of(index_of(file_bytes(path),key),"x").id;
REQUIRE(storage->remove("x"));
add(*storage,"x","three");
REQUIRE(storage->flush());
const std::uint64_t readded=entry_of(index_of(file_bytes(path),key),"x").id;
CHECK(first!=0);
CHECK(replaced!=first);
CHECK(readded!=first);
CHECK(readded!=replaced);
// b was flushed in copy B with an id; cut before that index, b is lost, and the b added after the recovery has another id.
add(*storage,"b","bee");
const std::string before=file_bytes(path);
REQUIRE(storage->flush());
const std::string after=file_bytes(path);
const std::uint64_t lost=entry_of(index_of(after,key),"b").id;
const fs::path cut=dir.path/"cut.zpk";
put_bytes(cut,before);
const auto recovered=reopen(cut,key);
CHECK_FALSE(recovered->stat("b"));
add(*recovered,"b","bee again");
REQUIRE(recovered->flush());
const pack::Index index=index_of(file_bytes(cut),key);
CHECK(entry_of(index,"b").id!=lost);
CHECK(entry_of(index,"b").id!=entry_of(index,"x").id);
}

TEST_CASE("every flush seals its index under a nonce of its own")
{
TempDir dir;
const fs::path path=dir.path/"nonces.zpk";
const auto storage=make(path,test_key(14));
for(int i=0;i<64;++i){
add(*storage,"n"+std::to_string(i%5),std::to_string(i));
REQUIRE(storage->flush());
}
const std::vector<crypto::Nonce> nonces=footer_nonces(file_bytes(path));
CHECK(nonces.size()==65);
CHECK(std::set<crypto::Nonce>(nonces.begin(),nonces.end()).size()==nonces.size());
}

#if defined(ZODIAC_TEST_HOOKS)
// The nonce rule end to end: every seal of a stress run of adds, replacements, removals, flushes, compacts, a crash recovery of
// a copy (the same salt, so the same file key) and writes after it, recorded through the test hook. No (file key, nonce) pair
// is sealed twice, and every entry still reads back.
TEST_CASE("no file key and nonce pair is ever sealed twice")
{
TempDir dir;
const fs::path path=dir.path/"stress.zpk";
const crypto::Key key=test_key(15);
std::vector<pack::testing::SealRecord> seals;
pack::testing::pack_record_seals(&seals);
struct Stop{
~Stop(){pack::testing::pack_record_seals(nullptr);}
} stop;
std::map<std::string,std::string> expected;
std::mt19937_64 random(77);
{
const auto storage=make(path,key,pack::PackOptions{64,1,12});
for(int step=0;step<400;++step){
const std::string name="e"+std::to_string(random()%24);
const std::uint64_t action=random()%10;
if(action<4||(action<6&&expected.empty())){
const std::string bytes=data_of(static_cast<std::size_t>(random()%9000),random());
add(*storage,name,bytes);
expected[name]=bytes;
}
else if(action<6){
// add_reader, from a reader of another entry of the same pack.
auto from=expected.begin();
std::advance(from,static_cast<std::ptrdiff_t>(random()%expected.size()));
const std::string bytes=from->second;
auto reader=storage->open_reader(from->first);
REQUIRE(reader);
REQUIRE(storage->add_reader(name,**reader,0));
expected[name]=bytes;
}
else if(action<8){
REQUIRE(storage->remove(name));
expected.erase(name);
}
else if(action==8)REQUIRE(storage->flush());
else REQUIRE(storage->compact());
}
REQUIRE(storage->flush());
for(const auto& [name,bytes]:expected)CHECK(read_ok(*storage,name)==bytes);
// Appends that fail part way (the second write of chunks fails): the index stays, the ids they took stay used, and the adds
// after them (over the half-written bytes) seal under new ones.
// Disarmed however the test ends, so a failed REQUIRE never leaves a write armed to fail for the next test.
struct Disarm{
~Disarm(){pack::testing::pack_fail_chunk_write(std::numeric_limits<std::uint64_t>::max());}
} disarm;
for(int round=0;round<3;++round){
pack::testing::pack_fail_chunk_write(1);
const std::string name="e"+std::to_string(round);
CHECK(storage->add(name,span_of(data_of(3u<<20,static_cast<std::uint64_t>(round))),0).error()==FileError::io);
const std::string bytes=data_of(7000+static_cast<std::size_t>(round),static_cast<std::uint64_t>(round)+100);
add(*storage,name,bytes);
expected[name]=bytes;
}
pack::testing::pack_fail_chunk_write(std::numeric_limits<std::uint64_t>::max());
REQUIRE(storage->flush());
for(const auto& [name,bytes]:expected)CHECK(read_ok(*storage,name)==bytes);
// A copy cut in the middle of its last chunks: recovered, it writes under the same file key.
add(*storage,"tail",data_of(20000,5));
const std::string copy=file_bytes(path);
const fs::path cut=dir.path/"stress_cut.zpk";
put_bytes(cut,std::string_view(copy).substr(0,copy.size()-7000));
const auto recovered=reopen(cut,key);
for(int i=0;i<20;++i)add(*recovered,"r"+std::to_string(i),data_of(5000,static_cast<std::uint64_t>(i)));
REQUIRE(recovered->flush());
REQUIRE(recovered->compact());
}
std::set<std::pair<std::array<std::uint8_t,32>,crypto::Nonce>> distinct;
std::size_t chunks=0;
for(const pack::testing::SealRecord& seal:seals){
distinct.emplace(seal.key_tag,seal.nonce);
chunks+=!seal.index;
}
CHECK(distinct.size()==seals.size());
CHECK(chunks>1000);
std::printf("pack seal log checked %zu seals, %zu of them chunks\n",seals.size(),chunks);
}

// The pack's keys leave memory when it closes: the file key and the index key read zero once close returns, for a pack made with a
// raw key, one reopened with a password (Argon2id) and a windowed read-only one, while each storage object itself is still alive.
TEST_CASE("closing a pack wipes its file key and index key")
{
TempDir dir;
const crypto::Key key=test_key(21);
const fs::path raw=dir.path/"raw.zpk";
const fs::path secret=dir.path/"secret.zpk";
{
const auto made=make(raw,key);
CHECK_FALSE(pack::testing::pack_keys_wiped(*made));
add(*made,"a","alpha");
REQUIRE(made->close());
CHECK(pack::testing::pack_keys_wiped(*made));
// A second close finds them wiped already and changes nothing.
REQUIRE(made->close());
CHECK(pack::testing::pack_keys_wiped(*made));
}
{
const auto made=make(secret,std::string("a password"));
add(*made,"b","beta");
REQUIRE(made->flush());
}
const auto by_password=reopen(secret,std::string("a password"));
CHECK(read_ok(*by_password,"b")=="beta");
CHECK_FALSE(pack::testing::pack_keys_wiped(*by_password));
REQUIRE(by_password->close());
CHECK(pack::testing::pack_keys_wiped(*by_password));
const std::uint64_t size=fs::file_size(raw);
const auto windowed=reopen(raw,key,pack::PackLocation{0,size});
CHECK(read_ok(*windowed,"a")=="alpha");
// A reader keeps its own copy of the file key, so it reads on after the close; the storage's copies are gone.
auto reader=windowed->open_reader("a");
REQUIRE(reader);
REQUIRE(windowed->close());
CHECK(pack::testing::pack_keys_wiped(*windowed));
std::string bytes(5,'\0');
CHECK((*reader)->read_at(0,writable(bytes))==5);
CHECK(bytes=="alpha");
std::printf("pack keys wiped checked\n");
}
#endif

namespace {
// Runs "string main(){<body>}" and returns the text.
std::string text_of(ScriptFixture& fixture,std::string_view body)
{
const std::string source="string main(){"+std::string(body)+"}";
INFO(source);
const int result=fixture.run(source.c_str(),"string main()");
INFO(fixture.exception_string());
REQUIRE(result==asEXECUTION_FINISHED);
return fixture.returned_string();
}
}

TEST_CASE("the script pack round-trips Turkish names, finds them case-insensitively and lists them by bytes")
{
ScriptFixture fixture;
put_bytes(fixture.root()/"in"/"source.txt","from disk");
CHECK(text_of(fixture,
"pack p; if(!p.open(\"t.zpk\", \"k\", true))return p.error;"
"if(!p.add(\"ses/IŞIK.ogg\", \"light\"))return p.error;"
"if(!p.add(\"b.txt\", \"bee\"))return p.error;"
"if(!p.add(\"A.txt\", \"ay\"))return p.error;"
"if(!p.add_file(\"in/source.txt\", \"in\\\\disk.txt\"))return p.error;"
"string s=p.exists(\"ses/ışık.ogg\")+\",\"+p.exists(\"SES/işik.OGG\")+\",\"+p.exists(\"ses/İŞİK.ogg\")+\",\"+p.exists(\"SES/A.OGG\")+\",\"+p.exists(\"a.TXT\");"
"s+=\"|\"+p.list().join(\",\")+\"|\"+p.count+\"|\"+p.size(\"IN/DISK.TXT\")+\",\"+p.size(\"none\")+\"|\"+p.read(\"ses/ışık.ogg\");"
"if(!p.extract(\"in/disk.txt\", \"data:/out.txt\"))return p.error;"
"s+=\"|\"+read_file(\"data:/out.txt\");"
"if(p.add(\"../x\", \"y\"))return \"added\";"
"s+=\"|\"+p.error;"
"if(p.remove(\"none\"))return \"removed\";"
"s+=\"|\"+p.error;"
"p.close();"
"if(!p.open(\"t.zpk\", \"k\"))return p.error;"
"return s+\"|\"+p.list().join(\",\")+\"|\"+p.read(\"in/disk.txt\");")==
"true,true,false,false,true|A.txt,b.txt,in/disk.txt,ses/IŞIK.ogg|4|9,-1|light|from disk|\"../x\" is not a valid entry name|cannot delete \"none\" from the pack: file not found|A.txt,b.txt,in/disk.txt,ses/IŞIK.ogg|from disk");
}

TEST_CASE("a second pack object reads what the first wrote, and closing one leaves the storage to the other")
{
ScriptFixture fixture;
CHECK(text_of(fixture,
"pack p; if(!p.open(\"m.zpk\", \"k\", true))return p.error; p.add(\"x\", \"1\"); p.close();"
"pack q; if(!q.open(\"m.zpk\", \"k\"))return q.error;"
"pack r; if(!r.open(\"m.zpk\", \"k\"))return r.error;"
"string s=q.read(\"x\"); q.close();"
"return s+\",\"+q.is_open+\",\"+r.is_open+\",\"+r.read(\"x\");")=="1,false,true,1");
const std::string missing=text_of(fixture,"pack p; if(!p.open(\"m.zpk\", \"k\"))return p.error; string s; try{ p.read(\"missing\"); }catch{ s=exception_info(); } return s;");
CHECK(missing=="cannot read \"missing\" from the pack: file not found");
}

TEST_CASE("the script pack's open failures and a closed pack have exact texts")
{
ScriptFixture fixture;
CHECK(text_of(fixture,
"pack p; string s=p.open(\"none.zpk\", \"k\")+\",\"+p.error+\",\"+p.is_open;"
"s+=\"|\"+p.add(\"a\", \"b\")+\",\"+p.error+\",\"+p.exists(\"a\")+\",\"+p.count+\",\"+p.size(\"a\")+\",\"+p.wasted_bytes+\",\"+p.list().length();"
"if(!p.open(\"w.zpk\", \"right\", true))return p.error;"
"p.add(\"a\", \"b\");"
"pack q; s+=\"|\"+q.open(\"w.zpk\", \"wrong\")+\",\"+q.error;"
"write_file(\"plain.txt\", \"not a pack at all, but long enough to have a header, an index and a footer in it, which it has not: more bytes here\");"
"s+=\"|\"+q.open(\"plain.txt\", \"k\")+\",\"+q.error;"
"return s;")==
"false,cannot read \"none.zpk\": file not found,false|false,pack is not open,false,0,-1,0,0|false,wrong key or damaged pack|false,wrong key or damaged pack");
}

TEST_CASE("the script pack leaves deletion markers out of exists and list")
{
ScriptFixture fixture;
fs::create_directories(fixture.root());
{
const auto storage=make(fixture.root()/"marked.zpk",std::string("k"));
add(*storage,"a","alpha");
add(*storage,"b","beta");
REQUIRE(storage->add_deletion_marker("b"));
REQUIRE(storage->flush());
}
CHECK(text_of(fixture,"pack p; if(!p.open(\"marked.zpk\", \"k\"))return p.error; string s=p.exists(\"a\")+\",\"+p.exists(\"b\")+\",\"+p.list().join(\",\")+\",\"+p.count+\",\"+p.size(\"b\"); s+=\",\"+p.remove(\"b\")+\",\"+p.error; return s;")=="true,false,a,1,-1,false,cannot delete \"b\" from the pack: file not found");
}

TEST_CASE("the script pack names its own path when another program holds the pack")
{
ScriptFixture fixture;
fs::create_directories(fixture.root()/"saves");
{
const auto storage=make(fixture.root()/"saves"/"held.zpk",std::string("k"));
REQUIRE(storage->flush());
}
auto other=zodiac::platform::File::open(fixture.root()/"saves"/"held.zpk",zodiac::platform::FileAccess::read_write);
REQUIRE(other);
REQUIRE(*other->lock_exclusive());
// Opening and reading are never refused for the lock; the first change, a writable mount and compact are, with the script's path.
CHECK(text_of(fixture,"pack p; string s=p.open(\"saves\\\\held.zpk\", \"k\")+\",\"+p.count; s+=\"|\"+p.add(\"a.txt\", \"x\")+\",\"+p.error; s+=\"|\"+mount_pack(p, \"held/\", true)+\",\"+p.error; s+=\"|\"+p.compact()+\",\"+p.error; s+=\"|\"+mount_pack(p, \"held/\")+\",\"+p.exists(\"a.txt\"); return s;")=="true,0|false,\"saves\\held.zpk\" is in use by another program|false,\"saves\\held.zpk\" is in use by another program|false,\"saves\\held.zpk\" is in use by another program|true,false");
// Once the other program lets go, the same open pack takes the lock at its first change.
other->unlock();
CHECK(text_of(fixture,"pack p; p.open(\"saves/held.zpk\", \"k\"); string s=p.add(\"a.txt\", \"x\")+\",\"+p.flush(); p.close(); p.open(\"saves/held.zpk\", \"k\"); return s+\",\"+p.read(\"a.txt\");")=="true,true,x");
}

TEST_CASE("a pack is created whole under a temporary name, so a crashed create never blocks the next one")
{
TempDir dir;
const fs::path path=dir.path/"new.zpk";
fs::path temp=path;
temp+=".create.tmp";
const crypto::Key key=test_key(44);
// A crash in the middle of a create leaves the temporary file only, half written; the next create removes it and succeeds.
put_bytes(temp,"ZPK");
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
REQUIRE(storage->flush());
}
CHECK_FALSE(fs::exists(temp));
CHECK(read_ok(*reopen(path,key),"a")=="alpha");
// A create in progress in another program holds its temporary file's lock: this one is refused rather than removing it.
fs::path other=dir.path/"busy.zpk";
fs::path busy=other;
busy+=".create.tmp";
put_bytes(busy,"");
{
auto held=zodiac::platform::File::open(busy,zodiac::platform::FileAccess::read_write);
REQUIRE(held);
REQUIRE(*held->lock_exclusive());
const auto refused=pack::PackStorage::open(other,key,true,kFast);
REQUIRE_FALSE(refused);
CHECK(refused.error().in_use);
CHECK(fs::exists(busy));
CHECK_FALSE(fs::exists(other));
}
// What a crash can no longer leave at the pack's own name (an empty or header-only file, put there by something else) is no
// pack: create does not replace it, and it opens as damage.
const fs::path empty=dir.path/"empty.zpk";
put_bytes(empty,"");
CHECK(open_error(empty,key)==pack::kWrongKeyText);
const auto not_replaced=pack::PackStorage::open(empty,key,true,kFast);
REQUIRE_FALSE(not_replaced);
CHECK(not_replaced.error().failure.message==pack::kWrongKeyText);
CHECK(fs::file_size(empty)==0);
}

namespace {
// What a create at path reports when temp ("<path>.create.tmp") holds something that is no file: create_blocked with its own
// text (never in use), with nothing made at path.
void check_blocked(const fs::path& path,const fs::path& temp,const crypto::Key& key)
{
const auto blocked=pack::PackStorage::open(path,key,true,kFast);
REQUIRE_FALSE(blocked);
CHECK(blocked.error().create_blocked);
CHECK_FALSE(blocked.error().in_use);
// The storage may spell the folder its own way (Windows expands a short 8.3 temporary folder name), so the quoted path is
// compared as a file system name.
const std::string& message=blocked.error().failure.message;
const std::string tail="\""+std::string(pack::kCreateBlockedText);
REQUIRE(message.size()>tail.size()+1);
CHECK(message.front()=='"');
CHECK(message.ends_with(tail));
const fs::path named=zodiac::path_from_utf8(message.substr(1,message.size()-tail.size()-1));
CHECK(named.filename()==temp.filename());
CHECK(fs::equivalent(named.parent_path(),temp.parent_path()));
CHECK_FALSE(fs::exists(fs::symlink_status(path)));
}
}

TEST_CASE("something other than a file at the temporary name fails a create with its own text and is left there")
{
TempDir dir;
const crypto::Key key=test_key(46);
// A folder, with something in it: kept whole. Once it is gone, the create works.
const fs::path path=dir.path/"folder.zpk";
fs::path temp=path;
temp+=".create.tmp";
fs::create_directory(temp);
put_bytes(temp/"kept.txt","kept");
check_blocked(path,temp,key);
CHECK(fs::is_directory(temp));
CHECK(fs::exists(temp/"kept.txt"));
fs::remove_all(temp);
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
REQUIRE(storage->flush());
}
CHECK_FALSE(fs::exists(temp));
CHECK(read_ok(*reopen(path,key),"a")=="alpha");
#ifndef _WIN32
// A link to a file: the link stays, and the file it leads to is neither locked, nor removed, nor changed.
const fs::path target=dir.path/"target.bin";
put_bytes(target,"target");
const fs::path linked=dir.path/"linked.zpk";
fs::path link=linked;
link+=".create.tmp";
fs::create_symlink(target,link);
check_blocked(linked,link,key);
CHECK(fs::is_symlink(link));
CHECK(fs::read_symlink(link)==target);
auto target_file=zodiac::platform::File::open(target,zodiac::platform::FileAccess::read);
REQUIRE(target_file);
CHECK(*target_file->lock_exclusive());
CHECK(target_file->size()==6);
// A link that leads nowhere, and one to a folder.
const fs::path dangling=dir.path/"dangling.zpk";
fs::path nowhere=dangling;
nowhere+=".create.tmp";
fs::create_symlink(dir.path/"missing",nowhere);
check_blocked(dangling,nowhere,key);
CHECK(fs::is_symlink(fs::symlink_status(nowhere)));
const fs::path to_folder=dir.path/"to_folder.zpk";
fs::path folder_link=to_folder;
folder_link+=".create.tmp";
fs::create_directory_symlink(dir.path,folder_link);
check_blocked(to_folder,folder_link,key);
CHECK(fs::is_symlink(folder_link));
// A FIFO, which the probe must neither block on nor remove.
const fs::path piped=dir.path/"piped.zpk";
fs::path fifo=piped;
fifo+=".create.tmp";
REQUIRE(::mkfifo(fifo.c_str(),0600)==0);
check_blocked(piped,fifo,key);
CHECK(fs::is_fifo(fifo));
#endif
}

TEST_CASE("the script pack names its own temporary path when something other than a file blocks a create")
{
ScriptFixture fixture;
fs::create_directories(fixture.root()/"saves"/"new.zpk.create.tmp");
CHECK(text_of(fixture,"pack p; return p.open(\"saves/new.zpk\", \"k\", true)+\",\"+p.error;")=="false,\"saves/new.zpk.create.tmp\""+std::string(pack::kCreateBlockedText));
CHECK(fs::is_directory(fixture.root()/"saves"/"new.zpk.create.tmp"));
CHECK_FALSE(fs::exists(fixture.root()/"saves"/"new.zpk"));
}

#ifdef _WIN32
TEST_CASE("a create that meets a removed temporary file still held open (delete pending) fails with in_use, then works")
{
// Where deletes are not POSIX-style (FAT, the first Windows 10 releases), a removed file keeps its name until its last handle
// closes. A legacy FileDispositionInfo delete does the same on NTFS, so the case is made here: the losing create of a race holds
// its file, whose name the winner removed. Win32 reports that name as access denied; the create must say in use instead.
TempDir dir;
const crypto::Key key=test_key(47);
const fs::path path=dir.path/"pending.zpk";
fs::path temp=path;
temp+=".create.tmp";
auto held=zodiac::platform::File::open(temp,zodiac::platform::FileAccess::create_new);
REQUIRE(held);
REQUIRE(*held->lock_exclusive());
{
const HANDLE marker=CreateFileW(temp.c_str(),DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
REQUIRE(marker!=INVALID_HANDLE_VALUE);
FILE_DISPOSITION_INFO marked{TRUE};
const BOOL set=SetFileInformationByHandle(marker,FileDispositionInfo,&marked,sizeof marked);
CloseHandle(marker);
REQUIRE(set);
}
// The holder's own check, as the losing create makes it: its name leads to no file.
const auto identity=zodiac::platform::file_identity(temp);
REQUIRE_FALSE(identity);
CHECK(zodiac::platform::error_kind(identity.error())==zodiac::platform::ErrorKind::not_found);
const auto refused=pack::PackStorage::open(path,key,true,kFast);
REQUIRE_FALSE(refused);
CHECK(refused.error().in_use);
CHECK_FALSE(fs::exists(path));
held->close();
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
REQUIRE(storage->flush());
}
CHECK_FALSE(fs::exists(temp));
CHECK(read_ok(*reopen(path,key),"a")=="alpha");
}

TEST_CASE("a create in a folder that is being deleted fails at once with not_found, never in_use")
{
// The folder's legacy delete (FileDispositionInfo) with its handle still open leaves it delete pending: Win32 refuses every
// create in it as access denied, and a create of the temporary file once read that as "taken", round after round, until in_use.
TempDir dir;
const fs::path folder=dir.path/"going";
fs::create_directory(folder);
const HANDLE held=CreateFileW(folder.c_str(),DELETE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
REQUIRE(held!=INVALID_HANDLE_VALUE);
FILE_DISPOSITION_INFO marked{TRUE};
const BOOL set=SetFileInformationByHandle(held,FileDispositionInfo,&marked,sizeof marked);
if(!set)CloseHandle(held);
REQUIRE(set);
const auto refused=pack::PackStorage::open(folder/"save.zpk",test_key(48),true,kFast);
CloseHandle(held);
REQUIRE_FALSE(refused);
CHECK_FALSE(refused.error().in_use);
CHECK(refused.error().failure.code==FileError::not_found);
CHECK_FALSE(fs::exists(folder));
}
#endif

TEST_CASE("a compact's leftover goes once the pack is locked")
{
TempDir dir;
const fs::path path=dir.path/"left.zpk";
fs::path temp=path;
temp+=".compact.tmp";
const crypto::Key key=test_key(45);
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
}
put_bytes(temp,std::string(1000,'x'));
{
// A reader takes no lock, so it leaves the file alone.
const auto reader=pack::PackStorage::open(path,key,false,{},std::nullopt,pack::PackLock::at_first_change);
REQUIRE(reader);
CHECK(fs::exists(temp));
// Its first change takes the lock, which proves no compact is running.
add(**reader,"b","beta");
CHECK_FALSE(fs::exists(temp));
}
put_bytes(temp,"y");
CHECK(read_ok(*reopen(path,key),"b")=="beta");
CHECK_FALSE(fs::exists(temp));
}

namespace {
#ifndef _WIN32
constexpr char kHelperVariable[]="ZODIAC_PACK_HELPER";
#endif
// The helper's instruction, "<mode>|<pack path>", in the environment the child inherits (wide on Windows, so any path survives).
void set_helper(const std::string& value)
{
#ifdef _WIN32
const fs::path wide=zodiac::path_from_utf8(value);
REQUIRE(_wputenv_s(L"ZODIAC_PACK_HELPER",wide.c_str())==0);
#else
REQUIRE(setenv(kHelperVariable,value.c_str(),1)==0);
#endif
}
std::optional<std::string> helper_instruction()
{
#ifdef _WIN32
const wchar_t* value=_wgetenv(L"ZODIAC_PACK_HELPER");
if(!value||!*value)return std::nullopt;
return zodiac::path_to_utf8(fs::path(value));
#else
const char* value=std::getenv(kHelperVariable);
if(!value||!*value)return std::nullopt;
return std::string(value);
#endif
}
// Runs this test executable again as another program, for the helper test case only.
zodiac::platform::ProcessResult run_helper(const std::string& mode,const fs::path& path)
{
set_helper(mode+"|"+zodiac::path_to_utf8(path));
const std::vector<std::string> argv{zodiac::path_to_utf8(zodiac::platform::executable_path()),"--test-case=pack helper process*"};
auto result=zodiac::platform::run_process(argv);
set_helper("");
REQUIRE(result);
INFO(result->output);
return *result;
}
}

// R1 of fix-wave-3 end to end: two programs (pack_create_probe) create one pack at the same moment, round after round, both let go
// together by a go file once both are waiting. Each probe looks whether the pack is there and then waits for the other's look, so
// in every round both opens begin with no pack there, as creates, deterministically. Each round exactly one create succeeds and
// the other fails with in_use; the winner holds the pack until both have answered. Afterwards the pack's name leads to a whole
// pack (it opens, with its key, and holds nothing) and no temporary file of either create is left. Each round has a folder and a
// pack of its own, so nothing a scanner still holds from one round is in the next one's way.
TEST_CASE("two programs creating one pack at once: one creates it, the other is told in_use, and the name only ever gets a whole pack")
{
TempDir dir;
const fs::path probe=zodiac::path_from_utf8(ZODIAC_TEST_PACK_CREATE_PROBE);
crypto::Key key;
for(std::size_t i=0;i<key.size();++i)key[i]=static_cast<std::uint8_t>(0x3C^(i*11));
constexpr int rounds=30;
int first_won=0;
int raced=0;
for(int round=0;round<rounds;++round){
CAPTURE(round);
const fs::path signals=dir.path/("round "+std::to_string(round));
fs::create_directories(signals);
const fs::path path=signals/"raced.zpk";
fs::path temp=path;
temp+=".create.tmp";
const fs::path go=signals/"go";
const fs::path release=signals/"release";
const auto file_of=[&signals](int side,const char* what){return signals/(std::string(what)+" "+std::to_string(side));};
std::array<std::optional<std::expected<zodiac::platform::ProcessResult,std::string>>,2> results;
std::array<std::thread,2> threads;
for(int side=0;side<2;++side){
threads[static_cast<std::size_t>(side)]=std::thread([&,side]{
const std::vector<std::string> argv{zodiac::path_to_utf8(probe),zodiac::path_to_utf8(path),zodiac::path_to_utf8(file_of(side,"ready")),zodiac::path_to_utf8(go),zodiac::path_to_utf8(file_of(side,"checked")),zodiac::path_to_utf8(file_of(1-side,"checked")),zodiac::path_to_utf8(file_of(side,"done")),zodiac::path_to_utf8(release)};
results[static_cast<std::size_t>(side)]=zodiac::platform::run_process(argv);
});
}
// Released whatever happens below, so a failed check never leaves a probe waiting.
struct Release{
const fs::path& release;
const fs::path& go;
std::array<std::thread,2>& threads;
~Release()
{
// No REQUIRE here: this may run while a failed one unwinds.
std::ofstream{go,std::ios::binary};
std::ofstream{release,std::ios::binary};
for(std::thread& thread:threads)if(thread.joinable())thread.join();
}
} finish{release,go,threads};
const auto wait=[](const fs::path& file){
const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(60);
while(!fs::exists(file)&&std::chrono::steady_clock::now()<end)std::this_thread::sleep_for(std::chrono::milliseconds(1));
return fs::exists(file);
};
REQUIRE(wait(file_of(0,"ready")));
REQUIRE(wait(file_of(1,"ready")));
put_bytes(go,"go");
REQUIRE(wait(file_of(0,"done")));
REQUIRE(wait(file_of(1,"done")));
// Each done file: the outcome, then whether a pack was there as that probe looked, before either open.
std::array<std::string,2> outcomes;
std::array<bool,2> saw_none{};
for(int side=0;side<2;++side){
const std::string text=file_bytes(file_of(side,"done"));
const std::size_t cut=text.find('\n');
outcomes[static_cast<std::size_t>(side)]=text.substr(0,cut);
saw_none[static_cast<std::size_t>(side)]=cut!=std::string::npos&&text.substr(cut+1)=="none";
}
INFO(outcomes[0]<<" / "<<outcomes[1]);
CHECK(((outcomes[0]=="created"&&outcomes[1]=="in_use")||(outcomes[0]=="in_use"&&outcomes[1]=="created")));
first_won+=outcomes[0]=="created"?1:0;
raced+=saw_none[0]&&saw_none[1]?1:0;
put_bytes(release,"release");
for(std::thread& thread:threads)thread.join();
for(const auto& result:results){
REQUIRE(result);
REQUIRE(*result);
INFO((*result)->output);
CHECK((*result)->exit_code==0);
}
// A whole pack under the name, and nothing left under the temporary one.
CHECK(reopen(path,key)->list().empty());
CHECK_FALSE(fs::exists(temp));
}
MESSAGE("the first probe created the pack in "<<first_won<<" of "<<rounds<<" rounds; both opens began before the pack existed in "<<raced);
// The barrier makes every round one in which both opens began as creates with no pack there, the race R1 is about.
CHECK(raced==rounds);
}

// Not a test on its own: run by run_helper as a second program (it does nothing when ZODIAC_PACK_HELPER is not set).
TEST_CASE("pack helper process: opens the pack as a reader, reads it, then claims the write lock")
{
const auto instruction=helper_instruction();
if(!instruction)return;
const std::size_t bar=instruction->find('|');
REQUIRE(bar!=std::string::npos);
const std::string mode=instruction->substr(0,bar);
const fs::path path=zodiac::path_from_utf8(std::string_view(*instruction).substr(bar+1));
const auto storage=pack::PackStorage::open(path,test_key(43),false,{},std::nullopt,pack::PackLock::at_first_change);
REQUIRE(storage);
REQUIRE(read_ok(**storage,"a")=="alpha");
const auto claim=(*storage)->claim();
if(mode=="refused"){
REQUIRE_FALSE(claim);
REQUIRE(claim.error().in_use);
}
else{
REQUIRE(claim);
add(**storage,"helper","written");
REQUIRE((*storage)->flush());
}
MESSAGE("pack helper checked: " << mode);
}

TEST_CASE("two programs read one pack side by side, and only one of them writes it")
{
TempDir dir;
const fs::path path=dir.path/"two.zpk";
const crypto::Key key=test_key(43);
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
REQUIRE(storage->flush());
}
{
// Both read; the other program then writes (its claim is free), and this one's index is stale, so it may no longer write.
const auto reader=pack::PackStorage::open(path,key,false,{},std::nullopt,pack::PackLock::at_first_change);
REQUIRE(reader);
CHECK(read_ok(**reader,"a")=="alpha");
const auto written=run_helper("writes",path);
CHECK(written.exit_code==0);
CHECK(written.output.find("pack helper checked: writes")!=std::string::npos);
CHECK(read_ok(**reader,"a")=="alpha");
const auto stale=(*reader)->claim();
REQUIRE_FALSE(stale);
CHECK(stale.error().in_use);
}
{
// This program writes (it holds the lock); the other still opens and reads the pack, and only its claim is refused.
const auto writer=pack::PackStorage::open(path,key,false,{},std::nullopt,pack::PackLock::at_first_change);
REQUIRE(writer);
CHECK(read_ok(**writer,"helper")=="written");
REQUIRE((*writer)->claim());
const auto refused=run_helper("refused",path);
CHECK(refused.exit_code==0);
CHECK(refused.output.find("pack helper checked: refused")!=std::string::npos);
}
}

TEST_CASE("a pack read by one program and written by another: the reader is never refused, a stale writer is")
{
TempDir dir;
const fs::path path=dir.path/"shared.zpk";
const crypto::Key key=test_key(41);
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
REQUIRE(storage->flush());
}
// Another program's write lock (an independent open: the lock belongs to the open, as flock and LockFileEx do).
auto other=zodiac::platform::File::open(path,zodiac::platform::FileAccess::read_write);
REQUIRE(other);
REQUIRE(*other->lock_exclusive());
{
const auto reader=pack::PackStorage::open(path,key,false,{},std::nullopt,pack::PackLock::at_first_change);
REQUIRE(reader);
CHECK(read_ok(**reader,"a")=="alpha");
const auto claim=(*reader)->claim();
REQUIRE_FALSE(claim);
CHECK(claim.error().in_use);
CHECK_FALSE((*reader)->add("b",std::as_bytes(std::span("beta",4)),0));
// at_open is refused at the open, as before.
REQUIRE((*reader)->close());
const auto writer=pack::PackStorage::open(path,key,false);
REQUIRE_FALSE(writer);
CHECK(writer.error().in_use);
}
other->unlock();
// A reader that opened before another program changed the pack refuses to write over the index it read.
const auto stale=pack::PackStorage::open(path,key,false,{},std::nullopt,pack::PackLock::at_first_change);
REQUIRE(stale);
{
// The other program's change: appended to the file and flushed, as a second copy of the game would.
auto changer=zodiac::platform::File::open(path,zodiac::platform::FileAccess::read_write);
REQUIRE(changer);
const std::uint64_t end=changer->size();
const std::array<std::byte,3> more{std::byte{1},std::byte{2},std::byte{3}};
REQUIRE(changer->write_at(end,more));
}
const auto claim=(*stale)->claim();
REQUIRE_FALSE(claim);
CHECK(claim.error().in_use);
CHECK(read_ok(**stale,"a")=="alpha");
}

TEST_CASE("a reader whose pack file another program replaced (a compact) never writes into the old file")
{
TempDir dir;
const fs::path path=dir.path/"replaced.zpk";
const crypto::Key key=test_key(46);
{
const auto storage=make(path,key);
add(*storage,"a","alpha");
REQUIRE(storage->flush());
}
const auto reader=pack::PackStorage::open(path,key,false,{},std::nullopt,pack::PackLock::at_first_change);
REQUIRE(reader);
// The same bytes under a new identity, as another program's compact leaves it: size and tail alike, only the file differs.
const fs::path copy=dir.path/"copy.zpk";
put_bytes(copy,file_bytes(path));
std::error_code error;
REQUIRE(zodiac::platform::replace_file(copy,path,error));
const auto claim=(*reader)->claim();
REQUIRE_FALSE(claim);
CHECK(claim.error().in_use);
// Reading goes on from the file it opened.
CHECK(read_ok(**reader,"a")=="alpha");
}
