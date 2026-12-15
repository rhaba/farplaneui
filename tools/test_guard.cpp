/**
 * Test for src/guard.cpp (the crash guard), outside the game.
 *
 * Drives guard::Run (with Ashita's ScopedTranslator, as the host's Ashita callbacks use it) and
 * guard::RunSeh (as the draw hooks use it) through real access violations, divide by zero and C++
 * throws, and checks that each is caught with the right code / message and that code after a caught
 * fault keeps running. Also checks that destructors in the faulting frame run (/EHa unwinding).
 *
 * Build and run (x86 Developer Command Prompt, from the repo root; /EHa as the plugin uses):
 *   cl /nologo /std:c++20 /EHa /W4 /DNOMINMAX /Isrc /IAshita\plugins\sdk tools\test_guard.cpp src\guard.cpp /Fe:out\test_guard.exe && out\test_guard.exe
 * Exit code 0 = all checks passed.
 */

#include "guard.hpp"

#include <cstdio>
#include <stdexcept>

using namespace farplaneui;

namespace
{
    int failures = 0;

    void Check(const bool ok, const char* what)
    {
        std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
        if (!ok)
            ++failures;
    }

    int g_destroyed = 0;
    struct Witness
    {
        ~Witness() { ++g_destroyed; }
    };

    volatile int g_zero = 0;

    void AccessViolation(void*)
    {
        Witness w;
        volatile int* target = nullptr;
        *target = 1;
    }
    void DivideByZero(void*)
    {
        Witness w;
        volatile int x = 1 / g_zero;
        (void)x;
    }
    void Throws(void*)
    {
        Witness w;
        throw std::runtime_error("boom");
    }
    void Fine(void* p) { *static_cast<int*>(p) = 42; }
} // namespace

int main()
{
    // guard::Run under the SDK translator (the Ashita-callback path).
    {
        Ashita::ErrorHandling::ScopedTranslator translator;
        guard::Fault f;

        g_destroyed = 0;
        bool ok     = guard::Run(f, [] { AccessViolation(nullptr); });
        Check(!ok && f.code == EXCEPTION_ACCESS_VIOLATION, "Run: access violation caught with its code");
        Check(f.address != 0 && f.where.find("+0x") != std::string::npos, "Run: fault address resolved to module+offset");
        Check(g_destroyed == 1, "Run: destructor in the faulting frame ran");

        g_destroyed = 0;
        ok          = guard::Run(f, [] { DivideByZero(nullptr); });
        Check(!ok && f.code == EXCEPTION_INT_DIVIDE_BY_ZERO, "Run: integer divide by zero caught");
        Check(g_destroyed == 1, "Run: destructor ran (divide by zero)");

        g_destroyed = 0;
        ok          = guard::Run(f, [] { Throws(nullptr); });
        Check(!ok && f.code == 0 && f.what == "boom", "Run: C++ exception caught with its message");
        Check(g_destroyed == 1, "Run: destructor ran (C++ throw)");

        ok = guard::Run(f, [] { guard::FireTest(true); });
        Check(!ok && f.code == EXCEPTION_ACCESS_VIOLATION, "Run: FireTest(av) raises an access violation");
        ok = guard::Run(f, [] { guard::FireTest(false); });
        Check(!ok && f.code == 0 && f.what == "FarplaneUI fault test", "Run: FireTest(throw) raises the test exception");

        int value = 0;
        ok        = guard::Run(f, [&] { Fine(&value); });
        Check(ok && value == 42, "Run: normal call returns true and runs");
        Check(guard::Describe(f).empty() == false, "Describe: non-empty");
    }

    // guard::RunSeh without any translator (the draw-hook path).
    {
        guard::Fault f;
        g_destroyed = 0;
        bool ok     = guard::RunSeh(f, &AccessViolation, nullptr);
        Check(!ok && f.code == EXCEPTION_ACCESS_VIOLATION && f.address != 0, "RunSeh: access violation caught with code and address");
        Check(g_destroyed == 1, "RunSeh: destructor in the faulting frame ran");

        g_destroyed = 0;
        ok          = guard::RunSeh(f, &Throws, nullptr);
        Check(!ok && f.code == 0 && !f.what.empty(), "RunSeh: C++ exception caught");
        Check(g_destroyed == 1, "RunSeh: destructor ran (C++ throw)");

        int value = 0;
        ok        = guard::RunSeh(f, &Fine, &value);
        Check(ok && value == 42, "RunSeh: normal call returns true and runs");

        // Many faults in a row: nothing leaks or breaks the handler chain.
        int caught = 0;
        for (int i = 0; i < 1000; ++i)
            caught += guard::RunSeh(f, &AccessViolation, nullptr) ? 0 : 1;
        Check(caught == 1000, "RunSeh: 1000 consecutive faults all caught");
    }

    Check(guard::IsFatal(EXCEPTION_STACK_OVERFLOW) && guard::IsFatal(0xC0000374u) && !guard::IsFatal(EXCEPTION_ACCESS_VIOLATION),
          "IsFatal: stack overflow / heap corruption are fatal, access violation is not");

    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
