#include <window/wayland_content.hpp>
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client-core.h>
#include <cstdint>
#include <cstring>

// The functions and interface descriptions the protocol header's inline functions use, from the loaded library. The header declares the
// descriptions, so the macros below must leave a declaration, and a pointer of its own for each.
extern "C" {
const wl_interface* zodiac_wl_registry_interface=nullptr;
const wl_interface* zodiac_wl_shm_interface=nullptr;
const wl_interface* zodiac_wl_shm_pool_interface=nullptr;
const wl_interface* zodiac_wl_buffer_interface=nullptr;
}
namespace {
struct Client{
#define ZODIAC_WAYLAND_FUNCTIONS(X) X(wl_display_get_fd) X(wl_display_create_queue) X(wl_display_roundtrip_queue) X(wl_event_queue_destroy) X(wl_proxy_create_wrapper) X(wl_proxy_wrapper_destroy) X(wl_proxy_set_queue) X(wl_proxy_marshal_flags) X(wl_proxy_get_version) X(wl_proxy_add_listener) X(wl_proxy_set_user_data) X(wl_proxy_get_user_data) X(wl_proxy_destroy)
#define ZODIAC_WAYLAND_INTERFACES(X) X(wl_registry_interface) X(wl_shm_interface) X(wl_shm_pool_interface) X(wl_buffer_interface)
#define X(name) decltype(&::name) name=nullptr;
ZODIAC_WAYLAND_FUNCTIONS(X)
#undef X
bool loaded=false;
Client() noexcept
{
void* const library=::dlopen("libwayland-client.so.0",RTLD_NOW|RTLD_LOCAL);
if(!library)return;
loaded=true;
#define X(name) name=reinterpret_cast<decltype(name)>(::dlsym(library,#name));loaded=loaded&&name;
ZODIAC_WAYLAND_FUNCTIONS(X)
#undef X
#define X(name) zodiac_##name=static_cast<const wl_interface*>(::dlsym(library,#name));loaded=loaded&&zodiac_##name;
ZODIAC_WAYLAND_INTERFACES(X)
#undef X
}
};
// Loaded once and kept: SDL loads and unloads it with each window beside this.
const Client& client() noexcept
{
static const Client loaded;
return loaded;
}
}
#define wl_proxy_marshal_flags client().wl_proxy_marshal_flags
#define wl_proxy_get_version client().wl_proxy_get_version
#define wl_proxy_add_listener client().wl_proxy_add_listener
#define wl_proxy_set_user_data client().wl_proxy_set_user_data
#define wl_proxy_get_user_data client().wl_proxy_get_user_data
#define wl_proxy_destroy client().wl_proxy_destroy
#define wl_registry_interface (*zodiac_wl_registry_interface)
#define wl_shm_interface (*zodiac_wl_shm_interface)
#define wl_shm_pool_interface (*zodiac_wl_shm_pool_interface)
#define wl_buffer_interface (*zodiac_wl_buffer_interface)
#include <wayland-client-protocol.h>

namespace zodiac::window {
namespace {
void found(void* shm,wl_registry* registry,std::uint32_t name,const char* interface,std::uint32_t)
{
if(std::strcmp(interface,"wl_shm")==0&&!*static_cast<wl_shm**>(shm))*static_cast<wl_shm**>(shm)=static_cast<wl_shm*>(wl_registry_bind(registry,name,&wl_shm_interface,1));
}
void gone(void*,wl_registry*,std::uint32_t) {}

// The compositor's shared memory, asked for on a queue of its own so that no event of SDL's is taken from it. The object is moved back to
// the display's queue: its events (the pixel formats) have no listener.
wl_shm* shared_memory(wl_display* display)
{
wl_event_queue* const queue=client().wl_display_create_queue(display);
if(!queue)return nullptr;
wl_shm* shm=nullptr;
if(void* const wrapper=client().wl_proxy_create_wrapper(display)){
client().wl_proxy_set_queue(static_cast<wl_proxy*>(wrapper),queue);
wl_registry* const registry=wl_display_get_registry(static_cast<wl_display*>(wrapper));
client().wl_proxy_wrapper_destroy(wrapper);
if(registry){
static constexpr wl_registry_listener listener{found,gone};
wl_registry_add_listener(registry,&listener,&shm);
client().wl_display_roundtrip_queue(display,queue);
wl_registry_destroy(registry);
}
}
if(shm)client().wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(shm),nullptr);
client().wl_event_queue_destroy(queue);
return shm;
}
}

std::expected<void,std::string> WaylandContent::attach(void* display,void* surface,int width,int height)
{
const std::unexpected<std::string> failure("the Wayland window cannot be given a picture");
if(!display||!surface||!client().loaded)return failure;
wl_shm* const shm=shared_memory(static_cast<wl_display*>(display));
if(!shm)return failure;
const int size=width*height*4;
const int file=::memfd_create("zodiac_window",MFD_CLOEXEC);
if(file>=0&&::ftruncate(file,size)==0){
// The file's zero bytes are black pixels.
if(wl_shm_pool* const pool=wl_shm_create_pool(shm,file,size)){
buffer_=wl_shm_pool_create_buffer(pool,0,width,height,width*4,WL_SHM_FORMAT_XRGB8888);
wl_shm_pool_destroy(pool);
}
}
if(file>=0)::close(file);
wl_shm_destroy(shm);
if(!buffer_)return failure;
wl_surface* const target=static_cast<wl_surface*>(surface);
wl_surface_attach(target,buffer_,0,0);
wl_surface_damage(target,0,0,width,height);
wl_surface_commit(target);
descriptor_=client().wl_display_get_fd(static_cast<wl_display*>(display));
return {};
}

void WaylandContent::release() noexcept
{
if(buffer_)wl_buffer_destroy(buffer_);
buffer_=nullptr;
descriptor_=-1;
}
}
