#include <core/vfs/vfs.hpp>
#include <core/text.hpp>
#include <core/vfs/folder_source.hpp>
#include <core/vfs/host_source.hpp>
#include <platform/clock.hpp>
#include <platform/entropy.hpp>
#include <platform/file.hpp>
#include <algorithm>
#include <atomic>
#include <exception>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace zodiac::vfs {
namespace {
// Set while this thread's decide holds every tracked source's changes (its fallback), so the lookups made inside it take nothing more.
thread_local bool t_holding_changes=false;
#if defined(ZODIAC_TEST_HOOKS)
std::atomic<void (*)(void*)> decide_hook{nullptr};
std::atomic<void*> decide_hook_context{nullptr};
std::atomic<std::uint64_t> decide_fallback_count{0};
std::atomic<void (*)(void*)> held_hook{nullptr};
std::atomic<void*> held_hook_context{nullptr};
void run_decide_hook()
{
if(const auto hook=decide_hook.load())hook(decide_hook_context.load());
}
void run_held_hook()
{
if(const auto hook=held_hook.load())hook(held_hook_context.load());
}
void count_decide_fallback() noexcept
{
decide_fallback_count.fetch_add(1);
}
#endif
bool fall_through(FileError error) noexcept
{
return error==FileError::not_found||error==FileError::not_a_directory;
}
std::size_t segment_count(std::string_view relative) noexcept
{
return relative.empty()?0:static_cast<std::size_t>(std::ranges::count(relative,'/'))+1;
}
// The end of the first count segments of relative (count at least 1), or npos when it has fewer.
std::size_t prefix_end(std::string_view relative,std::size_t count) noexcept
{
std::size_t at=0;
for(;;){
const std::size_t cut=relative.find('/',at);
if(--count==0)return cut==std::string_view::npos?relative.size():cut;
if(cut==std::string_view::npos)return std::string_view::npos;
at=cut+1;
}
}
std::string quote_path(std::string_view path)
{
std::string text;
text.reserve(path.size()+2);
text.push_back('"');
text.append(one_line(path)).push_back('"');
return text;
}
std::unexpected<Failure> failed(FileError code)
{
return std::unexpected(Failure{code,{}});
}
// Runs one file operation; anything it throws (an allocation failure, a logic error) becomes io, so no C++ exception reaches a script
// binding or a plugin call, and dev mode logs what it was. The Failure built here allocates nothing.
template<class Body>
auto guarded(const Vfs& vfs,std::string_view operation,std::string_view path,Body&& body) noexcept->decltype(body())
{
try{
return body();
}
catch(...){
vfs.report_internal_error(operation,path);
return failed(FileError::io);
}
}
std::unexpected<MoveFailure> move_failed(Failure failure,bool to)
{
return std::unexpected(MoveFailure{std::move(failure),to});
}
// guarded for the two-path operations.
template<class Body>
auto guarded_move(const Vfs& vfs,std::string_view operation,std::string_view path,Body&& body) noexcept->decltype(body())
{
try{
return body();
}
catch(...){
vfs.report_internal_error(operation,path);
return std::unexpected(MoveFailure{Failure{FileError::io,{}},false});
}
}
// Whether host files from_file and to_file (of the script's paths from and to) are one file (two mounts of one folder, a host
// path and a mount, a link to the other; links are followed). A missing to is another file; an identity that cannot be read
// otherwise is a failure of its side with its whole text (`cannot read` from, `cannot write` to), never a guess, so nothing is
// renamed over, replaced or removed on an unknown identity.
std::expected<bool,MoveFailure> same_file(std::string_view from,std::string_view to,const std::filesystem::path& from_file,const std::filesystem::path& to_file)
{
const auto first=platform::file_identity(from_file);
if(!first){
const FileError code=detail::file_error(first.error());
return move_failed(Failure{code,failure_text(FileAction::read,from,Failure{code,{}})},false);
}
const auto second=platform::file_identity(to_file);
if(!second){
if(platform::error_kind(second.error())==platform::ErrorKind::not_found)return false;
const FileError code=detail::file_error(second.error());
return move_failed(Failure{code,failure_text(FileAction::write,to,Failure{code,{}})},true);
}
return *first==*second;
}
// A new temporary name (make_temp_name: now and 32 random bits; an invalid name to every script, listing and lookup).
std::string temp_name()
{
static std::atomic<std::uint32_t> fallback{0};
std::uint32_t bits=0;
if(!platform::fill_entropy(&bits,sizeof bits))bits=fallback.fetch_add(0x9E3779B9u,std::memory_order_relaxed)^static_cast<std::uint32_t>(platform::monotonic_us());
return make_temp_name(platform::utc_now_ms()/1000,bits);
}
// Holds a temporary name (hold_temp) for the life of the object, so no scan removes the file meanwhile.
class HeldTemp{
public:
explicit HeldTemp(std::string name):name_(std::move(name)){hold_temp(name_);}
~HeldTemp(){release_temp(name_);}
HeldTemp(const HeldTemp&)=delete;
HeldTemp& operator=(const HeldTemp&)=delete;
const std::string& name() const noexcept{return name_;}
private:
std::string name_;
};
// How a temporary file is made: it replaces final (whose POSIX mode it takes once complete; it starts private, 0600, when final
// exists), and is flushed to the device when sync is set.
struct TempPlan{
const std::filesystem::path* final=nullptr;
bool replacing=false;
bool sync=false;
};
// The file a replacement takes the place of: what a link at target names (so a write through a link changes that file, as a
// write in place does), or target itself (a dangling link included).
std::expected<std::filesystem::path,std::error_code> replacement_target(const std::filesystem::path& target)
{
if(!platform::is_link(target))return target;
std::error_code error;
std::filesystem::path real=std::filesystem::canonical(target,error);
if(!error)return real;
if(platform::error_kind(error)==platform::ErrorKind::not_found)return target;
return std::unexpected(error);
}
// What writing the temporary file gave: a system error (EEXIST: the name is taken, another is tried; from: it was from that
// failed), or a failure of its own (a read of from).
struct TempWrite{
std::error_code system;
bool from=false;
std::optional<MoveFailure> failure;
};
// Replaces host file target with a new file that write(temp, plan, made) makes beside it (FileAccess::create_new or create_private,
// or copy_file's create_new), setting made once the file exists, by replace_file: the target is the old file or the complete new
// one, never a part. The name is held from before the file exists until it is renamed or removed; the temporary file is removed
// (read-only or not) after any failure, and only when the write made it.
// The new file takes target's POSIX mode before the rename, and a failure to give it aborts the replace. Without sync the result
// survives a crash of the game, not necessarily one of the system; with sync the new file's data is flushed before the rename and
// its folder (POSIX) after it.
template<class Write>
std::expected<void,MoveFailure> replace_host(const std::filesystem::path& target,bool sync,Write&& write)
{
const auto final=replacement_target(target);
if(!final)return move_failed(Failure{detail::file_error(final.error()),{}},true);
const TempPlan plan{&*final,platform::stat_path(*final).has_value(),sync};
for(int attempt=0;;++attempt){
const HeldTemp held(temp_name());
const std::filesystem::path temp=final->parent_path()/std::filesystem::path(held.name());
// A write that throws (no memory) leaves no part of its temporary file behind either; the throw goes on to the caller's guard.
// Only a file the write made (made, set as soon as it exists) is removed then: a throw before that leaves the name alone.
TempWrite done;
bool made=false;
try{
done=write(temp,plan,made);
}
catch(...){
if(made)platform::discard_file(temp);
throw;
}
const bool taken=done.system&&platform::error_kind(done.system)==platform::ErrorKind::exists;
if(taken&&attempt<8)continue;
if(done.failure||done.system){
// Only a file this write made is ours to remove; a name another writer holds (taken) is not.
if(made)platform::discard_file(temp);
if(done.failure)return std::unexpected(std::move(*done.failure));
return move_failed(Failure{detail::file_error(done.system),{}},!done.from);
}
std::error_code error;
if(!platform::replace_file(temp,*final,error)){
platform::discard_file(temp);
return move_failed(Failure{detail::file_error(error),{}},true);
}
if(sync)if(const std::error_code synced=platform::sync_directory(final->parent_path()))return move_failed(Failure{detail::file_error(synced),{}},true);
return {};
}
}
// Opens a new temporary file as plan says.
std::expected<platform::File,std::error_code> open_temp(const std::filesystem::path& temp,const TempPlan& plan)
{
return platform::File::open(temp,plan.replacing?platform::FileAccess::create_private:platform::FileAccess::create_new);
}
// Ends a temporary file's writing as plan says: the final file's mode, then the flush.
std::error_code finish_temp(platform::File& file,const TempPlan& plan)
{
if(const std::error_code error=file.copy_mode(*plan.final))return error;
if(plan.sync)if(auto synced=file.sync_data();!synced)return synced.error();
return {};
}
// Writes bytes into a new file temp (made: replace_host's).
TempWrite write_bytes(const std::filesystem::path& temp,const TempPlan& plan,bool& made,std::span<const std::byte> bytes)
{
TempWrite done;
auto file=open_temp(temp,plan);
if(!file){
done.system=file.error();
return done;
}
made=true;
if(auto written=file->write_at(0,bytes);!written)done.system=written.error();
else done.system=finish_temp(*file,plan);
return done;
}
// Copies reader's bytes into a new file temp (made: replace_host's).
TempWrite write_reader(const std::filesystem::path& temp,const TempPlan& plan,bool& made,Reader& reader,std::byte* buffer,std::size_t chunk)
{
TempWrite done;
auto file=open_temp(temp,plan);
if(!file){
done.system=file.error();
return done;
}
made=true;
const std::uint64_t size=reader.size();
for(std::uint64_t at=0;at<size;){
const auto wanted=static_cast<std::size_t>(std::min<std::uint64_t>(chunk,size-at));
const std::int64_t got=reader.read_at(at,{buffer,wanted});
if(got<0){
done.failure=MoveFailure{Failure{read_error(got),{}},false};
return done;
}
if(got==0)break;
if(auto written=file->write_at(at,{buffer,static_cast<std::size_t>(got)});!written){
done.system=written.error();
return done;
}
at+=static_cast<std::uint64_t>(got);
}
done.system=finish_temp(*file,plan);
return done;
}
// What a copy through the sources moves per read and write, through one buffer per thread made by its first such copy.
constexpr std::size_t copy_chunk=262144;
std::byte* copy_buffer()
{
thread_local std::unique_ptr<std::byte[]> buffer;
if(!buffer)buffer=std::make_unique_for_overwrite<std::byte[]>(copy_chunk);
return buffer.get();
}
std::string read_only_text(std::string_view path)
{
return quote_path(path)+" is in a read-only pack; save files in data:/ instead";
}
// FNV-1a over the mount, a separator no UTF-8 text holds, and the relative path, then a final mix; never 0 (an empty slot).
std::uint64_t path_hash(std::string_view mount,std::string_view relative) noexcept
{
std::uint64_t hash=0xCBF29CE484222325u;
const auto add=[&hash](unsigned char byte){
hash^=byte;
hash*=0x100000001B3u;
};
for(const char c:mount)add(static_cast<unsigned char>(c));
add(0xFF);
for(const char c:relative)add(static_cast<unsigned char>(c));
hash^=hash>>33;
hash*=0xFF51AFD7ED558CCDu;
hash^=hash>>33;
return hash?hash:1;
}
}

