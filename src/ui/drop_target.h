#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <functional>
#include <string>

namespace opendm::ui {

class DropTargetWindow {
public:
    using DropUrlCallback = std::function<void(const std::string& url)>;

    DropTargetWindow() = default;
    ~DropTargetWindow();

    void set_callback(DropUrlCallback cb);
    void show(HWND owner);
    void hide();
    void refresh();
    bool is_visible() const;

private:
    HWND hwnd_ = nullptr;
    DropUrlCallback on_url_;

    void render_capsule();
    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
};

} // namespace opendm::ui
