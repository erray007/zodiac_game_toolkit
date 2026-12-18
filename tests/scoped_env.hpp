// A shared test helper: sets (or, with nullopt, removes) an environment variable for its scope and restores the old value after.
// Windows reads and writes the wide variable: the narrow one is in the ANSI code page, which cannot hold every folder name.
#pragma once
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
// _wgetenv and _wputenv_s (Windows), setenv and unsetenv (POSIX).
#include <stdlib.h>

namespace zodiac_test {
class ScopedEnv{
public:
ScopedEnv(const char* name,const std::optional<std::filesystem::path>& value):name_(name)
{
#ifdef _WIN32
const std::wstring wide(name_.begin(),name_.end());
if(const wchar_t* old=_wgetenv(wide.c_str()))old_=std::filesystem::path(old);
#else
if(const char* old=std::getenv(name))old_=std::filesystem::path(old);
#endif
set(value);
}
~ScopedEnv(){set(old_);}
ScopedEnv(const ScopedEnv&)=delete;
ScopedEnv& operator=(const ScopedEnv&)=delete;
private:
void set(const std::optional<std::filesystem::path>& value)
{
#ifdef _WIN32
const std::wstring wide(name_.begin(),name_.end());
_wputenv_s(wide.c_str(),value?value->c_str():L"");
#else
if(value)setenv(name_.c_str(),value->c_str(),1);
else unsetenv(name_.c_str());
#endif
}
std::string name_;
std::optional<std::filesystem::path> old_;
};
}