std::string_view reason_text(FileError error) noexcept
{
switch(error){
case FileError::not_found:
return "file not found";
case FileError::access_denied:
return "access denied";
case FileError::damaged:
return "damaged data";
case FileError::is_directory:
return "is a directory";
case FileError::not_a_directory:
return "not a directory";
case FileError::read_only_pack:
return "in a read-only pack";
case FileError::bad_path:
return "invalid path";
case FileError::ambiguous:
return "ambiguous name";
case FileError::not_empty:
return "directory not empty";
case FileError::disk_full:
return "disk full";
default:
return "input/output error";
}
}

FileError read_error(std::int64_t result) noexcept
{
const std::int64_t code=-result;
return code>=1&&code<=static_cast<std::int64_t>(FileError::disk_full)?static_cast<FileError>(code):FileError::io;
}

std::string failure_text(FileAction action,std::string_view path,const Failure& failure)
{
if(!failure.message.empty())return failure.message;
const std::string_view verb=action==FileAction::read?"cannot read ":action==FileAction::write?"cannot write ":action==FileAction::remove?"cannot delete ":"cannot create ";
const std::string_view reason=reason_text(failure.code);
std::string text;
text.reserve(verb.size()+path.size()+reason.size()+4);
text.append(verb).append(quote_path(path)).append(": ").append(reason);
return text;
}

bool Source::real_spelling(std::string_view,std::string&)
{
return false;
}

std::optional<std::pair<std::string,std::string>> Source::ambiguous_names(std::string_view)
{
return std::nullopt;
}

std::expected<std::uint64_t,FileError> WriteTarget::append(std::span<const std::byte> bytes)
{
const std::uint64_t at=size();
if(at>std::numeric_limits<std::uint64_t>::max()-bytes.size())return std::unexpected(FileError::io);
if(!bytes.empty())if(auto written=write_at(at,bytes);!written)return std::unexpected(written.error());
return at+bytes.size();
}

bool WriteTarget::discard()
{
return false;
}

bool WriteTarget::made() const
{
return true;
}

std::expected<bool,MoveError> Source::rename(std::string_view,std::string_view)
{
return false;
}


std::expected<std::optional<std::filesystem::path>,FileError> Source::host_file(std::string_view,bool)
{
return std::nullopt;
}

void Source::forget(std::string_view)
{
}

std::optional<std::int64_t> Source::before_change(std::string_view)
{
return std::nullopt;
}

void Source::changed(std::string_view relative,std::optional<std::int64_t>,bool)
{
forget(relative);
}

std::uint64_t Source::max_file_size() const noexcept
{
return std::numeric_limits<std::uint64_t>::max();
}

bool Source::implied_folders() const noexcept
{
return false;
}

EntriesBelow Source::count_below(std::string_view)
{
return {};
}

void Source::markers_below(std::string_view,std::vector<std::string>&)
{
}

bool Source::holds_markers() const noexcept
{
return false;
}

std::uint64_t Source::change_generation() const noexcept
{
return 0;
}

void Source::hold_changes() noexcept
{
}

void Source::release_changes() noexcept
{
}

const void* Source::changes_owner() const noexcept
{
return this;
}

void Source::files_below(std::string_view relative,std::vector<std::string>& out)
{
// Depth first through an explicit stack of (the folder below the source's root, the same folder below relative).
std::vector<std::pair<std::string,std::string>> folders{{std::string(relative),std::string()}};
std::vector<EntryInfo> entries;
while(!folders.empty()){
auto [at,rest]=std::move(folders.back());
folders.pop_back();
entries.clear();
if(!list(at,entries))continue;
for(EntryInfo& entry:entries){
std::string name=rest.empty()?entry.name:rest+"/"+entry.name;
if(entry.kind==EntryKind::directory)folders.emplace_back(at.empty()?entry.name:at+"/"+entry.name,std::move(name));
else if(entry.kind==EntryKind::file)out.push_back(std::move(name));
}
}
}

std::expected<void,FileError> Source::remove_directory_leaving(std::string_view relative,const std::vector<std::string>&)
{
return remove_directory(relative,true);
}

Vfs::Vfs():table_(std::make_shared<const Table>()),host_(std::make_shared<HostSource>()),checked_(std::make_unique<std::atomic<std::uint64_t>[]>(checked_slots))
{
}

Vfs::~Vfs()=default;

std::shared_ptr<const Vfs::Table> Vfs::snapshot() const
{
const std::shared_lock lock(table_mutex_);
return table_;
}

template<class Visit>
bool Vfs::visit_covering(const Table& table,const VfsPath& p,Visit&& visit)
{
for(auto it=table.mounts.rbegin();it!=table.mounts.rend();++it){
const Mount& mount=**it;
if(mount.mount!=p.mount||!mount.alive())continue;
std::string_view sub=p.relative;
if(mount.at_segments){
const std::size_t end=prefix_end(p.relative,mount.at_segments);
if(end==std::string_view::npos)continue;
const std::string_view prefix=std::string_view(p.relative).substr(0,end);
if(prefix!=mount.at&&fold_name(prefix)!=mount.at_fold)continue;
sub=end==p.relative.size()?std::string_view():std::string_view(p.relative).substr(end+1);
}
if(visit(Target{&mount,sub}))return true;
}
return false;
}

bool Vfs::leads_to_mount(const Table& table,const VfsPath& p)
{
const std::size_t count=segment_count(p.relative);
// A mount point at p or below it: only such a mount can make p a mount folder.
const auto deep=[&](const std::shared_ptr<const Mount>& entry){
const Mount& mount=*entry;
return mount.at_segments>=count&&mount.mount==p.mount&&mount.alive();
};
// The usual table (every mount at the root of its mount) answers here for any path below the root, comparing no name.
if(std::ranges::none_of(table.mounts,deep))return false;
if(!count)return true;
// Folded on the stack for every usual path; a longer one into a string.
char buffer[512];
std::string long_fold;
std::string_view fold;
const std::size_t length=fold_into(p.relative,buffer,sizeof buffer);
if(length==SIZE_MAX){
long_fold=fold_name(p.relative);
fold=long_fold;
}
else fold=std::string_view(buffer,length);
return std::ranges::any_of(table.mounts,[&](const std::shared_ptr<const Mount>& entry){
if(!deep(entry))return false;
return std::string_view(entry->at_fold).substr(0,prefix_end(entry->at_fold,count))==fold;
});
}

Vfs::Seen Vfs::folder_seen(Source& source,std::string_view sub)
{
const auto info=source.stat(sub);
return info&&info->marked?Seen::marked_directory:Seen::directory;
}

