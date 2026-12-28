// Fixture module that writes to standard output through stdio, as modules do.
// void write_out(const string &in line): a line that stays in the stream's buffer until that is full or flushed.
// void flush_out(): hands over what is in the buffer.
// void write_from_thread(): a thread of the module's own writes and flushes lines until one cannot be written.
// bool thread_failed(): whether it has come to that.
#include <zodiac/plugin.h>
#include <zodiac/plugin.hpp>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string_view>
#include <thread>

namespace {
std::thread g_thread;
std::atomic<bool> g_failed{false};
std::atomic<bool> g_done{false};

void write_out(std::string_view line)
{
std::fwrite(line.data(),1,line.size(),stdout);
std::fputc('\n',stdout);
}
void flush_out()
{
std::fflush(stdout);
}
void write_from_thread()
{
if(g_thread.joinable())return;
g_thread=std::thread([]{
while(!g_done){
std::fputs("thread\n",stdout);
if(std::fflush(stdout)!=0){
g_failed=true;
return;
}
std::this_thread::sleep_for(std::chrono::milliseconds(1));
}
});
}
bool thread_failed()
{
return g_failed;
}
int register_module(zodiac_host* host)
{
int code=zodiac::plugin::function<&write_out>(host,"void write_out(const string &in)");
if(code==ZODIAC_OK)code=zodiac::plugin::function<&flush_out>(host,"void flush_out()");
if(code==ZODIAC_OK)code=zodiac::plugin::function<&write_from_thread>(host,"void write_from_thread()");
if(code==ZODIAC_OK)code=zodiac::plugin::function<&thread_failed>(host,"bool thread_failed()");
return code;
}
void shutdown_module()
{
g_done=true;
if(g_thread.joinable())g_thread.join();
}
const zodiac_module_info g_info={ZODIAC_ABI_VERSION,sizeof(zodiac_module_info),"writer","0.0.1","Zlib",nullptr,0,&register_module,&shutdown_module,ZODIAC_LINK_DYNAMIC};
}

ZODIAC_DEFINE_MODULE(g_info)
