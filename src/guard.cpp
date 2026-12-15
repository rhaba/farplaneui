/**
 * Farplane UI - crash guard (see guard.hpp).
 */

#include "guard.hpp"

#include <cstdio>
#include <ctime>
#include <stdexcept>

namespace farplaneui::guard
{
    namespace
    {
        constexpr uint32_t kHeapCorruption = 0xC0000374u; // STATUS_HEAP_CORRUPTION
        constexpr uint32_t kStackBufferOverrun = 0xC0000409u; // STATUS_STACK_BUFFER_OVERRUN (/GS)

        // "<dll>+0x<offset>" for an address inside a loaded module, or "" if it is in none.
        auto ModuleOffset(uintptr_t address) -> std::string
        {
            if (address == 0)
                return {};
            HMODULE mod = nullptr;
            if (!::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                      reinterpret_cast<LPCSTR>(address), &mod) ||
                mod == nullptr)
                return {};
            char path[MAX_PATH] = {};
            if (::GetModuleFileNameA(mod, path, MAX_PATH) == 0)
                return {};
            const char* name = path;
            for (const char* p = path; *p != '\0'; ++p)
                if (*p == '\\' || *p == '/')
                    name = p + 1;
            char buf[MAX_PATH + 32];
            ::sprintf_s(buf, "%s+0x%X", name, static_cast<unsigned>(address - reinterpret_cast<uintptr_t>(mod)));
            return buf;
        }

        constexpr uint32_t kCppException = 0xE06D7363u; // MSVC's code for a C++ throw

        struct SehInfo
        {
            uint32_t code;
            uintptr_t address;
        };

        auto SehFilter(const EXCEPTION_POINTERS* ep, SehInfo* info) -> int
        {
            info->code    = ep->ExceptionRecord->ExceptionCode;
            info->address = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
            return IsFatal(info->code) ? EXCEPTION_CONTINUE_SEARCH : EXCEPTION_EXECUTE_HANDLER;
        }

        // Kept free of C++ objects: __try is not allowed in a function that needs object unwinding.
        auto RunSehRaw(void (*fn)(void*), void* arg, SehInfo* info) -> bool
        {
            __try
            {
                fn(arg);
                return true;
            }
            __except (SehFilter(GetExceptionInformation(), info))
            {
                return false;
            }
        }
    } // namespace

    auto RunSeh(Fault& out, void (*fn)(void*), void* arg) -> bool
    {
        SehInfo info{};
        if (RunSehRaw(fn, arg, &info))
            return true;
        out = Fault{};
        if (info.code == kCppException)
            out.what = "C++ exception (message not available on this path)";
        else
        {
            out.code    = info.code;
            out.address = info.address;
            out.where   = ModuleOffset(info.address);
        }
        return false;
    }

    auto IsFatal(const uint32_t code) -> bool
    {
        return code == EXCEPTION_STACK_OVERFLOW || code == kHeapCorruption || code == kStackBufferOverrun;
    }

    void FromSeh(Fault& f, const Ashita::ErrorHandling::Exception& e)
    {
        f      = Fault{};
        f.code = e.GetId();
        // The exception record is still valid while the catch handler runs; copy what we need now.
        const auto* ptrs = e.GetPointers();
        if (ptrs != nullptr && ptrs->ExceptionRecord != nullptr)
            f.address = reinterpret_cast<uintptr_t>(ptrs->ExceptionRecord->ExceptionAddress);
        f.where = ModuleOffset(f.address);
        f.what  = e.what();
    }

    auto CodeName(const uint32_t code) -> const char*
    {
        switch (code)
        {
            case 0:
                return "C++ exception";
            case EXCEPTION_ACCESS_VIOLATION:
                return "access violation";
            case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
                return "array bounds exceeded";
            case EXCEPTION_DATATYPE_MISALIGNMENT:
                return "misaligned data";
            case EXCEPTION_FLT_DIVIDE_BY_ZERO:
            case EXCEPTION_INT_DIVIDE_BY_ZERO:
                return "divide by zero";
            case EXCEPTION_FLT_INVALID_OPERATION:
                return "invalid float operation";
            case EXCEPTION_ILLEGAL_INSTRUCTION:
                return "illegal instruction";
            case EXCEPTION_IN_PAGE_ERROR:
                return "page error";
            case EXCEPTION_PRIV_INSTRUCTION:
                return "privileged instruction";
            case EXCEPTION_STACK_OVERFLOW:
                return "stack overflow";
            default:
                return "structured exception";
        }
    }

    auto Describe(const Fault& f) -> std::string
    {
        char head[96];
        if (f.code == 0)
            ::sprintf_s(head, "%s", CodeName(0));
        else
            ::sprintf_s(head, "%s (0x%08X)", CodeName(f.code), f.code);
        std::string s = head;
        if (!f.where.empty())
            s += " at " + f.where;
        if (!f.what.empty())
            s += ": " + f.what;
        return s;
    }

    void FireTest(const bool accessViolation)
    {
        if (accessViolation)
        {
            volatile int* target = nullptr;
#pragma warning(suppress : 6011) // /analyze: the null write is the test
            *target = 1; // deliberate: raises EXCEPTION_ACCESS_VIOLATION
        }
        throw std::runtime_error("FarplaneUI fault test");
    }

    void AppendLog(const std::string& path, const std::string& line, const bool truncate)
    {
        FILE* f = nullptr;
        if (::fopen_s(&f, path.c_str(), truncate ? "w" : "a") != 0 || f == nullptr)
            return;
        const std::time_t now = std::time(nullptr);
        std::tm tm{};
        ::localtime_s(&tm, &now);
        char stamp[32];
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tm);
        std::fprintf(f, "%s  %s\n", stamp, line.c_str());
        std::fclose(f);
    }

} // namespace farplaneui::guard