struct Vfs::ShownMemo{
struct Key{
const Mount* mount;
std::string fold;
bool operator==(const Key&) const=default;
};
struct Hash{
std::size_t operator()(const Key& key) const noexcept
{
return std::hash<std::string_view>{}(key.fold)^(std::hash<const void*>{}(key.mount)*0x9e3779b97f4a7c15u);
}
};
std::unordered_map<Key,bool,Hash> shown;
};

template<class Ask,class Start>
Vfs::Decided Vfs::decide(const Table& table,const VfsPath& p,const Mount* after,Ask&& ask,ShownMemo* memo,Start start)
{
// One moment (the guarantee in vfs.hpp's Threads paragraph). Each source answers on its own, so a lookup that asks several could
// mix two moments: a writable pack that held only markers answers nothing, a write there turns one marker into a file, and the older
// read-only pack's folder, counting one marker fewer, is taken for shown (a racing delete_directory failed with read_only_pack). So:
// - Optimistic attempts (kOptimistic): the change counts (Source::change_generation) of the table's marker-holding sources, the
//   only ones whose changes can make another mount's entry look shown or hidden, are read before an attempt and again after it
//   when it asked more than one mount or decided a folder (folder_shown reads other sources too). Equal counts mean no change
//   happened in between (they only grow, so no A-B-A), and the answer is that of one moment. Otherwise the attempt is dropped,
//   with what it decided about folders, and made again.
// - Then the fallback: every tracked source's changes are held (Source::hold_changes, in the order of changes_owner, so two
//   lookups never wait on each other; a change waits only for the hold) and one attempt decides on the frozen state. Lookups made
//   inside it (folder_shown's own decides) see nothing change and take nothing more.
// The usual lookup (one mount answers, or a table without packs) reads the counts once, compares nothing and allocates nothing; up
// to kTracked sources are tracked on the stack, and a table with more goes straight to the fallback, which allocates.
constexpr int kOptimistic=4;
constexpr std::size_t kTracked=32;
std::optional<ShownMemo> own;
bool asked_several=false;
bool decided_folder=false;
const auto attempt=[&]()->Decided{
start();
Decided decided;
bool past=after==nullptr;
// A newer deletion marker hides the older files of the name, not its folders.
bool hidden=false;
int asked=0;
asked_several=false;
decided_folder=false;
// Made by the first folder this lookup decides, when no caller's memo is given.
const auto shown=[&](const Target& target){
decided_folder=true;
if(!memo)memo=&own.emplace();
return folder_shown(table,p,target.mount,target.sub,memo);
};
visit_covering(table,p,[&](const Target& target){
if(!past){
past=target.mount==after;
return false;
}
asked_several=++asked>1;
const Seen seen=ask(target);
switch(seen){
case Seen::none:
return false;
case Seen::marker:
hidden=true;
return false;
case Seen::file:
if(hidden)return false;
break;
case Seen::directory:
if(!shown(target))return false;
break;
case Seen::marked_directory:
// Not shown, the folder is no folder, and its marker still hides the older files of the name.
if(!shown(target)){
hidden=true;
return false;
}
decided=Decided{target,Seen::directory};
return true;
case Seen::stop:
break;
}
decided=Decided{target,seen};
return true;
});
return decided;
};
// Inside a fallback's hold nothing tracked can change: one attempt is the answer.
if(t_holding_changes)return attempt();
std::array<const Source*,kTracked> sources;
std::array<std::uint64_t,kTracked> counts;
std::size_t tracked=0;
bool too_many=false;
for(const auto& entry:table.mounts){
const Mount& mount=*entry;
if(!mount.alive()||!mount.source->holds_markers())continue;
if(tracked==kTracked){
too_many=true;
break;
}
sources[tracked++]=mount.source.get();
}
if(tracked==0)return attempt();
if(!too_many){
for(int round=0;round<kOptimistic;++round){
for(std::size_t i=0;i<tracked;++i)counts[i]=sources[i]->change_generation();
Decided decided=attempt();
if(!asked_several&&!decided_folder)return decided;
#if defined(ZODIAC_TEST_HOOKS)
run_decide_hook();
#endif
bool same=true;
for(std::size_t i=0;i<tracked&&same;++i)same=sources[i]->change_generation()==counts[i];
if(same)return decided;
// The sources changed under this attempt: what it decided about folders no longer holds either.
if(memo)memo->shown.clear();
}
}
#if defined(ZODIAC_TEST_HOOKS)
count_decide_fallback();
#endif
// Every marker-holding source of the table, once per owner, in the owners' order.
std::vector<std::pair<const void*,Source*>> held;
held.reserve(table.mounts.size());
for(const auto& entry:table.mounts){
const Mount& mount=*entry;
if(mount.alive()&&mount.source->holds_markers())held.emplace_back(mount.source->changes_owner(),mount.source.get());
}
std::sort(held.begin(),held.end(),[](const auto& a,const auto& b){return std::less<const void*>{}(a.first,b.first);});
held.erase(std::unique(held.begin(),held.end(),[](const auto& a,const auto& b){return a.first==b.first;}),held.end());
struct Hold{
std::vector<std::pair<const void*,Source*>>& held;
explicit Hold(std::vector<std::pair<const void*,Source*>>& sources) noexcept:held(sources)
{
for(auto& [owner,source]:held)source->hold_changes();
t_holding_changes=true;
}
~Hold()
{
t_holding_changes=false;
for(auto it=held.rbegin();it!=held.rend();++it)it->second->release_changes();
}
} hold(held);
#if defined(ZODIAC_TEST_HOOKS)
run_held_hook();
#endif
if(memo)memo->shown.clear();
return attempt();
}

bool Vfs::folder_shown(const Table& table,const VfsPath& p,const Mount* mount,std::string_view sub,ShownMemo* memo)
{
// A mount's own folder is a mount folder; a host folder's folders exist on their own.
if(sub.empty()||!mount->source->implied_folders())return true;
// A newer mount that answered nothing for p holds no shown file below it (it would have the folder then), so a file of mount
// below p is hidden exactly when a newer mount holds a marker of its name. One lookup per mount decides the usual case: more
// files here than newer markers below p, so at least one file is shown whatever they hide.
const std::uint64_t files=mount->source->count_below(sub).files;
std::uint64_t markers=0;
visit_covering(table,p,[&](const Target& target){
if(target.mount==mount)return true;
markers+=target.mount->source->count_below(target.sub).markers;
return false;
});
if(files>markers)return true;
// Past the counts, every (mount, folder) is decided once per lookup: the files below it decide deeper folders the same way.
std::optional<ShownMemo> own;
if(!memo)memo=&own.emplace();
ShownMemo::Key key{mount,fold_name(p.relative)};
if(const auto found=memo->shown.find(key);found!=memo->shown.end())return found->second;
// Otherwise only the files the newer markers below p name (each mount visits only that folder's markers; each name once) can
// be hidden. Each one that is a file of this mount is decided as stat decides it (decide, so a newer folder that is also a
// marker counts exactly as in a lookup), and the folder is shown while one file of it is left.
std::vector<std::string> candidates;
std::unordered_set<std::string> seen;
std::vector<std::string> names;
visit_covering(table,p,[&](const Target& target){
if(target.mount==mount)return true;
names.clear();
target.mount->source->markers_below(target.sub,names);
const std::size_t skip=segment_count(target.sub);
for(std::string& name:names){
// The marker's name below p: its first segments are target.sub's (by fold).
const std::size_t start=skip?prefix_end(name,skip):std::string::npos;
if(skip&&start>=name.size())continue;
std::string rest=skip?name.substr(start+1):std::move(name);
if(!rest.empty()&&seen.insert(fold_name(rest)).second)candidates.push_back(std::move(rest));
}
return false;
});
std::uint64_t hidden=0;
std::string relative;
VfsPath file;
file.mount=p.mount;
for(const std::string& rest:candidates){
relative.assign(sub).push_back('/');
relative.append(rest);
const auto info=mount->source->stat(relative);
if(!info||info->kind!=EntryKind::file)continue;
file.relative.assign(p.relative).push_back('/');
file.relative.append(rest);
// A failure decides nothing here: the file then counts as shown (a folder too many is safe).
const Decided decided=decide(table,file,nullptr,[](const Target& target){
const auto got=target.mount->source->stat(target.sub);
if(!got)return fall_through(got.error())?Seen::none:Seen::stop;
return seen_of(*got);
},memo);
if(decided.seen==Seen::stop||(decided.seen==Seen::file&&decided.target.mount==mount))continue;
++hidden;
}
const bool result=files>hidden;
memo->shown.emplace(std::move(key),result);
return result;
}

