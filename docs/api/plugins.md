# Plugins

A plugin, or module, is a library of native code that adds functions and types to the scripts: an audio engine, a network library, a screen reader bridge. This page is for module authors: the C header `zodiac/plugin.h`, the stable ABI every module is built against; the C++ helper layer `zodiac/plugin.hpp`; and the entries that read the game's files through its virtual file system. Part of the [Zodiac reference](index.md).

## Contents

- [About modules](#about-modules)
- [A first module in C++](#a-first-module-in-c)
- [A module in plain C](#a-module-in-plain-c)
- [Building and installing a module](#building-and-installing-a-module)
- [The C header plugin.h](#the-c-header-pluginh)
  - [ABI rules](#abi-rules)
  - [zodiac_module_info](#zodiac_module_info)
  - [ZODIAC_DEFINE_MODULE](#zodiac_define_module)
  - [Result codes](#result-codes)
  - [Registering functions](#registering-functions)
  - [Registering types](#registering-types)
  - [Reading arguments](#reading-arguments)
  - [Who releases an argument](#who-releases-an-argument)
  - [Returning results](#returning-results)
  - [Arrays across the ABI](#arrays-across-the-abi)
  - [Exceptions and logging](#exceptions-and-logging)
  - [Lifetime and threads](#lifetime-and-threads)
  - [ZODIAC_HOST_HAS](#zodiac_host_has)
- [The VFS entries](#the-vfs-entries)
  - [VFS paths and result codes](#vfs-paths-and-result-codes)
  - [vfs_open](#vfs_open)
  - [vfs_read](#vfs_read)
  - [vfs_seek](#vfs_seek)
  - [vfs_size](#vfs_size)
  - [vfs_close](#vfs_close)
  - [vfs_exists](#vfs_exists)
  - [VFS threads and lifetime](#vfs-threads-and-lifetime)
- [The C++ helper layer](#the-c-helper-layer)
  - [zodiac::plugin::function](#zodiacpluginfunction)
  - [zodiac::plugin::VfsResult](#zodiacpluginvfsresult)
  - [zodiac::plugin::VfsFile](#zodiacpluginvfsfile)
  - [VfsFile::available](#vfsfileavailable)
  - [VfsFile::open](#vfsfileopen)
  - [VfsFile::exists](#vfsfileexists)
  - [VfsFile::read](#vfsfileread)
  - [VfsFile::seek and VfsFile::position](#vfsfileseek-and-vfsfileposition)
  - [VfsFile::size](#vfsfilesize)
  - [VfsFile::close and VfsFile::is_open](#vfsfileclose-and-vfsfileis_open)
- [A module that reads game files](#a-module-that-reads-game-files)

## About modules

A module is built two ways from one source: a shared library `zodiac_mod_<name>.dll` (`.so` on Linux) for the games that list it under [[modules] dynamic](project-file.md#modules-dynamic) and for `zodiac run`, and a static library `zodiac_mod_<name>.a` that `zodiac build` links into the executables of games that list it under [[modules] static](project-file.md#modules-static).

- `zodiac run` loads modules from the `--module-dir` folders, then the kit's `modules` folder, then the project's `plugins` folder. A release loads its dynamic modules from its own folder only.
- A module names the modules it needs (its dependencies); they register first.
- Only C types cross between a module and the kit: no AngelScript types, no C++ classes, no exceptions. So a module built with one compiler works with a kit built with another.
- The script declarations a module registers are written in AngelScript, such as `"string example_echo(const string &in)"`, and must match the native function's parameters.

[Back to contents](#contents)

## A first module in C++

The shortest module: one script function written as a plain C++ function, registered with the C++ helper. This is the core of the kit's own `modules/example/example.cpp`.

```cpp
#include <zodiac/plugin.h>
#include <zodiac/plugin.hpp>
#include <string>
#include <string_view>

namespace {
std::string shout(std::string_view text)
{
std::string loud(text);
loud.append("!");
return loud;
}

int register_module(zodiac_host* host)
{
return zodiac::plugin::function<&shout>(host,"string shout(const string &in)");
}

const zodiac_module_info info={ZODIAC_ABI_VERSION,sizeof(zodiac_module_info),"shout","1.0.0","Zlib",nullptr,0,&register_module,nullptr,ZODIAC_LINK_STATIC|ZODIAC_LINK_DYNAMIC};
}

ZODIAC_DEFINE_MODULE(info)
```

A script of a game that lists `shout` in `zodiac.toml` can then write `string s = shout("hello");`.

[Back to contents](#contents)

## A module in plain C

The same can be done in C with the generic calling convention: the function receives a `zodiac_call` and reads its arguments and writes its result through the host table.

```c
#include <zodiac/plugin.h>
#include <stdint.h>

static zodiac_host* g_host;

static void twice(zodiac_call* call)
{
int32_t value=g_host->arg_int32(call,0);
g_host->ret_int32(call,(int32_t)((uint32_t)value*2u));
}

static int register_module(zodiac_host* host)
{
g_host=host;
return host->register_function(host,"int twice(int)",twice,NULL);
}

static const zodiac_module_info info={ZODIAC_ABI_VERSION,sizeof(zodiac_module_info),"twice","1.0.0","Zlib",NULL,0,register_module,NULL,ZODIAC_LINK_STATIC|ZODIAC_LINK_DYNAMIC};

ZODIAC_DEFINE_MODULE(info)
```

[Back to contents](#contents)

## Building and installing a module

Inside the Zodiac source tree, copy `modules/example`, add the folder's CMake line and build it:

```cmake
zodiac_add_module(shout SOURCES shout/shout.cpp)
```

`zodiac_add_module` makes both libraries: `zodiac_mod_shout` (shared) and `zodiac_mod_shout_static`, compiled with `ZODIAC_MODULE_STATIC`, `ZODIAC_MODULE_ID=shout` and `ZODIAC_MODULE_RECORD=zodiac_static_module_shout` (see [ZODIAC_DEFINE_MODULE](#zodiac_define_module)).

To use a module of your own in one game, put its DLL in the project's `plugins` folder. For static linking, put `zodiac_mod_<name>.a` and its `zodiac_mod_<name>.stamp` (the toolchain it was built with, which must be the kit's) in `plugins/static`; otherwise the build fails with `error: plugin "<name>" was not built with this kit's toolchain; list it under dynamic`. List the module as dynamic when in doubt.

A module whose license does not allow static linking (LGPL, for example) sets only `ZODIAC_LINK_DYNAMIC` in its link modes, and `zodiac build` refuses to link it statically.

[Back to contents](#contents)

## The C header plugin.h

Everything a module and the kit exchange. Include `<zodiac/plugin.h>` from C11 or C++.

[Back to contents](#contents)

### ABI rules

- The header only ever grows: an existing member never moves, changes its type, or disappears. New members are added at the end of a struct.
- `ZODIAC_ABI_VERSION` is 1. A module sets `abi_version` to the lowest host ABI it needs; the host refuses a module whose `abi_version` is 0 (`module "<name>" reports ABI version 0`) or newer than its own (`module "<name>" needs ABI <n> but this Zodiac provides 1`).
- Both structs that cross the boundary carry `struct_size`, the size of the struct the other side was built with. A side reads a member added after version 1 only when the other side's `struct_size` covers it: a newer module still loads in an older host, and the other way round.

[Back to contents](#contents)

### zodiac_module_info

```c declaration
typedef struct zodiac_module_info{
uint32_t abi_version;
uint32_t struct_size;
const char* name;
const char* version;
const char* license;
const char* const* dependencies;
uint32_t dependency_count;
int (*register_module)(zodiac_host* host);
void (*shutdown_module)(void);
uint32_t link_modes;
}zodiac_module_info;
```

What a module tells the host about itself, in a variable of static storage duration:

- `abi_version`: the lowest host ABI the module needs, 1 or greater.
- `struct_size`: `sizeof(zodiac_module_info)`. The host refuses one smaller than version 1's (64 bytes on 64-bit systems): `module "<name>" has an invalid info structure`.
- `name`: the module's name, `[a-z0-9_]+`, the name games list. It must match the file name: `module "<name>" reports name "<other>"` otherwise.
- `version`: the module's version, as semantic versioning writes it, such as `"1.2.0"`.
- `license`: the SPDX identifier of its license, such as `"Zlib"` or `"MIT"`. `zodiac build` warns when a module whose license is not permissive is linked statically.
- `dependencies`, `dependency_count`: the names of the modules it needs, or `NULL` and 0. Cycles are refused: `module dependency cycle: a -> b -> a`.
- `register_module`: called once, after every dependency has registered; returns `ZODIAC_OK` or a negative code. A failure stops the game: `module "<name>" failed to register: <reason>`.
- `shutdown_module`: called once at the end, or `NULL`.
- `link_modes`: `ZODIAC_LINK_STATIC`, `ZODIAC_LINK_DYNAMIC`, or both; 0 also means both.

[Back to contents](#contents)

### ZODIAC_DEFINE_MODULE

```c declaration
ZODIAC_DEFINE_MODULE(info_variable)
```

Write it once, after the module info, at file scope and without a semicolon.

- A shared build exports `const zodiac_module_info* zodiac_module_get_info(void)`, which returns `&info_variable`; the host finds the module by that name (`ZODIAC_MODULE_ENTRY_NAME`).
- A static build (`ZODIAC_MODULE_STATIC` defined) exports nothing. It defines one record, `zodiac_static_module_<ZODIAC_MODULE_ID>`, in the linker section `ZODIAC_STATIC_MODULE_SECTION` (`.zodmod$m` on Windows, `zodiac_modules` elsewhere); the final link keeps it with `-u zodiac_static_module_<name>`. `ZODIAC_MODULE_ID` is required, and `ZODIAC_MODULE_RECORD`, when defined, names the record as one finished identifier, so a module named like a macro (windows.h defines `near`, `far` and `interface`) keeps its record's name. A static build needs clang or gcc.
- `ZODIAC_EXPORT` and `ZODIAC_LINKAGE_C` are the export and C linkage the macro uses.

[Back to contents](#contents)

### Result codes

Every registration and VFS entry returns `ZODIAC_OK` (0) or a negative code:

- `ZODIAC_E_INVALID_ARGUMENT` (-1): a NULL pointer where one is needed, a bad seek, or a handle that is not open.
- `ZODIAC_E_DECLARATION` (-2): the script declaration does not parse, or it passes or returns something in a way a plugin cannot.
- `ZODIAC_E_NOT_PRIMITIVE` (-3): `register_native_function` was given a type that is not a primitive.
- `ZODIAC_E_ALREADY_REGISTERED` (-4): the name or type exists already.
- `ZODIAC_E_UNKNOWN_TYPE` (-5): the declaration names a type nobody registered.
- `ZODIAC_E_NOT_FOUND` (-6), `ZODIAC_E_IO` (-7), `ZODIAC_E_DAMAGED` (-8), `ZODIAC_E_BAD_PATH` (-9), `ZODIAC_E_UNAVAILABLE` (-10): see [VFS paths and result codes](#vfs-paths-and-result-codes).

A registration the host refuses is also logged as an error and makes the module fail to register.

[Back to contents](#contents)

### Registering functions

```c declaration
int (*register_function)(zodiac_host*,const char* declaration,zodiac_generic_fn fn,void* user_data);
int (*register_native_function)(zodiac_host*,const char* declaration,void (*fn)(void));
```

- `register_function` registers a function of the generic convention, `void fn(zodiac_call* call)`. Its parameters may be numbers, `bool`, `string`, arrays and registered object types. `user_data` comes back from `call_user_data(call)`.
- `register_native_function` registers a plain C function, called directly with no per-call work: the fastest kind of call. Every parameter and the return value must be a primitive (`int`, `int64`, `float`, `double`, `bool` and the other integer types, or `void` for the return); the function uses the C calling convention, and is cast to `void (*)(void)` for the call.

[Back to contents](#contents)

### Registering types

```c declaration
int (*register_ref_type)(zodiac_host*,const char* name,void (*add_ref)(void*),void (*release)(void*));
int (*register_method)(zodiac_host*,const char* type_name,const char* declaration,zodiac_generic_fn fn,void* user_data);
int (*register_factory)(zodiac_host*,const char* type_name,const char* declaration,zodiac_generic_fn fn,void* user_data);
```

- `register_ref_type` registers a reference type scripts hold by handle. The host counts references through `add_ref` and `release`; give both or neither. `release` frees the object when the count reaches zero.
- `register_method` adds a method; inside it, `call_object(call)` is the object.
- `register_factory` adds a way to make one, declared as `"<type>@ f(<parameters>)"`; it returns the new object with `ret_object`, which takes over one reference.

[Back to contents](#contents)

### Reading arguments

```c declaration
void* (*call_user_data)(zodiac_call*);
void* (*call_object)(zodiac_call*);
int32_t (*arg_int32)(zodiac_call*,uint32_t index);
int64_t (*arg_int64)(zodiac_call*,uint32_t index);
float (*arg_float)(zodiac_call*,uint32_t index);
double (*arg_double)(zodiac_call*,uint32_t index);
int (*arg_bool)(zodiac_call*,uint32_t index);
const char* (*arg_string)(zodiac_call*,uint32_t index,size_t* length);
void* (*arg_object)(zodiac_call*,uint32_t index);
zodiac_array* (*arg_array)(zodiac_call*,uint32_t index);
```

Each reads argument `index` (from 0) of a generic call. `arg_string` gives UTF-8 bytes and their length, valid until the call returns. `arg_array` and `arg_object` give `NULL` for a null handle. For a function handle (`callback@`) `arg_object` gives a pointer that can only be handed on with `ret_object`. A declaration that ends with `...` takes any number of arguments of its last type; behind the last one given, each of these gives 0 or `NULL`.

[Back to contents](#contents)

### Who releases an argument

- An array, declared `array<string>@`, `const array<string> &in` or `array<string>@ ...`: the host. The function has nothing to release, also when it raises an exception.
- Any other object of the kit, such as a `dictionary@`: the host, just as for an array.
- An object of a type from `register_ref_type`, passed by handle: this depends on the declaration. Written `thing@+`, the host releases the handle after the call, and a function that keeps the object calls its own `add_ref` first. Written `thing@`, the function gets a reference of its own and must release it with the type's `release`, or the object is never freed. `thing@+` is the simpler choice, as in `"void play(thing@+)"`.
- An object passed as `const thing &in` or `thing@ &in`: the function gets no reference and has nothing to release.
- An object of a type of another plugin: declare it `thing@+`, `const thing &in` or `thing@ &in`. A function that takes it as `thing@` would have to release it, and has no `release` for that type.
- Any number of objects of a type from `register_ref_type`, your own or another plugin's: `thing@+ ...` is the simple form. The host releases every one after the call.
- An object of a type registered without `add_ref` and `release`: declare it `thing@`. Nothing is counted, so there is nothing to release, and `thing@+` is refused.

Keeping the pointer to an array or another object of the kit after the function has returned is not allowed, whether it came from `arg_array`, `arg_object`, `call_object` or `ret_array`: the object may be gone. Copy the elements you need.

To return an object the function was given, pass it to `ret_object`:

- An array or another object of the kit, from an argument or from `call_object`: nothing else to do. The host adds the reference the result needs.
- An object of a type from `register_ref_type`: `ret_object` takes over one reference. The one that came with a `thing@` will do. For a `thing@+`, a `const thing &in` or the object of a method, call the type's `add_ref` first. With a result declared `thing@+` the host adds the reference instead.

Handles cannot be passed as `@ &out` or `@ &inout`: such a declaration is refused with `ZODIAC_E_DECLARATION`.

[Back to contents](#contents)

### Returning results

```c declaration
void (*ret_int32)(zodiac_call*,int32_t);
void (*ret_int64)(zodiac_call*,int64_t);
void (*ret_float)(zodiac_call*,float);
void (*ret_double)(zodiac_call*,double);
void (*ret_bool)(zodiac_call*,int);
void (*ret_string)(zodiac_call*,const char* data,size_t length);
void (*ret_object)(zodiac_call*,void* object);
zodiac_array* (*ret_array)(zodiac_call*,const char* element_type,uint32_t reserve);
```

Each sets the result of a generic call. `ret_string` copies the bytes. `ret_object` takes over one reference of an object of your own type; see [Who releases an argument](#who-releases-an-argument) for objects the function was given. `ret_array` makes the result array, of element type `"string"`, `"int"` or `"double"`, with room for `reserve` elements, and returns it for the `array_push_*` functions.

A function can return numbers, `bool`, enums, `string` and handles (`@` or `@+`), or nothing (`void`). Any other value, such as a `date_time`, and a reference to a handle (`@ &`) are refused with `ZODIAC_E_DECLARATION`.

[Back to contents](#contents)

### Arrays across the ABI

```c declaration
uint32_t (*array_length)(zodiac_array*);
const char* (*array_get_string)(zodiac_array*,uint32_t index,size_t* length);
int32_t (*array_get_int32)(zodiac_array*,uint32_t index);
double (*array_get_double)(zodiac_array*,uint32_t index);
void (*array_push_string)(zodiac_array*,const char* data,size_t length);
void (*array_push_int32)(zodiac_array*,int32_t);
void (*array_push_double)(zodiac_array*,double);
```

Read an array argument (`arg_array`) or fill a result array (`ret_array`) of strings, ints or doubles.

- Both pointers are valid until the function returns. After that the arrays belong to the script alone.
- The bytes from `array_get_string` are valid until the array changes or the function returns.

[Back to contents](#contents)

### Exceptions and logging

```c declaration
void (*set_exception)(zodiac_call*,const char* message);
void (*log)(zodiac_host*,zodiac_log_level level,const char* message);
```

- `set_exception` makes the call throw a script exception with that text, which scripts catch with `try` and `catch`. A result that was set before is dropped. Never let a C++ exception leave a function into the host.
- `log` reports a line at `ZODIAC_LOG_INFO`, `ZODIAC_LOG_WARNING` or `ZODIAC_LOG_ERROR`, where the game's messages go. A module's own error lines do not make it fail to register. Keep each message one line.

[Back to contents](#contents)

### Lifetime and threads

- `register_module` runs once, on the main thread, after every dependency registered. Register everything there and nowhere else.
- `shutdown_module` runs once at the end, in reverse registration order, and only when `register_module` succeeded. By then every script object is released and no registered function will be called again; `log` still works.
- Registered functions may be called from any script thread: make them thread-safe, or say otherwise in your module's documentation.

[Back to contents](#contents)

### ZODIAC_HOST_HAS

```c declaration
ZODIAC_HOST_HAS(host,member)
```

Nonzero when the host's table holds `member`: its `struct_size` covers it. Members added after version 1 (the VFS entries) are present only in newer hosts, so check before the first use of one. `host` is used twice (once evaluated, once inside `sizeof`): pass a plain pointer, not an expression with side effects.

[Back to contents](#contents)

## The VFS entries

Six entries of the host table read the game's files exactly as scripts see them: every mount, pack and patch, in the same order. An audio module streams its sounds from the game's pack this way. They come after `log` in the table, so check `ZODIAC_HOST_HAS(host,vfs_exists)` first.

A module that cannot work without them should refuse to register in a host that lacks them, returning `ZODIAC_E_UNAVAILABLE`, so an older kit refuses it with a clear error instead of the module calling through a missing entry later. A module that can do without them checks before each use and does less.

[Back to contents](#contents)

### VFS paths and result codes

Paths are UTF-8, NUL-terminated, and follow the script [path rules](files.md#paths): `sounds/shot.ogg`, `data:/save.dat`, `\` read as `/`, names matched without regard to case. The codes:

- `ZODIAC_E_NOT_FOUND`: no such file.
- `ZODIAC_E_BAD_PATH`: an invalid name, a path that leaves its mount, a host path while host paths are off, a name that matches two files, or a folder.
- `ZODIAC_E_DAMAGED`: pack data that fails its check.
- `ZODIAC_E_IO`: anything else, such as access denied, a device error or no memory.
- `ZODIAC_E_INVALID_ARGUMENT`: a NULL pointer where one is needed, a bad seek, or a handle that is not open.
- `ZODIAC_E_UNAVAILABLE`: a host without a file system, such as a tool that loads modules without running a game.

[Back to contents](#contents)

### vfs_open

```c declaration
int (*vfs_open)(zodiac_host*,const char* path,zodiac_vfs_file** handle);
```

Opens a file for reading. Returns `ZODIAC_OK` with `*handle` set, or a negative code with `*handle` set to NULL. The file's size is fixed when it opens, and it stays readable after its pack is unmounted.

[Back to contents](#contents)

### vfs_read

```c declaration
int64_t (*vfs_read)(zodiac_host*,zodiac_vfs_file*,void* buffer,size_t size);
```

Reads up to `size` bytes at the handle's position into `buffer`, and moves the position. Returns the bytes read (fewer than `size` only at the end of the file), 0 at the end or for a size of 0, or a negative code. A failed read moves nothing and delivers nothing; the buffer never holds bytes of a damaged piece of a pack. The bytes go straight from the pack or file into the buffer.

[Back to contents](#contents)

### vfs_seek

```c declaration
int64_t (*vfs_seek)(zodiac_host*,zodiac_vfs_file*,int64_t offset,int origin);
```

Moves the position by `offset` from `ZODIAC_SEEK_SET` (the start), `ZODIAC_SEEK_CUR` (the position) or `ZODIAC_SEEK_END` (the end). The new position must lie from 0 to the size; otherwise the result is `ZODIAC_E_INVALID_ARGUMENT` and the position stays. Returns the new position.

[Back to contents](#contents)

### vfs_size

```c declaration
int64_t (*vfs_size)(zodiac_host*,zodiac_vfs_file*);
```

The file's size when it was opened, or `ZODIAC_E_INVALID_ARGUMENT`.

[Back to contents](#contents)

### vfs_close

```c declaration
void (*vfs_close)(zodiac_host*,zodiac_vfs_file*);
```

Closes the handle. NULL, a closed handle or an unknown one is ignored.

[Back to contents](#contents)

### vfs_exists

```c declaration
int (*vfs_exists)(zodiac_host*,const char* path);
```

1 when the path names a file, 0 when it names nothing or a folder, or a negative code.

[Back to contents](#contents)

### VFS threads and lifetime

- Every entry may be called from any thread, such as an audio streaming thread, and different handles may be used at the same time. One handle belongs to one thread at a time: the host makes calls on one handle wait for each other, so misuse cannot corrupt it, but threads that share a handle share its position.
- Handles are checked on every call: a closed, double-closed or forged handle gives `ZODIAC_E_INVALID_ARGUMENT` (`vfs_close` ignores it), never a crash.
- Handles are never shared between hosts: each host numbers its handles from its own starting point, and a handle from another host may look like one of this host's. Pass every handle back to the host that opened it.
- Close every handle, and stop every thread that calls these entries, before `shutdown_module` returns. The host closes what is left when it ends; no call may come after that.

[Back to contents](#contents)

## The C++ helper layer

`<zodiac/plugin.hpp>` is a header-only C++ layer over the C table (C++20 or newer). Everything in it compiles down to the C entries, so modules written with it keep the stable ABI.

[Back to contents](#contents)

### zodiac::plugin::function

```cpp declaration
template<auto Fn> int function(zodiac_host* host,const char* declaration);
```

Registers a plain C++ function in one line: `zodiac::plugin::function<&fn>(host,"string fn(const string &in)")`. The declaration must match the function's signature.

- Parameter types: `int32_t`, `int64_t`, `float`, `double`, `bool`, and `std::string_view` (valid while the call runs).
- Return types: `void`, `int32_t`, `int64_t`, `float`, `double`, `bool`, `std::string`, and `std::vector<std::string>` (a script `array<string>@`).
- An unsupported type is a compile error naming the allowed ones.
- Any C++ exception the function throws becomes a script exception with the exception's `what()` text, or `unknown C++ exception`.
- Returns: `ZODIAC_OK` or a negative code; `ZODIAC_E_INVALID_ARGUMENT` for a NULL host.

Each function remembers the host it was registered with; registering one function with several hosts makes it use the last one, which is safe because every Zodiac host in a process shares one implementation.

[Back to contents](#contents)

### zodiac::plugin::VfsResult

```cpp declaration
template<class T> struct VfsResult{
T value{};
int code=ZODIAC_OK;
bool ok() const noexcept;
explicit operator bool() const noexcept;
};
```

The outcome of a `VfsFile` call: `value` when `code` is `ZODIAC_OK`, otherwise `code` is a negative code from [VFS paths and result codes](#vfs-paths-and-result-codes) and `value` is `T()`. `if(result)` tests for success.

[Back to contents](#contents)

### zodiac::plugin::VfsFile

```cpp declaration
class VfsFile;
```

A game file opened through the host's VFS entries, closed when the object is destroyed. It can be moved but not copied, and every call is `noexcept`. It checks the host's `struct_size` itself, so in an older host its `open` and `exists` give `ZODIAC_E_UNAVAILABLE` instead of calling a missing entry.

Open a `VfsFile` through the host the current call came from (the host your `register_module` received, or the one a registered function was bound to), and use it only with that host. One `VfsFile` belongs to one thread at a time.

[Back to contents](#contents)

### VfsFile::available

```cpp declaration
static bool available(const zodiac_host* host) noexcept;
```

True when the host's table holds the VFS entries.

[Back to contents](#contents)

### VfsFile::open

```cpp declaration
static VfsResult<VfsFile> open(zodiac_host* host,const char* path) noexcept;
static VfsResult<VfsFile> open(zodiac_host* host,std::string_view path) noexcept;
```

Opens a file; see [vfs_open](#vfs_open). The `std::string_view` form copies the path into a 512-byte buffer on the stack to add its NUL (a longer path takes one allocation), so it costs that much stack; a path holding a NUL byte gives `ZODIAC_E_BAD_PATH`.

[Back to contents](#contents)

### VfsFile::exists

```cpp declaration
static VfsResult<bool> exists(zodiac_host* host,const char* path) noexcept;
static VfsResult<bool> exists(zodiac_host* host,std::string_view path) noexcept;
```

Whether the path names a file; see [vfs_exists](#vfs_exists). The `std::string_view` form uses the same 512-byte stack buffer as `open`.

[Back to contents](#contents)

### VfsFile::read

```cpp declaration
VfsResult<size_t> read(void* buffer,size_t size) noexcept;
VfsResult<size_t> read(std::span<std::byte> buffer) noexcept;
VfsResult<size_t> read(std::span<char> buffer) noexcept;
VfsResult<size_t> read(std::span<unsigned char> buffer) noexcept;
```

Reads up to the buffer's size at the position, which moves on; see [vfs_read](#vfs_read). The value is the bytes read: fewer only at the end of the file, 0 there.

[Back to contents](#contents)

### VfsFile::seek and VfsFile::position

```cpp declaration
VfsResult<uint64_t> seek(int64_t offset,int origin=ZODIAC_SEEK_SET) noexcept;
VfsResult<uint64_t> position() noexcept;
```

`seek` moves the position (see [vfs_seek](#vfs_seek)) and gives the new one; `position` gives the current one.

[Back to contents](#contents)

### VfsFile::size

```cpp declaration
VfsResult<uint64_t> size() const noexcept;
```

The file's size when it was opened.

[Back to contents](#contents)

### VfsFile::close and VfsFile::is_open

```cpp declaration
void close() noexcept;
bool is_open() const noexcept;
zodiac_vfs_file* handle() const noexcept;
```

`close` closes the file (the destructor does too), `is_open` tells whether it is open, and `handle` gives the C handle for the entries of [The VFS entries](#the-vfs-entries).

[Back to contents](#contents)

## A module that reads game files

A complete module that gives scripts the bytes of a game file through `VfsFile`, and refuses to load in a host without the VFS entries.

```cpp
#include <zodiac/plugin.h>
#include <zodiac/plugin.hpp>
#include <cstddef>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace {
zodiac_host* g_host=nullptr;

std::string read_game_file(std::string_view path)
{
auto opened=zodiac::plugin::VfsFile::open(g_host,path);
if(!opened)throw std::runtime_error("cannot open "+std::string(path)+" (code "+std::to_string(opened.code)+")");
zodiac::plugin::VfsFile file=std::move(opened.value);
std::string bytes;
char buffer[16384];
for(;;){
const auto got=file.read(std::span<char>(buffer));
if(!got)throw std::runtime_error("cannot read "+std::string(path)+" (code "+std::to_string(got.code)+")");
if(got.value==0)break;
bytes.append(buffer,got.value);
}
return bytes;
}

int register_module(zodiac_host* host)
{
if(!ZODIAC_HOST_HAS(host,vfs_exists)){
host->log(host,ZODIAC_LOG_ERROR,"reader needs a Zodiac with the VFS entries");
return ZODIAC_E_UNAVAILABLE;
}
g_host=host;
return zodiac::plugin::function<&read_game_file>(host,"string reader_read(const string &in)");
}

const zodiac_module_info info={ZODIAC_ABI_VERSION,sizeof(zodiac_module_info),"reader","1.0.0","Zlib",nullptr,0,&register_module,nullptr,ZODIAC_LINK_STATIC|ZODIAC_LINK_DYNAMIC};
}

ZODIAC_DEFINE_MODULE(info)
```

[Back to contents](#contents)
