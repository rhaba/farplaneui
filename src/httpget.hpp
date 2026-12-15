// FarplaneUI - one HTTPS GET on a worker thread that the plugin can cut short.
//
// WinHTTP's synchronous calls block for their whole timeout (up to ~26 s with connect + send + receive) when a
// site is slow or unreachable, and Release() joins the worker, so unloading the plugin froze the game for that
// long. Closing the request handle from another thread makes the blocked call return at once; HttpCancel does
// that safely (the worker never closes a handle Cancel already closed, and never starts one after Cancel).
#pragma once

#include <mutex>
#include <string>

namespace farplaneui::http
{
    class HttpCancel
    {
    public:
        // Main thread (Release): abort the request in flight, and refuse any later one.
        void Cancel(void);
        auto Cancelled(void) -> bool;

        // Worker side, used by Get.
        auto Arm(void* request) -> bool; // false: cancelled already, don't send
        auto Disarm(void) -> bool;       // true: the worker still owns the handle and must close it

    private:
        std::mutex mu_;
        void* live_{nullptr};
        bool cancelled_{false};
    };

    // GET https://host/path. Reads at most maxBytes. Returns true on HTTP 200 with *body filled; otherwise
    // *error says why in plain words ("couldn't reach <site>", "<site> answered 503", "cancelled").
    auto Get(const wchar_t* host, const wchar_t* path, size_t maxBytes, std::string* body, std::string* error, HttpCancel* cancel) -> bool;
} // namespace farplaneui::http