std::expected<void,Vfs::MountError> Vfs::try_mount(std::string_view at,std::shared_ptr<Source> source,bool writable,const void* owner) noexcept
{
if(!source)return std::unexpected(MountError::bad_point);
try{
auto parsed=parse_path(at,false);
if(!parsed)return std::unexpected(MountError::bad_point);
auto entry=std::make_shared<Mount>();
entry->mount=std::move(parsed->mount);
entry->at=std::move(parsed->relative);
entry->at_fold=fold_name(entry->at);
entry->at_segments=segment_count(entry->at);
entry->source=std::move(source);
entry->writable=writable;
entry->owner=owner;
const std::lock_guard writer(writer_mutex_);
const std::shared_ptr<const Table> current=snapshot();
std::size_t live=0;
for(const auto& mount:current->mounts){
if(!mount->alive())continue;
++live;
if(owner&&mount->owner==owner&&mount->mount==entry->mount&&mount->at_fold==entry->at_fold)return std::unexpected(MountError::taken);
}
// The mounts unmount marked gone are left out here.
auto next=std::make_shared<Table>();
next->mounts.reserve(live+1);
for(const auto& mount:current->mounts)if(mount->alive())next->mounts.push_back(mount);
next->mounts.push_back(std::move(entry));
std::shared_ptr<const Table> replaced=std::move(next);
{
const std::unique_lock lock(table_mutex_);
table_.swap(replaced);
}
// The old table (now in replaced) is released here, outside the lock.
return {};
}
catch(...){
return std::unexpected(MountError::out_of_memory);
}
}

std::size_t Vfs::unmount(const void* owner) noexcept
{
if(!owner)return 0;
std::size_t removed=0;
try{
// Serialized with try_mount, so a mount made before this call is always seen. (Only a failing system lock could stop it.)
const std::lock_guard writer(writer_mutex_);
const std::shared_ptr<const Table> current=snapshot();
// The part that must happen allocates nothing: every lookup skips a mount marked gone from here on.
for(const auto& mount:current->mounts)if(mount->owner==owner&&mount->live.exchange(false,std::memory_order_acq_rel))++removed;
if(!removed)return 0;
// Dropping them from the table (and so releasing their sources) needs a new table; without memory for it they stay, marked
// gone, until a later mount or unmount rebuilds the table.
try{
auto next=std::make_shared<Table>();
next->mounts.reserve(current->mounts.size());
for(const auto& mount:current->mounts)if(mount->alive())next->mounts.push_back(mount);
std::shared_ptr<const Table> replaced=std::move(next);
{
const std::unique_lock lock(table_mutex_);
table_.swap(replaced);
}
}
catch(...){
}
}
catch(...){
}
return removed;
}

std::expected<VfsPath,std::string> Vfs::parse(std::string_view path) const noexcept
{
try{
return parse_path(path,host_paths());
}
catch(...){
try{
return std::unexpected(quote_path(path)+" is not a valid file name");
}
catch(...){
return std::unexpected(std::string());
}
}
}

void Vfs::report_internal_error(std::string_view operation,std::string_view path) const noexcept
{
if(!dev_mode()||!log_)return;
// A log handler that throws in turn is swallowed: nothing may leave here.
try{
std::string what="unknown exception";
try{
throw;
}
catch(const std::exception& exception){
what=exception.what();
}
catch(...){
}
std::string line="error: internal error in ";
line.append(operation).append(" of ").append(quote_path(path)).append(": ").append(what);
log_(ZODIAC_LOG_ERROR,line);
}
catch(...){
}
}

bool Vfs::mount_folder(std::string_view at,const std::filesystem::path& host,bool writable,const void* owner)
{
try{
return mount(at,std::make_shared<FolderSource>(host,!writable),writable,owner);
}
catch(...){
return false;
}
}

std::expected<VfsPath,Failure> Vfs::parse_failure(std::string_view path) const
{
auto parsed=parse_path(path,host_paths());
if(!parsed)return std::unexpected(Failure{FileError::bad_path,std::move(parsed.error())});
return std::move(*parsed);
}

Failure Vfs::ambiguous_failure(std::string_view path,const Target& target) const
{
Failure failure{FileError::ambiguous,quote_path(path)};
const auto names=target.mount->source->ambiguous_names(target.sub);
if(!names){
failure.message.append(" matches more than one name; rename one of them");
return failure;
}
std::string prefix=target.mount->mount=="data:"?"data:/":"";
if(!target.mount->at.empty())prefix.append(target.mount->at).push_back('/');
// The path names nothing itself: only the one entry the file system takes it for is there to name.
if(names->first.empty()){
failure.message.append(" matches the existing ").append(quote_path(prefix+names->second)).append(" on this file system; use another name or rename that one");
return failure;
}
failure.message.append(" matches both ").append(quote_path(prefix+names->first)).append(" and ").append(quote_path(prefix+names->second)).append("; rename one of them");
return failure;
}

void Vfs::warn(std::string_view line) const
{
if(log_)log_(ZODIAC_LOG_WARNING,line);
}

bool Vfs::checked(std::uint64_t hash) const noexcept
{
for(std::size_t i=0;i<checked_probes;++i){
const std::uint64_t slot=checked_[(hash+i)&(checked_slots-1)].load(std::memory_order_relaxed);
if(slot==hash)return true;
if(slot==0)return false;
}
return false;
}

void Vfs::remember_checked(std::uint64_t hash) noexcept
{
for(std::size_t i=0;i<checked_probes;++i){
std::atomic<std::uint64_t>& slot=checked_[(hash+i)&(checked_slots-1)];
std::uint64_t seen=slot.load(std::memory_order_relaxed);
if(seen==hash)return;
if(seen==0&&(slot.compare_exchange_strong(seen,hash,std::memory_order_relaxed)||seen==hash))return;
}
// The run is full: the newest path takes its first slot.
checked_[hash&(checked_slots-1)].store(hash,std::memory_order_relaxed);
}

void Vfs::check_spelling(std::string_view path,const VfsPath& p,const Target& target) noexcept
{
if(!dev_mode()||target.sub.empty())return;
try{
const std::uint64_t hash=path_hash(p.mount,p.relative);
if(checked(hash))return;
std::string real;
const bool differs=target.mount->source->real_spelling(target.sub,real);
remember_checked(hash);
if(!differs)return;
{
std::string key;
key.reserve(p.mount.size()+p.relative.size());
key.append(p.mount).append(p.relative);
const std::lock_guard lock(warned_mutex_);
if(spelling_warned_.contains(key))return;
if(spelling_warned_.size()<max_warned)spelling_warned_.insert(std::move(key));
}
std::string shown=target.mount->mount=="data:"?"data:/":"";
if(!target.mount->at.empty())shown.append(target.mount->at).push_back('/');
shown.append(real);
std::string line="warning: ";
line.append(quote_path(path)).append(" was found as ").append(quote_path(shown)).append("; use the real name, other systems may not find it");
warn(line);
}
catch(...){
// Advisory only: the lookup it follows has already succeeded and stays a success.
report_internal_error("the spelling check",path);
}
}

void Vfs::check_release_pack(std::string_view path,const VfsPath& p,const Source* written) noexcept
{
if(!dev_mode()||!release_pack_check_||!p.mount.empty())return;
// Only a write that lands in a folder is one the release would refuse: a write a writable pack the script mounted takes works there too.
if(!dynamic_cast<const FolderSource*>(written))return;
try{
if(!release_pack_check_(p.relative))return;
{
const std::lock_guard lock(warned_mutex_);
if(pack_warned_.contains(p.relative))return;
if(pack_warned_.size()<max_warned)pack_warned_.insert(p.relative);
}
std::string line="warning: ";
line.append(quote_path(path)).append(" is written in a folder here, but the release puts it in a read-only pack, where writing fails; save files in data:/ instead");
warn(line);
}
catch(...){
// Advisory only: the file is already open for writing, and that result stands.
report_internal_error("the release pack check",path);
}
}

std::expected<EntryInfo,Failure> Vfs::stat(std::string_view path)
{
return guarded(*this,"stat",path,[&]()->std::expected<EntryInfo,Failure>{
const auto p=parse_failure(path);
if(!p)return std::unexpected(p.error());
if(p->mount=="host:"){
auto info=host_->stat(p->relative);
if(!info)return failed(info.error());
if(p->folder&&info->kind!=EntryKind::directory)return failed(FileError::not_a_directory);
return std::move(*info);
}
const std::shared_ptr<const Table> table=snapshot();
// A mount folder is a folder, whatever a source holds there (with a source's time when one has the folder).
const bool mount_folder=leads_to_mount(*table,*p);
const auto as_folder=[&]{
EntryInfo info;
info.kind=EntryKind::directory;
const std::size_t slash=p->relative.rfind('/');
info.name=slash==std::string::npos?p->relative:p->relative.substr(slash+1);
return info;
};
EntryInfo info;
std::optional<Failure> failure;
const Decided decided=decide(*table,*p,nullptr,[&](const Target& target){
auto got=target.mount->source->stat(target.sub);
if(!got){
if(fall_through(got.error()))return Seen::none;
failure=got.error()==FileError::ambiguous?ambiguous_failure(path,target):Failure{got.error(),{}};
return Seen::stop;
}
info=std::move(*got);
return seen_of(info);
});
if(mount_folder)return decided.seen==Seen::directory?info:as_folder();
if(decided.seen==Seen::stop)return std::unexpected(std::move(*failure));
if(decided.seen==Seen::none)return failed(FileError::not_found);
if(p->folder&&decided.seen!=Seen::directory)return failed(FileError::not_a_directory);
check_spelling(path,*p,decided.target);
return info;
});
}

