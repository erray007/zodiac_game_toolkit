// zodiac::ScriptRuntime owns one AngelScript engine with Zodiac's array, string, dictionary and exception helpers,
// loads a project's modules into it, builds the project's scripts and runs main(). Every error goes to the Diagnostics it was given.
//
// build(): loads and registers the static and dynamic modules (all as shared libraries in dev mode, searched in the constructor's
// directories, then <project root>/plugins; the release configuration, ZODIAC_RELEASE, searches the constructor's directories only), then compiles main_script. #include paths resolve relative to the including file;
// a UTF-8 BOM is skipped. Script paths in messages are relative to Project::root with forward slashes. Returns 0, 1 (script error) or 2 (module error).
// save_bytecode(): after a successful build (or load_bytecode), the compiled module as AngelScript bytecode, with debug info (sections, lines) unless stripped.
// The bytecode is only valid against an identical registered interface: the same modules, registered in the same order (see module_order()).
// load_bytecode(): loads and registers modules exactly as build() does (names in linked use those infos, which must outlive the runtime), then loads bytecode
// into the script module and finds main() the same way. When check is given, it runs after the modules are loaded and before any of them registers,
// with the loaded infos in registration order (also when the project requests none); a non-zero result (reported by check itself) is returned and nothing more happens.
// Returns 0, 1 (a global variable failed to initialize, a script error reported as build() reports it) or 2 (module error, including bytecode that does not
// match the registered interface or is incomplete, such as a module replaced by one with the same version but another interface:
// "error: the game data does not match the modules it was built with").
// Never reads outside bytecode, which only has to stay alive during the call.
// run(): executes "int main()" or "void main()" in the game loop (core/loop/scheduler.hpp) and returns its value (0 for void), 1 on an uncaught exception of main()'s,
// or the code a script gave exit(), as it is. Never exits the process.
// The script's "void on_exit()", a global function outside every namespace, runs once behind main(), however that ended, but not when main()
// never began, because it could not or because a stop from outside came first. By then main()'s local objects and the coroutines are gone, and global variables, the window, the files and the modules are
// still there. It is optional; one declared otherwise is a script error that build and load_bytecode report as they do for main(). Nothing in it
// changes what run() returns; a crash is reported like main()'s.
// run(stops) also lets a request from outside end the game (platform/stop_requests.hpp): it listens until the game is over, and stops, which must
// outlive the runtime, goes on taking requests until it goes. When that is what ended the game, stopped() is true and run() returns 0.
// The coroutines main() leaves behind are cancelled before it returns. An uncaught exception in one ends only that one, and is reported at once.
// When main() ended through restart_as_admin starting the elevated copy (core/library/library.hpp), it returns 0 and reports nothing.
// Runtime errors are reported identically from source and from bytecode with debug info; from stripped bytecode, a location without a line ends with " (line unknown)".
// enter_root() and exit_code_of() are the start-up rules zodiac run and the release stub share.
// Threads: construct, build, load_bytecode and run on the main thread.
#pragma once
#include <core/host.hpp>
#include <core/library/library.hpp>
#include <core/loop/game_host.hpp>
#include <core/loop/scheduler.hpp>
#include <core/module_registry.hpp>
#include <core/vfs/vfs.hpp>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

class asIScriptEngine;
class asIScriptFunction;
class CScriptBuilder;
struct asSMessageInfo;

