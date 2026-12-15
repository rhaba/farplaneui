/**
 * Chat input comparison (comparison builds): read the game's chat input line through Tsunagi's
 * reader and through Ashita's chat manager, a few times a second, and log any difference to
 * the host comparison log. Read-only; Ashita's answers are what FarplaneUI uses.
 *
 * The summary also lists which raw values of the "state" field were seen.
 */
#include "host.hpp"

#if FARPLANEUI_HOST_DIFF

#include "core/resolve.hpp"    // Tsunagi
#include "core/sigfile.hpp"    // Tsunagi
#include "game/chat_input.hpp" // Tsunagi
#include "game/locations.hpp"  // Tsunagi

#include "ffximain_sigs.generated.hpp"

#include <cstdio>
#include <memory>
#include <span>
#include <string>

namespace host
{
    namespace
    {
        constexpr unsigned kEveryFrames = 6; // about five times a second, to catch the line while it is open

        struct Getter
        {
            const char* name;
            unsigned long long checks{0};
            unsigned long long differing{0};
            bool reported{false};
        };

        struct State
        {
            bool tried{false};
            std::string logPath;
            std::unique_ptr<tsunagi::game::ChatInput> chat;
            unsigned frame{0};
            unsigned long long passes{0};
            unsigned long long openPasses{0};      // passes where Ashita said the line was open
            unsigned long long openAgreed{0};      // passes where Tsunagi's answer matched Ashita's
            unsigned long long byState[8][2]{};    // [raw state, 7 = anything higher][Ashita said open]
            Getter getters[7] = {{"GetInputTextRaw"}, {"GetInputTextParsed"}, {"GetInputTextDisplay"}, {"GetInputTextRawLength"},
                                 {"GetInputTextRawCaretPosition"}, {"GetInputTextParsedLength"}, {"GetInputTextParsedLengthMax"}};
        };
        State g_chat;

        void Note(const std::string& text)
        {
            FILE* f = nullptr;
            if (g_chat.logPath.empty() || ::fopen_s(&f, g_chat.logPath.c_str(), "a") != 0 || f == nullptr)
                return;
            std::fputs(("chat: " + text + "\n").c_str(), f);
            std::fclose(f);
        }

        void Prepare(Core* core)
        {
            g_chat.tried   = true;
            g_chat.logPath = std::string(core->GetInstallPath()) + "\\logs\\farplaneui_hostdiff.log";
            const HMODULE module = ::GetModuleHandleA("FFXiMain.dll");
            const auto parsed    = tsunagi::core::ParseSigFile(kFfximainSigs);
            if (module == nullptr || !parsed)
            {
                Note("comparison not started: the game module or the signature table is unavailable");
                return;
            }
            const auto base  = reinterpret_cast<std::uintptr_t>(module);
            const auto* dos  = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            const auto* nt   = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<std::uintptr_t>(dos->e_lfanew));
            const auto image = std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(base), nt->OptionalHeader.SizeOfImage);
            const auto sigs  = tsunagi::core::ResolveAll(image, static_cast<std::uint32_t>(base), *parsed);
            const auto loc   = tsunagi::game::Locate(sigs);
            if (loc.chatObjectPointer == 0)
            {
                Note("comparison not started: the chat object signature did not resolve");
                return;
            }
            g_chat.chat = std::make_unique<tsunagi::game::ChatInput>(loc);
            // The other chat signatures are not used yet; say whether they resolve in the running game.
            std::string status;
            for (const char* name : {"chat_add_message", "chat_parse_input", "chat_parse_auto_translate", "chat_input_object", "packet_decrypt", "packet_encrypt",
                                     "packet_queue_1", "packet_queue_2"})
            {
                const auto* found = tsunagi::core::Find(sigs, name);
                status += std::string(" ") + name + (found != nullptr && found->address != 0 ? " ok" : " MISSING");
            }
            Note("comparison started: input line. Signatures:" + status);
        }

        template<typename A, typename B>
        void Check(Getter& getter, const A ashita, const B ours)
        {
            ++getter.checks;
            const auto theirs = static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(reinterpret_cast<const void*>(ashita)));
            const auto mine   = static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(reinterpret_cast<const void*>(ours)));
            if (theirs == mine)
                return;
            ++getter.differing;
            if (!getter.reported)
            {
                getter.reported = true;
                char line[160];
                ::sprintf_s(line, "differs: %s  ashita 0x%llX  tsunagi 0x%llX", getter.name, theirs, mine);
                Note(line);
            }
        }
    } // namespace

    void CompareChatInput(Core* core)
    {
        if (core == nullptr)
            return;
        if (!g_chat.tried)
            Prepare(core);
        if (g_chat.chat == nullptr || ++g_chat.frame % kEveryFrames != 0)
            return;
        auto* a = core->GetChatManager();
        if (a == nullptr)
            return;
        try
        {
            const tsunagi::game::ChatInput& o = *g_chat.chat;
            ++g_chat.passes;
            const std::uint8_t open = a->IsInputOpen();
            g_chat.openPasses += open != 0;
            g_chat.openAgreed += (open != 0) == (o.IsInputOpen() != 0);
            const std::uint32_t state = o.State();
            ++g_chat.byState[state < 7 ? state : 7][open != 0 ? 1 : 0];
            Check(g_chat.getters[0], a->GetInputTextRaw(), o.GetInputTextRaw());
            Check(g_chat.getters[1], a->GetInputTextParsed(), o.GetInputTextParsed());
            Check(g_chat.getters[2], a->GetInputTextDisplay(), o.GetInputTextDisplay());
            Check(g_chat.getters[3], static_cast<std::uintptr_t>(a->GetInputTextRawLength()), static_cast<std::uintptr_t>(o.GetInputTextRawLength()));
            Check(g_chat.getters[4], static_cast<std::uintptr_t>(a->GetInputTextRawCaretPosition()), static_cast<std::uintptr_t>(o.GetInputTextRawCaretPosition()));
            Check(g_chat.getters[5], static_cast<std::uintptr_t>(a->GetInputTextParsedLength()), static_cast<std::uintptr_t>(o.GetInputTextParsedLength()));
            Check(g_chat.getters[6], static_cast<std::uintptr_t>(a->GetInputTextParsedLengthMax()), static_cast<std::uintptr_t>(o.GetInputTextParsedLengthMax()));
        }
        catch (...)
        {
            g_chat.chat.reset();
            Note("comparison stopped by a fault");
        }
    }

    void CompareChatInputShutdown(void)
    {
        if (g_chat.tried && g_chat.passes != 0)
        {
            Note("summary: input line " + std::to_string(g_chat.passes) + " passes, open in " + std::to_string(g_chat.openPasses) +
                 " of them; open state agreed with Ashita " + std::to_string(g_chat.openAgreed) + " times");
            for (unsigned s = 0; s < 8; ++s)
                if (g_chat.byState[s][0] != 0 || g_chat.byState[s][1] != 0)
                    Note("summary: raw state " + std::to_string(s) + (s == 7 ? " or higher" : "") + ": Ashita said closed " + std::to_string(g_chat.byState[s][0]) +
                         " times, open " + std::to_string(g_chat.byState[s][1]) + " times");
            for (const Getter& g : g_chat.getters)
                Note(std::string("summary: ") + g.name + " " + std::to_string(g.checks) + " checks, " + std::to_string(g.differing) + " differing");
        }
        g_chat = State{};
    }
} // namespace host

#else

namespace host
{
    void CompareChatInput(Core*) {}
    void CompareChatInputShutdown(void) {}
} // namespace host

#endif