std::expected<std::shared_ptr<Reader>,Failure> Vfs::open_read(std::string_view path)
{
return guarded(*this,"open_read",path,[&]()->std::expected<std::shared_ptr<Reader>,Failure>{
const auto p=parse_failure(path);
if(!p)return std::unexpected(p.error());
if(p->folder)return failed(FileError::is_directory);
if(p->mount=="host:"){
auto reader=host_->open_read(p->relative);
if(!reader)return failed(reader.error());
return std::move(*reader);
}
const std::shared_ptr<const Table> table=snapshot();
if(leads_to_mount(*table,*p))return failed(FileError::is_directory);
std::shared_ptr<Reader> reader;
std::optional<Failure> failure;
const Decided decided=decide(*table,*p,nullptr,[&](const Target& target){
auto got=target.mount->source->open_read(target.sub);
if(got){
// A null reader is a deletion marker.
if(!*got)return Seen::marker;
reader=std::move(*got);
return Seen::file;
}
if(got.error()==FileError::is_directory)return folder_seen(*target.mount->source,target.sub);
if(fall_through(got.error()))return Seen::none;
failure=got.error()==FileError::ambiguous?ambiguous_failure(path,target):Failure{got.error(),{}};
return Seen::stop;
});
switch(decided.seen){
case Seen::file:
check_spelling(path,*p,decided.target);
return reader;
case Seen::directory:
return failed(FileError::is_directory);
case Seen::stop:
return std::unexpected(std::move(*failure));
default:
return failed(FileError::not_found);
}
});
}

std::expected<std::unique_ptr<WriteTarget>,Failure> Vfs::open_write(std::string_view path,WriteMode mode)
{
return guarded(*this,"open_write",path,[&]()->std::expected<std::unique_ptr<WriteTarget>,Failure>{
const auto p=parse_failure(path);
if(!p)return std::unexpected(p.error());
if(p->folder)return failed(FileError::is_directory);
if(p->mount=="host:"){
auto target=host_->open_write(p->relative,mode);
if(!target)return failed(target.error());
return std::move(*target);
}
const std::shared_ptr<const Table> table=snapshot();
const auto route=writing_route(*table,path,*p);
if(!route)return std::unexpected(route.error());
const Target& target=*route;
Source& source=*target.mount->source;
const auto fail=[&](FileError error)->std::unexpected<Failure>{
return std::unexpected(error==FileError::ambiguous?ambiguous_failure(path,target):Failure{error,{}});
};
std::unique_ptr<WriteTarget> writer;
if(mode!=WriteMode::truncate){
// "a" and "r+" continue the file the path reads: when the mount written lacks it, that is an older mount's, whose bytes
// start the new one (a pack written over the game folder appends to the folder's log, not to nothing). A marker in the
// mount written means the name is gone, so nothing older is asked.
const auto info=source.stat(target.sub);
if(!info&&!fall_through(info.error()))return fail(info.error());
if(!info){
auto seed=older_reader(*table,path,*p,target.mount);
if(!seed)return std::unexpected(std::move(seed.error()));
if(*seed){
// A seed larger than one file of this source can hold is refused as a full disk would be, before the target is made or anything
// is allocated for the copy (a pack's file holds at most pack::kMaxPackWriteBytes).
if((*seed)->size()>source.max_file_size())return failed(FileError::disk_full);
// "a" opens its copy for appending too (a host file: O_APPEND, or the write-at-end offset), so its later writes go to the real
// end, after whatever another writer appends to the new copy meanwhile. The copy itself is appended too, so no positional write
// ever reaches an append-mode target: into the new, empty file that puts the bytes where write_at would, and should another
// writer make the file between the stat above and this open, its bytes are kept and the copy follows them on every system alike.
// "r+" opens its copy with WriteMode::seed: should another writer make the file between the stat and this open, that file is
// opened as it is and is the one "r+" continues, neither emptied nor seeded.
const bool appending=mode==WriteMode::append;
auto made=source.open_write(target.sub,appending?WriteMode::append:WriteMode::seed);
if(!made)return fail(made.error());
writer=std::move(*made);
if(appending||writer->made())if(auto copied=fill(**seed,*writer,appending);!copied){
// A file this open made for the copy is not left behind with a part of it, and only that file goes: one another writer
// made under the name meanwhile, which this open found and appended to, stays (WriteTarget::discard). A pack stores
// nothing before commit, so there it is only the target that goes.
const std::optional<std::int64_t> before=source.before_change(target.sub);
if(writer->discard())source.changed(target.sub,before,true);
writer.reset();
return failed(copied.error().code);
}
}
}
}
if(!writer){
auto made=source.open_write(target.sub,mode);
if(!made)return fail(made.error());
writer=std::move(*made);
}
check_release_pack(path,*p,&source);
check_spelling(path,*p,target);
return writer;
});
}

std::expected<Vfs::Target,Failure> Vfs::writing_route(const Table& table,std::string_view path,const VfsPath& p) const
{
// A mount folder is a folder, whatever a source holds there.
if(leads_to_mount(table,p))return failed(FileError::is_directory);
bool covered=false;
std::optional<Failure> failure;
Target found;
visit_covering(table,p,[&](const Target& target){
covered=true;
if(target.mount->writable){
found=target;
return true;
}
// A read-only mount above the one written decides when it has the name: the write would be hidden under it. A deletion
// marker counts too: the file written below it would stay hidden, so the write would succeed and never be read back. A
// folder no file of which is shown any more is no folder.
const auto info=target.mount->source->stat(target.sub);
if(!info){
if(fall_through(info.error()))return false;
failure=info.error()==FileError::ambiguous?ambiguous_failure(path,target):Failure{info.error(),{}};
return true;
}
if(info->kind==EntryKind::directory){
if(folder_shown(table,p,target.mount,target.sub))failure=Failure{FileError::is_directory,{}};
// A folder not shown passes the write on, unless a marker of the name lies there too (as a marker alone would refuse it).
else if(!info->marked)return false;
else failure=Failure{FileError::read_only_pack,read_only_text(path)};
return true;
}
failure=Failure{FileError::read_only_pack,read_only_text(path)};
return true;
});
if(failure)return std::unexpected(std::move(*failure));
if(found.mount)return found;
if(covered)return std::unexpected(Failure{FileError::read_only_pack,read_only_text(path)});
return failed(FileError::not_found);
}

bool Vfs::older_provides(const Table& table,const VfsPath& p,const Mount* newer)
{
bool past=false;
bool provides=false;
visit_covering(table,p,[&](const Target& target){
if(!past){
past=target.mount==newer;
return false;
}
const auto info=target.mount->source->stat(target.sub);
if(!info){
if(fall_through(info.error()))return false;
// Unknown (ambiguous, a failure): a marker too many is safe, a file shown again is not.
provides=true;
return true;
}
// A folder of that fold is no file a marker would hide: the search goes on to the older mounts, unless a marker of the name
// lies there too (it hides them already).
if(info->kind==EntryKind::directory){
if(!info->marked)return false;
provides=false;
return true;
}
provides=info->kind==EntryKind::file;
return true;
});
return provides;
}

std::expected<std::shared_ptr<Reader>,Failure> Vfs::older_reader(const Table& table,std::string_view path,const VfsPath& p,const Mount* newer) const
{
std::shared_ptr<Reader> reader;
std::optional<Failure> failure;
const Decided decided=decide(table,p,newer,[&](const Target& target){
auto got=target.mount->source->open_read(target.sub);
if(got){
if(!*got)return Seen::marker;
reader=std::move(*got);
return Seen::file;
}
if(got.error()==FileError::is_directory)return folder_seen(*target.mount->source,target.sub);
if(fall_through(got.error()))return Seen::none;
failure=got.error()==FileError::ambiguous?ambiguous_failure(path,target):Failure{got.error(),{}};
return Seen::stop;
});
switch(decided.seen){
case Seen::file:
return reader;
case Seen::directory:
return failed(FileError::is_directory);
case Seen::stop:
return std::unexpected(std::move(*failure));
default:
return std::shared_ptr<Reader>();
}
}

std::expected<void,MoveError> Vfs::fill(Reader& in,WriteTarget& out,bool append)
{
const std::uint64_t size=in.size();
std::byte* const buffer=size?copy_buffer():nullptr;
for(std::uint64_t done=0;done<size;){
const auto wanted=static_cast<std::size_t>(std::min<std::uint64_t>(copy_chunk,size-done));
const std::int64_t got=in.read_at(done,{buffer,wanted});
if(got<0)return std::unexpected(MoveError{read_error(got),false});
if(got==0)break;
const std::span<const std::byte> piece{buffer,static_cast<std::size_t>(got)};
if(append){
if(auto put=out.append(piece);!put)return std::unexpected(MoveError{put.error(),true});
}
else if(auto put=out.write_at(done,piece);!put)return std::unexpected(MoveError{put.error(),true});
done+=static_cast<std::size_t>(got);
}
return {};
}