namespace zodiac {
class Diagnostics;
struct Project;
namespace pack {
class PackStorage;
}
namespace platform {
class StopRequests;
}
class ScriptRuntime{
public:
ScriptRuntime(Diagnostics& diagnostics,ModuleSearchPaths search_paths);
~ScriptRuntime();
ScriptRuntime(const ScriptRuntime&)=delete;
ScriptRuntime& operator=(const ScriptRuntime&)=delete;
Host& host() noexcept{return host_;}
// The game's virtual file system. Its log reports to the Diagnostics; the caller mounts it (vfs::mount_project, vfs::mount_game_folders) before build or load_bytecode.
vfs::Vfs& vfs() noexcept{return vfs_;}
// The game loop run() runs main() in, on the real clock. A test may run another function in it; restart_as_admin then does nothing.
loop::Scheduler& loop() noexcept{return loop_;}
// Where the game's window comes from (core/loop/game_host.hpp). Call it before the first build or load_bytecode: that one registers the
// window, clipboard and keyboard functions, unless its project excludes the window or, for the last, the keyboard ([core] exclude), which
// holds for the runtime's later projects too. Without a factory there are none. run() closes the window at its end, whatever ended the game.
void set_window_part(window::WindowPartFactory factory) noexcept{window_part_=factory;}
// The release stub, after pack::mount_release mounted a writable release pack: the storage compact_release_pack compacts, and its
// name in texts (core/vfs/files.hpp, set_release_pack).
void set_release_pack(std::shared_ptr<pack::PackStorage> storage,std::string name);
#if !defined(ZODIAC_RELEASE)
// Development core only: run() warns where the script works for more than limit_ms milliseconds without waiting (core/loop/watchdog.hpp).
// 0 turns it off, as it is at first: only zodiac run asks for it, so no other tool or test gets lines that depend on the machine's speed.
void set_watchdog(int limit_ms) noexcept{watchdog_ms_=limit_ms;}
#endif
using ModuleCheck=std::function<int(std::span<const zodiac_module_info* const> loaded)>;
// check, when given, runs as in load_bytecode: after the modules are loaded and before any of them registers (zodiac build's static link checks).
// compile_failed, when given, is set false at the start and true only when the exit is 1 because the scripts did not compile (a section could not be added
// or the build failed); it stays false for a missing or misdeclared main(), a failed global initializer, exit 0 and exit 2.
int build(const Project& project,const ModuleCheck& check={},bool* compile_failed=nullptr);
std::expected<std::string,std::string> save_bytecode(bool strip_debug_info) const;
int load_bytecode(const Project& project,std::string_view bytecode,std::span<const zodiac_module_info* const> linked,const ModuleCheck& check={});
// The loaded module names in registration order; invalidated by the next build or load_bytecode.
std::span<const std::string> module_order() const noexcept{return registry_.ordered_names();}
// The loaded module infos, parallel to module_order(); same lifetime.
std::span<const zodiac_module_info* const> modules() const noexcept{return registry_.ordered();}
// A script file the last build compiled: its path (absolute, normalized) and its section name (as messages name it).
struct ScriptFile{
std::filesystem::path path;
std::string section;
};
// The files the last build compiled, main first, then each included file in the order its #include was met (depth first, each
// once); empty after load_bytecode. zodiac build's literal-path warnings read them. Invalidated by the next build or load_bytecode.
std::span<const ScriptFile> script_files() const noexcept{return script_files_;}
int run(platform::StopRequests* stops=nullptr);
bool stopped() const noexcept{return stopped_;}
private:
friend struct RuntimeCallbacks;
void on_message(const asSMessageInfo& info) noexcept;
int on_include(const char* include,const char* from,CScriptBuilder& builder);
int add_section(const std::filesystem::path& file,const std::string& section,CScriptBuilder& builder,std::string_view requested_by,std::string_view requested_name);
int load_modules(const Project& project,std::span<const zodiac_module_info* const> linked,const ModuleCheck& check);
// Resets the state shared by build and load_bytecode and loads the project's modules. Returns 0, 2 or check's result.
int prepare(const Project& project,std::span<const zodiac_module_info* const> linked,const ModuleCheck& check);
// Sets main_ and on_exit_ from the script module "main", or reports why it cannot. Returns 0 or 1.
int find_main();
// The first global function outside every namespace called name, or null.
const asIScriptFunction* global_function(std::string_view name) const;
// "<where function is declared>: error: <text>".
void report_declaration(const asIScriptFunction& function,std::string_view text);
std::string section_name(const std::filesystem::path& file) const;
// "<section>:<row>: runtime error: <text>": the main script's section when section is null or empty, no row when it is not positive, and
// "unknown exception" for a null or empty text.
std::string runtime_error_line(const char* section,int row,std::string_view text) const;
// Reports the uncaught exception context, main()'s or another coroutine's, stopped at, and its call stack. The loop calls it at once.
void report_exception(asIScriptContext& context);
Diagnostics& diagnostics_;
ModuleSearchPaths search_paths_;
// Teardown contract: the destructor releases main()'s context, discards the script module and runs a full garbage collection (so no script
// object outlives its module), calls registry_.shutdown_all(), shuts the engine down, then host_, vfs_, registry_ (unloading module code) and loop_host_ are destroyed in reverse declaration order.
// The scheduler's clock, sleep and window. The very last: while Windows shuts down it is what keeps Windows waiting (core/loop/game_host.hpp),
// so global objects, modules and packs have saved and every line of the log is written (each is flushed as it comes) before it goes.
loop::GameHost loop_host_;
ModuleRegistry registry_;
// Destroyed after the engine is shut down, so no script or module call can reach it afterwards.
vfs::Vfs vfs_;
asIScriptEngine* engine_;
Host host_;
// Owns main()'s context and, while run() runs, the coroutines.
loop::Scheduler loop_;
// is_admin and restart_as_admin (core/library/library.hpp): restart_as_admin acts on main()'s context only, and only during run().
SystemLibrary system_;
asIScriptFunction* main_=nullptr;
// Null when the script has none.
asIScriptFunction* on_exit_=nullptr;
bool stopped_=false;
window::WindowPartFactory window_part_=nullptr;
// Whether the first build or load_bytecode has decided about the window functions.
bool window_decided_=false;
std::filesystem::path root_;
std::string main_section_;
std::unordered_set<std::string> included_;
std::vector<ScriptFile> script_files_;
// True when the script module came from bytecode saved without debug info.
bool debug_info_stripped_=false;
// Where the global variable of the engine's last "Failed to initialize global variable" message is declared: an empty section and row 0
// when the engine gave none (stripped bytecode). on_message takes it for a reason that has no section of its own.
std::string failed_variable_section_;
int failed_variable_row_=0;
struct HeldMessage{
zodiac_log_level level;
std::string line;
// A runtime error no line is known for: " (line unknown)" belongs to it when the bytecode turns out to be stripped.
bool without_line;
};
// While set, engine messages are kept here instead of being reported (load_bytecode decides afterwards whether they are meaningful).
std::vector<HeldMessage>* held_messages_=nullptr;
#if !defined(ZODIAC_RELEASE)
int watchdog_ms_=0;
#endif
};
// Makes root (dev: the project root, release: the executable's folder) the process's working directory, so relative file access behaves the same in both.
// Returns 0, or 2 after reporting "error: cannot use "<root>" as the working directory: <reason>".
int enter_root(const std::filesystem::path& root,Diagnostics& diagnostics);
// The process exit code for a value returned by run(): the value when it is 0-255 (a process status is 0-255 on every platform, POSIX masks it to 8 bits),
// otherwise 1 after reporting "warning: main() returned <value>; exit codes must be 0-255, using 1", also for a code from exit().
int exit_code_of(int result,Diagnostics& diagnostics);
}
