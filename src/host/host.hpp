/**
 * The host seam: the one header through which FarplaneUI names whatever it runs inside.
 *
 * Today the host is Ashita v4, so every name here is an alias for an Ashita type. Modules use
 * these names and never include Ashita.h or write an Ashita type themselves. That keeps the
 * whole dependency in one place, so a second host (Tsunagi) can be put behind the same names
 * and compared with this one in game before anything is switched over.
 *
 * Exceptions, which are the Ashita entry point itself and stay Ashita-specific by design:
 *   farplaneui.hpp / farplaneui.cpp  (the IPlugin implementation and its plugin flags)
 *   guard.hpp / guard.cpp            (the SDK's structured-exception translator)
 */
#pragma once

#include "Ashita.h"

#include <cstdint>
#include <string>
#include <utility>

namespace host
{
    // Services
    using Core      = IAshitaCore;
    using Log       = ILogManager;
    using Gui       = IGuiManager;
    using Config    = IConfigurationManager;
    using Chat      = IChatManager;
    using Resources = IResourceManager;
    using Memory    = IMemoryManager;

    // Game state
    using Party   = IParty;
    using Entity  = IEntity;
    using Target  = ITarget;
    using Player  = IPlayer;
    using Recast  = IRecast;
    using CastBar = ICastBar;

    // Resource records
    using Item    = IItem;
    using Spell   = ISpell;
    using Ability = IAbility;

    // Input
    using Keyboard = IKeyboard;

    // The settings store. Always use this instead of core->GetConfigurationManager(): in a
    // comparison build (FARPLANEUI_HOST_DIFF) it returns a wrapper that answers from Ashita and
    // checks every answer against Tsunagi's store.
    auto ConfigOf(Core* core) -> Config*;

    // The GUI. Always use this instead of core->GetGuiManager(): in a comparison build it returns
    // an object that draws through Ashita's GUI or Tsunagi's, switchable live.
    auto GuiOf(Core* core) -> Gui*;

    // Put one of these around the part of each frame in which FarplaneUI draws. In a comparison
    // build with Tsunagi's GUI active it opens and closes Tsunagi's frame; otherwise it does nothing.
    class GuiFrame
    {
    public:
        GuiFrame(Core* core, IDirect3DDevice8* device);
        ~GuiFrame(void);
        GuiFrame(const GuiFrame&)                    = delete;
        auto operator=(const GuiFrame&) -> GuiFrame& = delete;
    };

    // True while the host itself is drawing on the device, so the plugin's own device hooks can
    // ignore those calls. Always false in a normal build.
    auto GuiDrawing(void) -> bool;

    // `/fpui host gui [ashita|tsunagi]`: switch (or with an empty argument, report). Returns the
    // line to print.
    auto GuiCommand(Core* core, const std::string& which) -> std::string;

    // `/fpui host probe` (comparison builds): check that Tsunagi's signatures lead to the game
    // structures Ashita reads, write the details to the host comparison log, and return a
    // one-line result. Read-only.
    auto ProbeGameState(Core* core) -> std::string;

    // Comparison builds: call once a frame after login. Every couple of seconds it reads the game
    // state through Tsunagi and through Ashita and logs any difference. Does nothing otherwise.
    void CompareGameState(Core* core);
    void CompareGameStateShutdown(void);

    // Comparison builds: call once a frame after login. Once per session, a slice per frame, it reads
    // the game's data files (spells, abilities, items, names) through Tsunagi and compares with
    // Ashita's resource manager. Does nothing otherwise.
    void CompareResources(Core* core);
    void CompareResourcesShutdown(void);

    // Comparison builds: call for every packet the host reports, with everything it reports.
    // Checks that Tsunagi's splitter finds the same packet in the buffer it arrived in.
    // Read-only. Does nothing otherwise.
    void ComparePacket(Core* core, bool incoming, std::uint16_t id, std::uint32_t size, const std::uint8_t* data, std::uint32_t sizeChunk,
                       const std::uint8_t* dataChunk, bool injected, bool blocked);
    void ComparePacketShutdown(void);

    // Comparison builds: call once a frame after login. A few times a second it reads the chat
    // input line through Tsunagi and through Ashita and logs any difference. Read-only.
    void CompareChatInput(Core* core);
    void CompareChatInputShutdown(void);

    // Comparison builds: a one-time chat line once the first difference has been logged, else
    // empty. Always empty in a normal build.
    auto DiffNotice(void) -> std::string;
    // Drop comparison state when the plugin unloads.
    void DiffShutdown(void);

    // A read of game memory that returns `fallback` instead of faulting on a bad address.
    template<typename T>
    auto SafeRead(const std::uintptr_t address, const T fallback) -> T
    {
        return Ashita::Memory::SafeRead<T>(address, fallback);
    }

    // Byte-pattern scan; arguments as the host's scanner takes them (base, size, pattern, offset, match index).
    template<typename... Args>
    auto FindPattern(Args&&... args) -> std::uintptr_t
    {
        return Ashita::Memory::FindPattern(std::forward<Args>(args)...);
    }
} // namespace host