std::expected<void,Failure> Vfs::remove(std::string_view path)
{
return guarded(*this,"remove",path,[&]()->std::expected<void,Failure>{
const auto p=parse_failure(path);
if(!p)return std::unexpected(p.error());
if(p->folder)return failed(FileError::is_directory);
if(p->mount=="host:"){
if(auto removed=host_->remove(p->relative,false);!removed)return failed(removed.error());
return {};
}
const std::shared_ptr<const Table> table=snapshot();
if(leads_to_mount(*table,*p))return failed(FileError::is_directory);
std::optional<Failure> failure;
// The first mount that decides the name (decide: a deletion marker means its file is gone from every older one too).
const Decided decided=decide(*table,*p,nullptr,[&](const Target& target){
const auto info=target.mount->source->stat(target.sub);
if(!info){
if(fall_through(info.error()))return Seen::none;
failure=info.error()==FileError::ambiguous?ambiguous_failure(path,target):Failure{info.error(),{}};
return Seen::stop;
}
return seen_of(*info);
});
if(decided.seen==Seen::stop)return std::unexpected(std::move(*failure));
if(decided.seen==Seen::none)return failed(FileError::not_found);
const Target& target=decided.target;
if(!target.mount->writable)return std::unexpected(Failure{FileError::read_only_pack,read_only_text(path)});
// The spelling is checked before the entry is gone (dev mode only).
check_spelling(path,*p,target);
// An older mount that still has a file of the name would show it again: a source that can leave a marker leaves one.
auto removed=target.mount->source->remove(target.sub,older_provides(*table,*p,target.mount));
if(!removed)return std::unexpected(removed.error()==FileError::ambiguous?ambiguous_failure(path,target):Failure{removed.error(),{}});
return {};
});
}

std::expected<Vfs::End,Failure> Vfs::reading_end(const Table& table,std::string_view path,const VfsPath& p,bool removing) const
{
if(p.mount=="host:")return End{host_.get(),nullptr,p.relative};
if(leads_to_mount(table,p))return failed(FileError::is_directory);
std::optional<Failure> failure;
const Decided decided=decide(table,p,nullptr,[&](const Target& target){
const auto info=target.mount->source->stat(target.sub);
if(!info){
if(fall_through(info.error()))return Seen::none;
failure=info.error()==FileError::ambiguous?ambiguous_failure(path,target):Failure{info.error(),{}};
return Seen::stop;
}
return seen_of(*info);
});
switch(decided.seen){
case Seen::file:
if(removing&&!decided.target.mount->writable)return std::unexpected(Failure{FileError::read_only_pack,read_only_text(path)});
return End{decided.target.mount->source.get(),decided.target.mount,decided.target.sub};
case Seen::directory:
return failed(FileError::is_directory);
case Seen::stop:
return std::unexpected(std::move(*failure));
default:
return failed(FileError::not_found);
}
}

std::expected<Vfs::End,Failure> Vfs::writing_end(const Table& table,std::string_view path,const VfsPath& p) const
{
if(p.mount=="host:")return End{host_.get(),nullptr,p.relative};
const auto route=writing_route(table,path,p);
if(!route)return std::unexpected(route.error());
return End{route->mount->source.get(),route->mount,route->sub};
}

Failure Vfs::end_failure(std::string_view path,const End& end,FileError code) const
{
if(code==FileError::ambiguous&&end.mount)return ambiguous_failure(path,Target{end.mount,end.sub});
return Failure{code,{}};
}

void Vfs::written(std::string_view path,const VfsPath& p,const End& end) noexcept
{
check_release_pack(path,p,end.source);
if(end.mount)check_spelling(path,p,Target{end.mount,end.sub});
}

std::expected<bool,MoveFailure> Vfs::rename(std::string_view from,std::string_view to)
{
return guarded_move(*this,"rename",from,[&]()->std::expected<bool,MoveFailure>{
const auto old_path=parse_failure(from);
if(!old_path)return move_failed(old_path.error(),false);
const auto new_path=parse_failure(to);
if(!new_path)return move_failed(new_path.error(),true);
if(old_path->folder)return move_failed(Failure{FileError::is_directory,{}},false);
if(new_path->folder)return move_failed(Failure{FileError::is_directory,{}},true);
const std::shared_ptr<const Table> table=snapshot();
const auto source=reading_end(*table,from,*old_path,true);
if(!source)return move_failed(source.error(),false);
const auto target=writing_end(*table,to,*new_path);
if(!target)return move_failed(target.error(),true);
if(source->mount)check_spelling(from,*old_path,Target{source->mount,source->sub});
// One source renames itself, and a source with host files compares both sides as below on the paths it resolves anyway
// (Source::rename), so the paths are not resolved twice.
if(source->source==target->source){
const auto renamed=source->source->rename(source->sub,target->sub);
if(!renamed){
const bool on_to=renamed.error().to;
return move_failed(end_failure(on_to?to:from,on_to?*target:*source,renamed.error().code),on_to);
}
if(*renamed)written(to,*new_path,*target);
return *renamed;
}
// Two sources with host files are compared first: one identity is one file (two mounts of one folder, a host path and a mount, a
// link to the other), and renaming it onto itself would at best do nothing and at worst (a link renamed over its own target) lose
// it, so nothing is done.
const auto old_file=source->source->host_file(source->sub,false);
if(!old_file)return move_failed(end_failure(from,*source,old_file.error()),false);
if(!*old_file)return false;
const auto new_file=target->source->host_file(target->sub,true);
if(!new_file)return move_failed(end_failure(to,*target,new_file.error()),true);
if(!*new_file)return false;
const auto same=same_file(from,to,**old_file,**new_file);
if(!same)return std::unexpected(same.error());
if(*same)return true;
const std::optional<std::filesystem::path>& new_host=*new_file;
const std::optional<std::int64_t> old_before=source->source->before_change(source->sub);
const std::optional<std::int64_t> new_before=target->source->before_change(target->sub);
std::error_code error;
if(!platform::replace_file(**old_file,*new_host,error)){
if(platform::error_kind(error)==platform::ErrorKind::cross_device)return false;
return move_failed(Failure{detail::file_error(error),{}},platform::stat_path(**old_file).has_value());
}
source->source->changed(source->sub,old_before,true);
target->source->changed(target->sub,new_before,false);
written(to,*new_path,*target);
return true;
});
}

std::expected<bool,MoveFailure> Vfs::copy_file(std::string_view from,std::string_view to,bool sync)
{
const auto old_path=parse_failure(from);
if(!old_path)return move_failed(old_path.error(),false);
const auto new_path=parse_failure(to);
if(!new_path)return move_failed(new_path.error(),true);
if(old_path->folder)return move_failed(Failure{FileError::is_directory,{}},false);
if(new_path->folder)return move_failed(Failure{FileError::is_directory,{}},true);
{
const std::shared_ptr<const Table> table=snapshot();
const auto source=reading_end(*table,from,*old_path,false);
if(!source)return move_failed(source.error(),false);
const auto target=writing_end(*table,to,*new_path);
if(!target)return move_failed(target.error(),true);
const auto old_file=source->source->host_file(source->sub,false);
if(!old_file)return move_failed(end_failure(from,*source,old_file.error()),false);
const auto new_file=target->source->host_file(target->sub,true);
if(!new_file)return move_failed(end_failure(to,*target,new_file.error()),true);
if(*new_file){
// A host file target is replaced by a complete new file: never left half overwritten.
if(*old_file){
const auto same=same_file(from,to,**old_file,**new_file);
if(!same)return std::unexpected(same.error());
if(*same)return true;
}
std::expected<void,MoveFailure> replaced;
const std::optional<std::int64_t> before=target->source->before_change(target->sub);
if(*old_file){
// The system's copy makes the temporary file itself (O_EXCL, CREATE_NEW), so it is never handed an existing file.
replaced=replace_host(**new_file,sync,[&](const std::filesystem::path& temp,const TempPlan& plan,bool& made){
const platform::CopyResult copied=platform::copy_file(**old_file,temp,platform::CopyOptions{true,plan.final,plan.sync,&made});
return TempWrite{copied.error,copied.from_failed,std::nullopt};
});
}
else{
const auto reader=open_read(from);
if(!reader)return move_failed(reader.error(),false);
std::byte* const buffer=copy_buffer();
replaced=replace_host(**new_file,sync,[&](const std::filesystem::path& temp,const TempPlan& plan,bool& made){return write_reader(temp,plan,made,**reader,buffer,copy_chunk);});
}
if(!replaced){
target->source->forget(target->sub);
return std::unexpected(replaced.error());
}
target->source->changed(target->sub,before,false);
written(to,*new_path,*target);
return false;
}
}
// A target without host files: a write target's bytes take the entry's place only at commit (Source's contract), so a failure
// leaves the old entry whole.
const auto reader=open_read(from);
if(!reader)return move_failed(reader.error(),false);
auto writer=open_write(to,WriteMode::truncate);
if(!writer)return move_failed(writer.error(),true);
if(auto pumped=pump(**reader,**writer,sync);!pumped)return std::unexpected(std::move(pumped.error()));
return false;
}

