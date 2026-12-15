// FarplaneUI - cancellable HTTPS GET (see httpget.hpp).
#include "httpget.hpp"

#include <Windows.h>
#include <winhttp.h>

#pragma comment(lib, "winhttp.lib")

namespace farplaneui::http
{
    void HttpCancel::Cancel(void)
    {
        std::lock_guard<std::mutex> lock(mu_);
        cancelled_ = true;
        if (live_ != nullptr)
        {
            ::WinHttpCloseHandle(static_cast<HINTERNET>(live_)); // the worker's blocked WinHttp call returns now
            live_ = nullptr;
        }
    }
    auto HttpCancel::Cancelled(void) -> bool
    {
        std::lock_guard<std::mutex> lock(mu_);
        return cancelled_;
    }
    auto HttpCancel::Arm(void* request) -> bool
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (cancelled_)
            return false;
        live_ = request;
        return true;
    }
    auto HttpCancel::Disarm(void) -> bool
    {
        std::lock_guard<std::mutex> lock(mu_);
        const bool mine = live_ != nullptr;
        live_           = nullptr;
        return mine;
    }

    auto Get(const wchar_t* host, const wchar_t* path, size_t maxBytes, std::string* body, std::string* error, HttpCancel* cancel) -> bool
    {
        char site[128] = {};
        ::WideCharToMultiByte(CP_UTF8, 0, host, -1, site, static_cast<int>(sizeof site) - 1, nullptr, nullptr);

        bool ok     = false;
        HINTERNET s = ::WinHttpOpen(L"FarplaneUI", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        HINTERNET c = s != nullptr ? ::WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
        HINTERNET r = c != nullptr ? ::WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : nullptr;
        bool armed  = false;
        if (r != nullptr)
        {
            armed = cancel == nullptr || cancel->Arm(r);
            if (!armed)
                *error = "cancelled";
        }
        if (r != nullptr && armed)
        {
            ::WinHttpSetTimeouts(r, 5000, 5000, 8000, 8000);
            if (::WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && ::WinHttpReceiveResponse(r, nullptr))
            {
                DWORD code = 0, size = sizeof(code);
                ::WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
                DWORD avail = 0;
                while (::WinHttpQueryDataAvailable(r, &avail) && avail > 0 && body->size() < maxBytes)
                {
                    std::string chunk(avail, '\0');
                    DWORD got = 0;
                    if (!::WinHttpReadData(r, chunk.data(), avail, &got) || got == 0)
                        break;
                    body->append(chunk.data(), got);
                }
                ok = code == 200;
                if (!ok)
                    *error = std::string(site) + " answered " + std::to_string(code);
            }
            else
                *error = std::string("couldn't reach ") + site;
        }
        else if (r == nullptr)
            *error = std::string("couldn't reach ") + site;

        // Cancel may have closed r already (and the calls above then failed fast); only close what is still ours.
        const bool ownR = r != nullptr && (cancel == nullptr ? true : armed ? cancel->Disarm() : true);
        if (ownR)
            ::WinHttpCloseHandle(r);
        if (cancel != nullptr && armed && !ownR)
        {
            ok     = false;
            *error = "cancelled";
        }
        if (c != nullptr)
            ::WinHttpCloseHandle(c);
        if (s != nullptr)
            ::WinHttpCloseHandle(s);
        return ok;
    }
} // namespace farplaneui::http
