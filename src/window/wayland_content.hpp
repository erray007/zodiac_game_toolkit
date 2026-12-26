// Something to show in the window on Wayland. A compositor shows a window, and gives it the keyboard, only once it has content, and SDL
// supplies none without its renderer; so this gives it one black picture. Its own connection to nothing: it uses SDL's display and loads
// libwayland-client as SDL does, when a window opens. Linux only.
#pragma once
#include <expected>
#include <string>

struct wl_buffer;

namespace zodiac::window {
class WaylandContent{
public:
WaylandContent()=default;
WaylandContent(const WaylandContent&)=delete;
WaylandContent& operator=(const WaylandContent&)=delete;
~WaylandContent(){release();}
// Shows the picture in surface (a wl_surface of the wl_display display) and keeps it until release().
std::expected<void,std::string> attach(void* display,void* surface,int width,int height);
// The descriptor display's events arrive on, after attach().
int descriptor() const noexcept{return descriptor_;}
// After the window is gone, and before the display is.
void release() noexcept;
private:
wl_buffer* buffer_=nullptr;
int descriptor_=-1;
};
}