std::expected<void,MoveFailure> Vfs::pump(Reader& in,WriteTarget& out,bool sync)
{
if(auto filled=fill(in,out);!filled)return move_failed(Failure{filled.error().code,{}},filled.error().to);
if(auto committed=out.commit();!committed)return move_failed(Failure{committed.error(),{}},true);
if(sync)if(auto synced=out.sync();!synced)return move_failed(Failure{synced.error(),{}},true);
return {};
}

std::expected<void,MoveFailure> Vfs::write_from(std::string_view path,Reader& from,bool sync)
{
return guarded_move(*this,"write_from",path,[&]()->std::expected<void,MoveFailure>{
const auto p=parse_failure(path);
if(!p)return move_failed(p.error(),true);
if(p->folder)return move_failed(Failure{FileError::is_directory,{}},true);
{
const std::shared_ptr<const Table> table=snapshot();
const auto target=writing_end(*table,path,*p);
if(!target)return move_failed(target.error(),true);
const auto file=target->source->host_file(target->sub,true);
if(!file)return move_failed(end_failure(path,*target,file.error()),true);
if(*file){
const std::optional<std::int64_t> before=target->source->before_change(target->sub);
const auto replaced=replace_host(**file,sync,[&](const std::filesystem::path& temp,const TempPlan& plan,bool& made){return write_reader(temp,plan,made,from,copy_buffer(),copy_chunk);});
if(!replaced){
target->source->forget(target->sub);
return std::unexpected(replaced.error());
}
target->source->changed(target->sub,before,false);
written(path,*p,*target);
return {};
}
}
// A target without host files takes the bytes at commit (Source's contract).
auto writer=open_write(path,WriteMode::truncate);
if(!writer)return move_failed(writer.error(),true);
return pump(from,**writer,sync);
});
}

std::expected<std::optional<Vfs::HostFile>,Failure> Vfs::host_file(std::string_view path,bool for_write)
{
return guarded(*this,"host_file",path,[&]()->std::expected<std::optional<HostFile>,Failure>{
const auto p=parse_failure(path);
if(!p)return std::unexpected(p.error());
if(p->folder)return failed(FileError::is_directory);
const std::shared_ptr<const Table> table=snapshot();
const auto end=for_write?writing_end(*table,path,*p):reading_end(*table,path,*p,false);
if(!end)return std::unexpected(end.error());
const auto file=end->source->host_file(end->sub,for_write);
if(!file)return std::unexpected(end_failure(path,*end,file.error()));
if(!*file)return std::optional<HostFile>();
const bool writable=end->mount?end->mount->writable&&!end->source->read_only():true;
return std::optional<HostFile>(HostFile{std::move(**file),writable});
});
}

void Vfs::forget(std::string_view path) noexcept
{
try{
const auto p=parse(path);
if(!p||p->mount=="host:")return;
const std::shared_ptr<const Table> table=snapshot();
visit_covering(*table,*p,[&](const Target& target){
target.mount->source->forget(target.sub);
return false;
});
}
catch(...){
report_internal_error("forget",path);
}
}

std::expected<void,Failure> Vfs::write_file(std::string_view path,std::span<const std::byte> bytes,bool sync)
{
return guarded(*this,"write_file",path,[&]()->std::expected<void,Failure>{
const auto p=parse_failure(path);
if(!p)return std::unexpected(p.error());
if(p->folder)return failed(FileError::is_directory);
{
const std::shared_ptr<const Table> table=snapshot();
const auto target=writing_end(*table,path,*p);
if(!target)return std::unexpected(target.error());
const auto file=target->source->host_file(target->sub,true);
if(!file)return std::unexpected(end_failure(path,*target,file.error()));
if(*file){
const std::optional<std::int64_t> before=target->source->before_change(target->sub);
const auto replaced=replace_host(**file,sync,[&](const std::filesystem::path& temp,const TempPlan& plan,bool& made){return write_bytes(temp,plan,made,bytes);});
if(!replaced){
target->source->forget(target->sub);
return std::unexpected(replaced.error().failure);
}
target->source->changed(target->sub,before,false);
written(path,*p,*target);
return {};
}
}
// A target without host files takes the bytes at commit (Source's contract).
auto writer=open_write(path,WriteMode::truncate);
if(!writer)return std::unexpected(writer.error());
if(!bytes.empty())if(auto put=(*writer)->write_at(0,bytes);!put)return failed(put.error());
if(auto committed=(*writer)->commit();!committed)return failed(committed.error());
if(sync)if(auto synced=(*writer)->sync();!synced)return failed(synced.error());
return {};
});
}

std::expected<void,MoveFailure> Vfs::copy(std::string_view from,std::string_view to,bool sync)
{
return guarded_move(*this,"copy",from,[&]()->std::expected<void,MoveFailure>{
const auto copied=copy_file(from,to,sync);
if(!copied)return std::unexpected(copied.error());
return {};
});
}

std::expected<void,MoveFailure> Vfs::move(std::string_view from,std::string_view to,bool sync)
{
return guarded_move(*this,"move",from,[&]()->std::expected<void,MoveFailure>{
// A rename moves no data, so sync only concerns the copy a move between volumes or sources falls back to.
const auto renamed=rename(from,to);
if(!renamed)return std::unexpected(renamed.error());
if(*renamed)return {};
const auto copied=copy_file(from,to,sync);
if(!copied)return std::unexpected(copied.error());
// One file on both sides: removing from would remove it.
if(*copied)return {};
if(auto removed=remove(from);!removed)return std::unexpected(MoveFailure{std::move(removed.error()),false,true});
return {};
});
}

