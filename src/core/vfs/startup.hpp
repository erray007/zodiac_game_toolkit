// The start-up mounts every game gets, shared by zodiac run, zodiac build's compile and the release stub (and Task 10's mount_release).
//
// mount_game_folders(vfs, root, game_name, data_folder, host_paths, dev_mode): sets host paths and dev mode, mounts root read-write
// at "/" and, read-write at "data:/", <user_data_folder()>/<data_folder> ([game] data_folder, '/'-joined, path.hpp's
// data_folder_path), or <user_data_folder()>/<game_name> when data_folder is empty. The data folder (with every folder above it)
// is created by the first write into data:/ (a file or a folder), never at start-up, so a game that saves nothing leaves nothing
// behind; until then data:/ reads as an empty folder. When there is no per-user data folder, or the data folder cannot be a
// folder path (data_folder_path), or without one the game name cannot be a folder name (valid_name), data:/ is not mounted and the
// log gets one warning: `warning: data:/ is not available: <reason>`. Returns the data folder's host path (it need not exist yet),
// empty when data:/ is not mounted.
// mount_project(vfs, project, dev_mode) calls it with the project root, the game name, [game] data_folder and [files] host_paths. In dev mode (zodiac run)
// it also sets the Vfs's release pack check (vfs.hpp), unless [pack] is disabled or writable or there are no [build] assets: a
// path of the root mount is named when AssetRules (core/project_file.hpp, the rules zodiac build matches with) takes it as a
// packed asset, everything compared by fold_name as VFS lookups compare names (glob_match over the folded pattern and path, so
// "Sounds/a.ogg" counts for "sounds/**"): one [build] assets pattern matches it, no [pack] exclude pattern does, it does not end
// in ".zpk", and it is none of the files expand_assets never ships (zodiac.toml, the project file, release/ and .zodiac/ in the
// root). The release would put such a file into its read-only pack, where a write fails; the Vfs warns once per path, and only
// when the write lands in a folder source.
// The release stub mounts through pack::mount_release (core/pack/release_pack.hpp), which calls mount_game_folders first.
#pragma once
#include <core/vfs/vfs.hpp>
#include <filesystem>
#include <string_view>

namespace zodiac {
struct Project;
}

namespace zodiac::vfs {
std::filesystem::path mount_game_folders(Vfs& vfs,const std::filesystem::path& root,std::string_view game_name,std::string_view data_folder,bool host_paths,bool dev_mode);
void mount_project(Vfs& vfs,const Project& project,bool dev_mode);
}
