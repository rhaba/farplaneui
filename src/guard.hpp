/**
 * Farplane UI - crash guard.
 *
 * The host runs each module call through guard::Run(). If the call throws a C++ exception or
 * raises a structured exception (access violation, divide by zero, ...), Run() catches it and
 * returns false with a description, and the host turns that one module off for the session. The
 * game and the other modules keep running.
 *
 * Structured exceptions are only seen here when the caller has an
 * Ashita::ErrorHandling::ScopedTranslator alive on this thread (the build uses /EHa).
 *
 * Faults that cannot be recovered safely (stack overflow, heap corruption) are rethrown.
 */

#ifndef FARPLANEUI_GUARD_HPP_INCLUDED
#define FARPLANEUI_GUARD_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include "host/host.hpp"

#include <cstdint>
#include <exception>
#include <string>

namespace farplaneui::guard
{
    // What went wrong in one guarded call.
    struct Fault
    {
        uint32_t code{0};         // SEH exception code; 0 for a C++ exception
        uintptr_t address{0};     // faulting instruction (SEH only), 0 if unknown
        std::string where;        // "FarplaneUI.dll+0x1A2B0" (module + offset of address), empty if unknown
        std::string what;         // exception message
    };

    // Per-module state kept by the host, same index as its module list.
    struct Health
    {
        bool faulted{false};      // turned off for the rest of the session
        const char* phase{nullptr};
        Fault fault{};
        // /fpui faults test: fire a deliberate fault inside the next guarded call of this phase.
        const char* testPhase{nullptr};
        bool testAccessViolation{false};
    };

    // True for exception codes the process cannot safely continue after.
    auto IsFatal(uint32_t code) -> bool;

    // Fills f from a translated structured exception (call only inside the catch handler).
    void FromSeh(Fault& f, const Ashita::ErrorHandling::Exception& e);

    // "EXCEPTION_ACCESS_VIOLATION" etc., or "C++ exception" for code 0.
    auto CodeName(uint32_t code) -> const char*;

    // One-line description: "<code name> (0xC0000005) at FarplaneUI.dll+0x1A2B0: <message>".
    auto Describe(const Fault& f) -> std::string;

    // Deliberate fault for /fpui faults test: an access violation or a std::runtime_error.
    [[noreturn]] void FireTest(bool accessViolation);

    /**
     * Runs fn(). Returns true if it finished normally; otherwise fills out and returns false.
     * Never calls back into the failed code.
     */
    template <class F>
    auto Run(Fault& out, F&& fn) -> bool
    {
        try
        {
            fn();
            return true;
        }
        catch (const Ashita::ErrorHandling::Exception& e)
        {
            if (IsFatal(e.GetId()))
                throw;
            FromSeh(out, e);
        }
        catch (const std::exception& e)
        {
            out      = Fault{};
            out.what = e.what();
        }
        catch (...)
        {
            out      = Fault{};
            out.what = "unknown C++ exception";
        }
        return false;
    }

    /**
     * Runs fn(arg) under a structured-exception handler. Needs no translator, so it is cheap enough
     * for paths that run on every game draw call (the draw hooks, the world ring's SetRenderTarget hook).
     * Catches access violations etc. with their code and address, and C++ exceptions (reported without
     * their message). Fatal codes are not caught.
     */
    auto RunSeh(Fault& out, void (*fn)(void*), void* arg) -> bool;

    // Appends one line to a log file (creating it); truncate = start a new file first.
    void AppendLog(const std::string& path, const std::string& line, bool truncate);

} // namespace farplaneui::guard

#endif // FARPLANEUI_GUARD_HPP_INCLUDED