std::expected<std::vector<std::string>,Failure> Vfs::list(std::string_view path,ListKind kind,std::string_view pattern)
{
return guarded(*this,"list",path,[&]()->std::expected<std::vector<std::string>,Failure>{
const auto p=parse_failure(path);
if(!p)return std::unexpected(p.error());
std::vector<EntryInfo> entries;
// ranks[i] is the rank of entries[i]'s lister: 0 the mount folders, then 1 the newest covering mount, 2 the one below it...; the
// lowest rank that decides a fold gives it. listers[rank] is that mount (none for rank 0, and for the host source).
std::vector<std::uint32_t> ranks;
std::vector<Target> listers(1);
std::shared_ptr<const Table> table;
if(p->mount=="host:"){
if(auto listed=host_->list(p->relative,entries);!listed)return failed(listed.error());
ranks.resize(entries.size(),1);
listers.emplace_back();
}
else{
table=snapshot();
// The folder itself must be one, as stat would find it: a mount folder, or a shown folder that a mount decides.
if(!leads_to_mount(*table,*p)){
std::optional<Failure> failure;
// A mount that meets a file where the folder should be: when no mount decides, the answer is not_a_directory.
// Of the attempt that answers only: each attempt starts it anew (decide's start).
bool met_file=false;
const Decided decided=decide(*table,*p,nullptr,[&](const Target& target){
const auto info=target.mount->source->stat(target.sub);
if(!info){
met_file=met_file||info.error()==FileError::not_a_directory;
if(fall_through(info.error()))return Seen::none;
failure=info.error()==FileError::ambiguous?ambiguous_failure(path,target):Failure{info.error(),{}};
return Seen::stop;
}
return seen_of(*info);
},nullptr,[&]{met_file=false;});
if(decided.seen==Seen::stop)return std::unexpected(std::move(*failure));
if(decided.seen==Seen::file)return failed(FileError::not_a_directory);
if(decided.seen!=Seen::directory)return failed(met_file?FileError::not_a_directory:FileError::not_found);
check_spelling(path,*p,decided.target);
}
std::optional<Failure> failure;
visit_covering(*table,*p,[&](const Target& target){
auto listed=target.mount->source->list(target.sub,entries);
// What it appended (a failed listing may have appended deletion markers, which still hide older names).
ranks.resize(entries.size(),static_cast<std::uint32_t>(listers.size()));
listers.push_back(target);
if(listed||fall_through(listed.error()))return false;
failure=listed.error()==FileError::ambiguous?ambiguous_failure(path,target):Failure{listed.error(),{}};
return true;
});
if(failure)return std::unexpected(std::move(*failure));
// The mount folders directly in the folder: rank 0, ahead of every source.
const std::size_t count=segment_count(p->relative);
const std::string fold=count?fold_name(p->relative):std::string();
for(const auto& entry:table->mounts){
const Mount& mount=*entry;
if(mount.mount!=p->mount||mount.at_segments<=count||!mount.alive())continue;
if(count&&std::string_view(mount.at_fold).substr(0,prefix_end(mount.at_fold,count))!=fold)continue;
const std::size_t start=count?prefix_end(mount.at,count)+1:0;
const std::size_t end=prefix_end(mount.at,count+1);
EntryInfo& info=entries.emplace_back();
info.kind=EntryKind::directory;
info.name=mount.at.substr(start,end-start);
ranks.push_back(0);
}
}
const bool want_files=kind==ListKind::files;
const bool every=pattern=="*";
const std::string pattern_fold=every?std::string():fold_name(pattern);
// Every kind takes part, so a newer mount's folder hides an older file of its fold (and the other way round) and a marker
// hides the older files; the kind is checked only once the mount deciding a fold is known.
struct Named{
std::string fold;
std::uint32_t rank;
std::string name;
EntryKind kind;
};
std::vector<Named> names;
names.reserve(entries.size());
for(std::size_t i=0;i<entries.size();++i){
EntryInfo& entry=entries[i];
if(entry.kind!=EntryKind::file&&entry.kind!=EntryKind::directory&&entry.kind!=EntryKind::deleted)continue;
// A FolderSource listing carries the folds its cache already holds.
std::string fold=entry.fold.empty()?fold_name(entry.name):std::move(entry.fold);
if(!every&&!glob_match(pattern_fold,fold))continue;
names.push_back(Named{std::move(fold),ranks[i],std::move(entry.name),entry.kind});
}
std::ranges::sort(names,{},[](const Named& named){return std::tie(named.fold,named.rank,named.name);});
std::vector<std::string> result;
result.reserve(names.size());
// A child folder's path, for folder_shown (reused).
VfsPath child;
child.mount=p->mount;
std::string child_sub;
// Whether the folder named name that lister holds is shown (always for a mount folder and the host source).
const auto shown=[&](std::uint32_t rank,std::string_view name){
const Target& lister=listers[rank];
if(!lister.mount)return true;
child.relative.assign(p->relative);
if(!child.relative.empty())child.relative.push_back('/');
child.relative.append(name);
child_sub.assign(lister.sub);
if(!child_sub.empty())child_sub.push_back('/');
child_sub.append(name);
return folder_shown(*table,child,lister.mount,child_sub);
};
// One fold across mounts, as a lookup decides it: the first rank (newest first) with a shown folder, or with a file no newer
// marker hides, gives its entries of the kind asked for (every spelling it has, so a folder holding two is shown whole: its
// files only when no newer marker hides them); a rank with only a marker hides the older files and passes on.
for(std::size_t i=0;i<names.size();){
std::size_t end=i+1;
while(end<names.size()&&names[end].fold==names[i].fold)++end;
bool hidden=false;
for(std::size_t first=i;first<end;){
std::size_t last=first+1;
while(last<end&&names[last].rank==names[first].rank)++last;
const auto begin=names.begin()+static_cast<std::ptrdiff_t>(first);
const auto stop=names.begin()+static_cast<std::ptrdiff_t>(last);
const auto folder=std::find_if(begin,stop,[](const Named& named){return named.kind==EntryKind::directory;});
const bool folder_shows=folder!=stop&&shown(folder->rank,folder->name);
const bool file_shows=!hidden&&std::any_of(begin,stop,[](const Named& named){return named.kind==EntryKind::file;});
if(folder_shows||file_shows){
const std::size_t before=result.size();
for(auto it=begin;it!=stop;++it){
if(want_files?it->kind!=EntryKind::file||hidden:it->kind!=EntryKind::directory||!folder_shows)continue;
if(result.size()==before||it->name!=result.back())result.push_back(std::move(it->name));
}
break;
}
hidden=hidden||std::any_of(begin,stop,[](const Named& named){return named.kind==EntryKind::deleted;});
first=last;
}
i=end;
}
return result;
});
}

std::expected<void,Failure> Vfs::create_directory(std::string_view path,bool recursive)
{
return guarded(*this,"create_directory",path,[&]()->std::expected<void,Failure>{
const auto p=parse_failure(path);
if(!p)return std::unexpected(p.error());
if(p->mount=="host:"){
const auto made=recursive?host_->make_directories(p->relative):host_->make_directory(p->relative);
if(!made)return failed(made.error());
return {};
}
const std::shared_ptr<const Table> table=snapshot();
// A mount folder is there already.
if(leads_to_mount(*table,*p))return {};
std::expected<void,Failure> result=failed(FileError::not_found);
bool covered=false;
const bool stopped=visit_covering(*table,*p,[&](const Target& target){
covered=true;
if(!target.mount->writable)return false;
Source& source=*target.mount->source;
const auto fail=[&](FileError error){
result=std::unexpected(error==FileError::ambiguous?ambiguous_failure(path,target):Failure{error,{}});
return true;
};
if(recursive){
for(std::size_t at=target.sub.find('/');at!=std::string_view::npos;at=target.sub.find('/',at+1)){
if(auto made=source.make_directory(target.sub.substr(0,at));!made)return fail(made.error());
}
}
if(auto made=source.make_directory(target.sub);!made)return fail(made.error());
result={};
return true;
});
if(stopped)return result;
if(covered)return std::unexpected(Failure{FileError::read_only_pack,read_only_text(path)});
return result;
});
}

std::expected<void,Failure> Vfs::delete_directory(std::string_view path,bool recursive)
{
return guarded(*this,"delete_directory",path,[&]()->std::expected<void,Failure>{
const auto p=parse_failure(path);
if(!p)return std::unexpected(p.error());
if(p->mount=="host:"){
if(auto removed=host_->remove_directory(p->relative,recursive);!removed)return failed(removed.error());
return {};
}
const std::shared_ptr<const Table> table=snapshot();
// A mount folder (a mount's own folder among them) is never removed.
if(leads_to_mount(*table,*p))return failed(FileError::access_denied);
std::optional<Failure> failure;
const Decided decided=decide(*table,*p,nullptr,[&](const Target& target){
const auto info=target.mount->source->stat(target.sub);
if(!info){
if(fall_through(info.error()))return Seen::none;
failure=info.error()==FileError::ambiguous?ambiguous_failure(path,target):Failure{info.error(),{}};
return Seen::stop;
}
return seen_of(*info);
});
switch(decided.seen){
case Seen::directory:
break;
case Seen::file:
return failed(FileError::not_a_directory);
case Seen::stop:
return std::unexpected(std::move(*failure));
default:
return failed(FileError::not_found);
}
const Target& target=decided.target;
if(!target.mount->writable)return std::unexpected(Failure{FileError::read_only_pack,read_only_text(path)});
check_spelling(path,*p,target);
Source& source=*target.mount->source;
const auto removal_failed=[&](FileError error){return std::unexpected(error==FileError::ambiguous?ambiguous_failure(path,target):Failure{error,{}});};
// A source without markers (a host folder) cannot keep older files hidden: a plain removal.
if(!recursive||!source.holds_markers()){
if(auto removed=source.remove_directory(target.sub,recursive);!removed)return removal_failed(removed.error());
return {};
}
// As remove does for one file: every file below the folder that an older mount still provides gets a marker, so the folder's
// older files stay deleted (an older pack's folder goes with them; an older host folder stays, empty). Each older mount's
// subtree is walked once (files_below), each fold taken once; the removal and the markers then happen as one change of the
// source (remove_directory_leaving), so a file written there meanwhile is never replaced by a marker.
std::vector<std::string> below;
std::unordered_set<std::string> folds;
bool past=false;
visit_covering(*table,*p,[&](const Target& older){
if(!past){
past=older.mount==target.mount;
return false;
}
const std::size_t from=below.size();
older.mount->source->files_below(older.sub,below);
// Only the new folds are kept.
std::size_t kept=from;
for(std::size_t i=from;i<below.size();++i){
if(!folds.insert(fold_name(below[i])).second)continue;
if(kept!=i)below[kept]=std::move(below[i]);
++kept;
}
below.resize(kept);
return false;
});
std::vector<std::string> markers;
markers.reserve(below.size());
VfsPath file;
file.mount=p->mount;
for(const std::string& name:below){
file.relative.assign(p->relative).push_back('/');
file.relative.append(name);
if(!older_provides(*table,file,target.mount))continue;
std::string& marker=markers.emplace_back(target.sub);
marker.push_back('/');
marker.append(name);
}
if(auto removed=source.remove_directory_leaving(target.sub,markers);!removed)return removal_failed(removed.error());
return {};
});
}

#if defined(ZODIAC_TEST_HOOKS)
void testing::set_decide_hook(void (*hook)(void* context),void* context) noexcept
{
decide_hook_context.store(context);
decide_hook.store(hook);
}

std::uint64_t testing::decide_fallbacks() noexcept
{
return decide_fallback_count.load();
}

void testing::set_held_hook(void (*hook)(void* context),void* context) noexcept
{
held_hook_context.store(context);
held_hook.store(hook);
}
#endif
}
