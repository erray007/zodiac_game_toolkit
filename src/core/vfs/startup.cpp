#include <core/vfs/startup.hpp>
#include <core/path_utf8.hpp>
#include <core/project_file.hpp>
#include <core/text.hpp>
#include <core/vfs/folder_source.hpp>
#include <core/vfs/path.hpp>
#include <platform/file.hpp>
#include <algorithm>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace zodiac::vfs {
namespace {
// The dev mode release pack check of mount_project (startup.hpp): what zodiac build would put into a read-only pack, by zodiac
// build's own AssetRules. The path asked about is folded once (fold_name), as AssetRules folds every path, so a write spelled
// "Sounds/a.ogg" counts for "sounds/**".
class ReleasePackCheck{
public:
explicit ReleasePackCheck(const Project& project):rules_(project)
{
// expand_assets never ships these, whatever the patterns say: zodiac.toml, the project file, release/ and .zodiac/ in the root.
skipped_files_.push_back(fold_name("zodiac.toml"));
if(!project.file.empty())skipped_files_.push_back(fold_name(path_to_utf8(project.file.filename())));
skipped_folders_.push_back(fold_name("release"));
skipped_folders_.push_back(fold_name(".zodiac"));
}
bool operator()(std::string_view relative) const
{
// Folded on the stack for every usual path; a longer one into a string.
char buffer[1024];
std::string long_fold;
std::size_t length=fold_into(relative,buffer,sizeof buffer);
std::string_view fold;
if(length==SIZE_MAX){
long_fold=fold_name(relative);
fold=long_fold;
}
else fold=std::string_view(buffer,length);
if(!rules_.asset_fold(fold)||!rules_.packed_fold(fold))return false;
const std::size_t cut=fold.find('/');
const std::string_view first=fold.substr(0,cut);
const std::vector<std::string>& skipped=cut==std::string_view::npos?skipped_files_:skipped_folders_;
return std::ranges::find(skipped,first)==skipped.end();
}
private:
AssetRules rules_;
std::vector<std::string> skipped_files_;
std::vector<std::string> skipped_folders_;
};
}

std::filesystem::path mount_game_folders(Vfs& vfs,const std::filesystem::path& root,std::string_view game_name,std::string_view data_folder,bool host_paths,bool dev_mode)
{
vfs.set_host_paths(host_paths);
vfs.set_dev_mode(dev_mode);
vfs.mount("/",std::make_shared<FolderSource>(root,false),true,nullptr);
const std::filesystem::path data=platform::user_data_folder();
std::string reason;
if(data.empty())reason="no per-user application data folder was found";
else if(!data_folder.empty()){
if(!data_folder_path(data_folder))reason="the data folder \""+one_line(data_folder)+"\" cannot be used as a folder path";
}
else if(!valid_name(game_name))reason="the game name \""+one_line(game_name)+"\" cannot be used as a folder name";
if(!reason.empty()){
if(const auto& log=vfs.log())log(ZODIAC_LOG_WARNING,"warning: data:/ is not available: "+reason);
return {};
}
// [game] data_folder's segments are '/'-joined, which std::filesystem takes as separators on every platform.
std::filesystem::path folder=data/path_from_utf8(data_folder.empty()?game_name:data_folder);
if(!vfs.mount("data:/",std::make_shared<FolderSource>(folder,false,true),true,nullptr))return {};
return folder;
}

void mount_project(Vfs& vfs,const Project& project,bool dev_mode)
{
mount_game_folders(vfs,project.root,project.name,project.data_folder,project.files.host_paths,dev_mode);
// Only a release whose pack is read only refuses writes to its names; with no asset, packing off or a writable pack nothing is checked.
if(dev_mode&&project.pack.enabled&&!project.pack.writable&&!project.build.assets.empty())vfs.set_release_pack_check(ReleasePackCheck(project));
}
}
