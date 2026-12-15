/**
 * Farplane UI - helpers shared by the built-in modules.
 */
#include "common.hpp"
#include "../ember.hpp"
#include "../ember_rail.h"
#include "../mobdb.hpp"
#include "../rendered.hpp"

#include <array>
#include <cstdio>
#include <cstring>

namespace farplaneui::mod
{
    auto BeginPanel(Context& ctx, host::Gui* gui, const char* id, bool* show, bool docked, const Rect& dock, const Rect& user, bool locked,
        float bgAlpha, bool useArt, ImGuiWindowFlags extra, bool border, bool fullRect) -> Panel
    {
        Panel p{gui, false, 0, 0};
        const ImGuiWindowFlags f = ui::DockWindow(gui, docked, dock, user, locked, (extra & ImGuiWindowFlags_AlwaysAutoResize) != 0) | ImGuiWindowFlags_NoTitleBar |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoFocusOnAppearing | extra;
        p.movable = (f & ImGuiWindowFlags_NoMove) == 0;
        p.resizable = (f & (ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize)) == 0;
        if (ember::On())
        {
            // Inside the dock: no frame of its own (the dock is the frame). Elsewhere: a glass panel.
            const Rect& d     = ctx.layout.dock;
            const bool inDock = docked && d.w > 0 && dock.y >= d.y - 1 && dock.y + dock.h <= d.y + d.h + 1;
            // The glass is the window's own rounded background + border (an item the size of the window
            // would grow auto-resizing windows every frame).
            const auto& t    = ember::T();
            const bool glass = !inDock && bgAlpha > 0.0f;
            // A pill (target, resting, XP) in Modern: the supplied status bar frame is its glass and border.
            const bool barArt = glass && fullRect && ember::CurrentDockTheme() == ember::DockTheme::Modern && ember::Tex(ctx, "bar_frame") != nullptr;
            gui->PushStyleColor(ImGuiCol_WindowBg, ToVec4(glass && !barArt ? t.glass : Rgba{0, 0, 0, 0}));
            gui->PushStyleColor(ImGuiCol_Border, ToVec4(glass && !barArt ? t.edge : Rgba{0, 0, 0, 0}));
            gui->PushStyleColor(ImGuiCol_Text, ToVec4(t.ivory));
            p.colors = 3;
            gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, glass ? 1.0f : 0.0f);
            gui->PushStyleVar(ImGuiStyleVar_WindowRounding, glass ? t.S(t.radius) : 0.0f);
            // Out-of-dock panels inset their content. fullRect does not: the pill is the layout rect.
            gui->PushStyleVar(ImGuiStyleVar_WindowPadding, inDock || fullRect ? ImVec2(0, 0) : ImVec2(12, 6));
            p.vars = 3;
            p.open = gui->Begin(id, show, f);
            if (p.open)
                p.baseFont = ember::style::PushBase(gui, ctx.layout.screenH > 0.0f ? ctx.layout.screenH / 1080.0f : 1.0f);
            if (p.open && barArt)
                ember::BarFrame(ctx, gui, gui->GetWindowPos(), gui->GetWindowSize());
            return p;
        }
        UINT tw = 0, th = 0;
        IDirect3DTexture8* frame = useArt ? ctx.Art("panel_9slice", &tw, &th) : nullptr;
        gui->PushStyleColor(ImGuiCol_WindowBg, ToVec4(Rgba{art::twilight_dark.r, art::twilight_dark.g, art::twilight_dark.b, bgAlpha}));
        gui->PushStyleColor(ImGuiCol_Border, ToVec4(frame != nullptr ? Rgba{0, 0, 0, 0} : art::ember));
        gui->PushStyleColor(ImGuiCol_Text, ToVec4(art::amber));
        p.colors = 3;
        gui->PushStyleVar(ImGuiStyleVar_WindowBorderSize, frame != nullptr || !border ? 0.0f : 1.0f);
        gui->PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        const ImVec2 pad = fullRect ? ImVec2(0, 0) : (frame != nullptr ? ImVec2(14, 12) : ImVec2(8, 6));
        gui->PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
        p.vars = 3;
        p.open = gui->Begin(id, show, f);
        if (p.open)
            p.baseFont = ember::style::PushBase(gui, ctx.layout.screenH > 0.0f ? ctx.layout.screenH / 1080.0f : 1.0f);
        if (p.open && frame != nullptr)
        {
            ui::NineSlice(gui, frame, tw, th, gui->GetWindowPos(), gui->GetWindowSize(), 40.0f, 16.0f, Rgba{1, 1, 1, 1}, 1.0f);
        }
        return p;
    }

    void StripBar(Context& ctx, host::Gui* gui, float frac, const Rgba& fill)
    {
        const ImVec2 bp = gui->GetCursorScreenPos();
        const float w   = gui->GetContentRegionAvail().x;
        DrawBar(ctx, gui, bp, ImVec2(w, kStripBarH), frac, fill, 1.0f, true);
        gui->Dummy(ImVec2(w, kStripBarH));
    }

    namespace
    {
        // The game's UTC clock: FFXiMain global -> object -> +0x0C.
        auto UtcStamp(void) -> uint32_t
        {
            static uintptr_t pointer = 0;
            static bool scanned      = false;
            if (!scanned)
            {
                scanned = true;
                if (const HMODULE m = ::GetModuleHandleA("FFXiMain.dll"); m != nullptr)
                {
                    const auto base = reinterpret_cast<uintptr_t>(m);
                    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
                    const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + static_cast<uintptr_t>(dos->e_lfanew));
                    pointer = host::FindPattern(base, nt->OptionalHeader.SizeOfImage, "8B0D????????8B410C8B49108D04808D04808D04808D04C1C3", 2, 0);
                }
            }
            if (pointer == 0)
                return 0;
            // Checked reads, like the other game readers here: at logout or character select the object can be
            // stale, and this runs every frame from several modules.
            const uintptr_t global = host::SafeRead<uint32_t>(pointer, 0u);
            const uintptr_t object = global != 0 ? host::SafeRead<uint32_t>(global, 0u) : 0u;
            return object != 0 ? host::SafeRead<uint32_t>(object + 0x0C, 0u) : 0u;
        }
    } // namespace

    auto IsObject(host::Entity* ent, uint32_t index) -> bool
    {
        if (ent == nullptr || (ent->GetSpawnFlags(index) & 0x11u) != 0) // 0x01 player, 0x10 monster
            return false;
        return ent->GetType(index) >= 2;
    }
    auto ShowObjects(void) -> bool&
    {
        static bool show = false;
        return show;
    }

    auto EarthTime(void) -> uint32_t
    {
        const uint32_t utc = UtcStamp();
        return utc != 0 ? utc : static_cast<uint32_t>(::time(nullptr));
    }

    auto NearbyMobs(Context& ctx) -> const std::vector<uint16_t>&
    {
        static std::vector<uint16_t> mobs;
        static ULONGLONG scannedAt = 0;
        const ULONGLONG now = ::GetTickCount64();
        if (now - scannedAt < 200)
            return mobs;
        scannedAt = now;
        mobs.clear();
        auto* mm  = ctx.core->GetMemoryManager();
        auto* ent = mm != nullptr ? mm->GetEntity() : nullptr;
        if (ent == nullptr)
            return mobs;
        for (uint32_t i = 1; i < 0x400; ++i)
            if (ent->GetRawEntity(i) != nullptr && rendered::IsMonster(ent->GetSpawnFlags(i)))
                mobs.push_back(static_cast<uint16_t>(i));
        return mobs;
    }

    namespace
    {
        constexpr uint16_t kFirstNonMonsterIndex = 0x400; // monsters and NPCs live below this, players above
        constexpr uint32_t kStatusResting        = 33;
        // A placeholder: the server id is on an NM's PH list as a real placeholder or a lottery spawn (a lottery
        // lock or an inactive entry never pops), as the target bar's mob info reads it.
        auto IsPlaceholder(const NmRecord* asPh) -> bool
        {
            if (asPh == nullptr)
                return false;
            for (const auto& l : asPh->links)
                if (l.type == "Placeholder" || l.type == "Lottery")
                    return true;
            return false;
        }
    } // namespace

    auto MobFactsOf(Context& ctx, uint16_t index) -> aggro::MobFacts
    {
        struct Entry
        {
            uint32_t serverId{0}, zone{0xFFFFFFFFu};
            aggro::MobFacts facts;
        };
        static std::array<Entry, kFirstNonMonsterIndex> cache;
        auto* mm  = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
        auto* ent = mm != nullptr ? mm->GetEntity() : nullptr;
        if (ent == nullptr || index == 0 || index >= kFirstNonMonsterIndex || ent->GetRawEntity(index) == nullptr)
            return {};
        const uint32_t zone     = mm->GetParty()->GetMemberZone(0);
        const uint32_t serverId = ent->GetServerId(index);
        Entry& e                = cache[index];
        if (e.serverId == serverId && e.zone == zone)
            return e.facts;
        const char* name = ent->GetName(index);
        if (name == nullptr || name[0] == '\0')
            return {}; // a fresh spawn before its name arrives: look again next frame, do not cache "unknown"
        e.serverId = serverId, e.zone = zone, e.facts = {};
        MobDb& db = MobDb::Shared();
        db.Load(ctx.resourceDir + "mobdb\\", zone);
        const MobInfo* info = db.Find(index, name);
        if (info == nullptr)
            return e.facts;
        const MobServer* srv = db.Server(serverId, name);
        aggro::MobFacts& f   = e.facts;
        f.known       = true;
        f.aggressive  = info->aggro;
        f.notorious   = info->notorious || (srv != nullptr && srv->notorious);
        f.placeholder = IsPlaceholder(db.Placeholder(serverId));
        f.links       = info->link;
        f.trueSight   = info->trueSight;
        f.detect      = static_cast<uint16_t>((info->sight ? aggro::kSight : 0) | (info->sound ? aggro::kSound : 0) | (info->scent ? aggro::kScent : 0) |
                                         (info->blood ? aggro::kBlood : 0) | (info->magic ? aggro::kMagic : 0) | (info->ja ? aggro::kJa : 0) |
                                         (info->trueSight ? aggro::kTrueSight : 0) | (info->link ? aggro::kLink : 0));
        f.minLevel    = info->minLevel;
        f.maxLevel    = info->maxLevel;
        return f;
    }

    auto PartyHasMainJob(Context& ctx, uint8_t job) -> bool
    {
        if (job == 0 || ctx.core == nullptr)
            return false;
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        for (uint32_t i = 0; i < 6; ++i)
            if (party->GetMemberIsActive(i) != 0 && party->GetMemberMainJob(i) == job)
                return true;
        return false;
    }

    auto JobAbbrev(uint8_t job) -> const char*
    {
        static constexpr const char* kJobs[] = {"", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG", "SAM",
            "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN"};
        return job < std::size(kJobs) ? kJobs[job] : "";
    }

    auto MobStance(Context& ctx, uint16_t index) -> aggro::Stance
    {
        const aggro::MobFacts facts = MobFactsOf(ctx, index);
        if (!facts.known)
            return aggro::Stance::Unknown;
        auto* mm         = ctx.core->GetMemoryManager();
        const int level  = static_cast<int>(mm->GetPlayer()->GetMainJobLevel());
        const uint32_t me = mm->GetParty()->GetMemberTargetIndex(0);
        const bool resting = me != 0 && mm->GetEntity()->GetRawEntity(me) != nullptr && mm->GetEntity()->GetStatus(me) == kStatusResting;
        return aggro::Classify(facts, level, resting);
    }

    auto Zoning(const Context& ctx) -> bool
    {
        auto* mm     = ctx.core != nullptr ? ctx.core->GetMemoryManager() : nullptr;
        auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
        return player != nullptr && player->GetIsZoning() != 0;
    }

    auto PlayerBuffs(Context& ctx) -> std::vector<Buff>
    {
        std::vector<Buff> out;
        auto* mm     = ctx.core->GetMemoryManager();
        auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
        if (player == nullptr)
            return out;
        const int16_t* icons   = player->GetStatusIcons();
        const uint32_t* timers = player->GetStatusTimers();
        const uint32_t utc     = UtcStamp();
        const uint32_t clock   = utc != 0 ? (utc - 0x3C307D70u) * 60u : 0;
        for (uint32_t i = 0; icons != nullptr && i < 32; ++i)
        {
            const int16_t sid = icons[i];
            if (sid <= 0 || sid == 255)
                continue;
            Buff b{static_cast<uint16_t>(sid), i, -1.0};
            if (timers != nullptr && utc != 0 && timers[i] != 0x7FFFFFFFu)
            {
                const auto left = static_cast<int32_t>(timers[i] - clock); // wraps correctly
                if (left <= 0)
                    continue;
                b.seconds = left / 60.0;
            }
            out.push_back(b);
        }
        return out;
    }
    // Party buffs, read from memory: yourself from host::Player; others from the party status icons the game
    // shares (icon low byte + 2 high bits per slot from the bit mask), matched by server id.
    auto MemberBuffs(Context& ctx, uint32_t slot, uint32_t serverId) -> std::vector<uint16_t>
    {
        std::vector<uint16_t> out;
        if (slot == 0)
        {
            for (const auto& b : mod::PlayerBuffs(ctx))
                out.push_back(b.id);
            return out;
        }
        auto* party = ctx.core->GetMemoryManager()->GetParty();
        // partystatusicons_t::Members is 5 entries for the other members. You are slot 0 and
        // come from host::Player above. Walking this table to 6 would read past the structure.
        for (uint32_t i = 0; i < 5; ++i)
        {
            if (party->GetStatusIconsServerId(i) != serverId)
                continue;
            const uint8_t* icons = party->GetStatusIcons(i);
            const uint64_t mask  = party->GetStatusIconsBitMask(i);
            for (uint32_t j = 0; icons != nullptr && j < 32; ++j)
            {
                if (icons[j] == 0xFF)
                    continue;
                out.push_back(static_cast<uint16_t>(icons[j] | (((mask >> (2 * j)) & 3u) << 8)));
            }
        }
        return out;
    }
    namespace
    {
        auto TopMenuHeaderAt(uintptr_t base) -> uintptr_t
        {
            const uintptr_t sub   = host::SafeRead<uint32_t>(base, 0u);
            const uintptr_t value = sub != 0 ? host::SafeRead<uint32_t>(sub, 0u) : 0u;
            return value != 0 ? host::SafeRead<uint32_t>(value + 4, 0u) : 0u;
        }
        uintptr_t g_menuBase = 0;
    } // namespace
    auto TopMenuObject(void) -> uintptr_t
    {
        (void)TopMenuName();
        if (g_menuBase == 0)
            return 0;
        const uintptr_t sub = host::SafeRead<uint32_t>(g_menuBase, 0u);
        return sub != 0 ? host::SafeRead<uint32_t>(sub, 0u) : 0u;
    }
    auto TopMenuHeader(void) -> uintptr_t
    {
        (void)TopMenuName(); // ensures the scan ran
        return g_menuBase != 0 ? TopMenuHeaderAt(g_menuBase) : 0;
    }
    // statustimers' check: sig "8B4424046A016A0050B9????????E8????????F6D81BC040C3", the object at *(sig+10),
    // byte +0xB4 = 1 while the game's interface is hidden (cutscenes), 0 while it shows (NPC dialog included).
    auto GameInterfaceHidden(void) -> int
    {
        static uintptr_t sig  = 0;
        static bool scanned   = false;
        if (!scanned)
        {
            scanned = true;
            if (const HMODULE m = ::GetModuleHandleA("FFXiMain.dll"); m != nullptr)
            {
                const auto b    = reinterpret_cast<uintptr_t>(m);
                const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b);
                const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(b + static_cast<uintptr_t>(dos->e_lfanew));
                sig = host::FindPattern(b, nt->OptionalHeader.SizeOfImage, "8B4424046A016A0050B9????????E8????????F6D81BC040C3", 0, 0);
            }
        }
        if (sig == 0)
            return -1;
        const uintptr_t obj = host::SafeRead<uint32_t>(sig + 10, 0u);
        if (obj == 0)
            return -1;
        return host::SafeRead<uint8_t>(obj + 0xB4, static_cast<uint8_t>(0)) == 1 ? 1 : 0;
    }
    // Current weather id (0 clear .. 19 darkness), -1 if unknown: the 16-bit value whose address follows
    // "66A1" (mov ax, [addr]) in this code (the same place XIUI's clock reads it).
    auto CurrentWeather(void) -> int
    {
        static uintptr_t addr = 0;
        static bool scanned   = false;
        if (!scanned)
        {
            scanned = true;
            if (const HMODULE m = ::GetModuleHandleA("FFXiMain.dll"); m != nullptr)
            {
                const auto b    = reinterpret_cast<uintptr_t>(m);
                const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b);
                const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(b + static_cast<uintptr_t>(dos->e_lfanew));
                if (const uintptr_t sig = host::FindPattern(b, nt->OptionalHeader.SizeOfImage, "66A1????????663D????72", 2, 0); sig != 0)
                    addr = host::SafeRead<uint32_t>(sig, 0u);
            }
        }
        if (addr == 0)
            return -1;
        const int w = host::SafeRead<uint8_t>(addr, static_cast<uint8_t>(0xFF));
        return w >= 0 && w < 20 ? w : -1;
    }
    auto TopMenuName(void) -> std::string
    {
        static uintptr_t base = 0;
        static bool scanned   = false;
        if (!scanned)
        {
            scanned = true;
            if (const HMODULE m = ::GetModuleHandleA("FFXiMain.dll"); m != nullptr)
            {
                const auto b    = reinterpret_cast<uintptr_t>(m);
                const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b);
                const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(b + static_cast<uintptr_t>(dos->e_lfanew));
                base = host::FindPattern(b, nt->OptionalHeader.SizeOfImage, "8B480C85C974??8B510885D274??3B05", 16, 0);
                g_menuBase = base;
            }
        }
        if (base == 0)
            return {};
        const uintptr_t header = TopMenuHeaderAt(base);
        if (header == 0)
            return {};
        char name[17]{};
        for (int i = 0; i < 16; ++i)
            name[i] = static_cast<char>(host::SafeRead<uint8_t>(header + 0x46 + static_cast<uintptr_t>(i), static_cast<uint8_t>(0)));
        std::string out(name);
        while (!out.empty() && (out.back() == ' '))
            out.pop_back();
        return out;
    }

    auto UiManager(void) -> uintptr_t;

    // Zone map primitives start with "map". The full region / conquest / besieged frame is cnqframe.
    auto IsMapMenu(const char* name) -> bool
    {
        if (name == nullptr)
            return false;
        if (std::strncmp(name, "menu    map", 11) == 0)
            return true;
        return std::strncmp(name, "menu    cnqframe", 15) == 0;
    }

    auto MapOnScreen(void) -> bool
    {
        const uintptr_t mgr = UiManager();
        if (mgr == 0)
            return IsMapMenu(TopMenuName().c_str());
        uintptr_t node = host::SafeRead<uint32_t>(mgr, 0u);
        for (int guard = 0; node != 0 && guard < 512; ++guard, node = host::SafeRead<uint32_t>(node, 0u))
        {
            if (host::SafeRead<uint8_t>(node + 0x14, 1) != 0)
                continue;
            const uintptr_t win = host::SafeRead<uint32_t>(node + 0x10, 0u);
            if (win == 0 || host::SafeRead<uint8_t>(win + 0x70, 1) != 0)
                continue;
            if (host::SafeRead<uint8_t>(win + 0x69, 0) == 0 && host::SafeRead<uint8_t>(win + 0x6A, 0) == 0)
                continue;
            const uintptr_t hdr = host::SafeRead<uint32_t>(win + 4, 0u);
            const uintptr_t own = host::SafeRead<uint32_t>(win + 0xC, 0u);
            if (hdr == 0 || own == 0 || host::SafeRead<uint32_t>(own + 8, 0u) != win)
                continue;
            char name[17]{};
            for (int i = 0; i < 16; ++i)
                name[i] = static_cast<char>(host::SafeRead<uint8_t>(hdr + 0x46 + static_cast<uintptr_t>(i), 0));
            if (IsMapMenu(name))
                return true;
        }
        return IsMapMenu(TopMenuName().c_str());
    }

    // Always-present HUD. These stay "open" while we draw our own replacements, so they must not count as a
    // menu covering the player status icons. Popups (delivery box, macros, maps) are not in this list.
    auto PermanentHud(const char* name8) -> bool
    {
        static constexpr const char* kHud[] = {"buff    ", "logwindo", "inline  ", "compass ", "casttime", "targetwi", "party   ", "partywin",
            "gaugewin", "netstat ", "titlewin", "helpwind"};
        for (const char* s : kHud)
            if (std::strncmp(name8, s, 8) == 0)
                return true;
        return false;
    }
    auto UiManager(void) -> uintptr_t
    {
        static uintptr_t mgr = 0;
        static bool scanned  = false;
        if (!scanned)
        {
            scanned = true;
            if (const HMODULE m = ::GetModuleHandleA("FFXiMain.dll"); m != nullptr)
            {
                const auto b    = reinterpret_cast<uintptr_t>(m);
                const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b);
                const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(b + static_cast<uintptr_t>(dos->e_lfanew));
                // Same signature as the command-menu module: imm32 at +3 is the UI manager. *manager is the window
                // list; int16 width / height are at +0x80 / +0x82.
                if (const uintptr_t sig = host::FindPattern(b, nt->OptionalHeader.SizeOfImage,
                        "32DBB9????????E8????????85C08944240C74??8D44240CB9????????50E8????????8BF0", 0, 0);
                    sig != 0)
                    mgr = host::SafeRead<uint32_t>(sig + 3, 0u);
            }
        }
        return mgr;
    }
    auto GameUiCovers(float x, float y, float w, float h, float screenW, float screenH) -> bool
    {
        if (w <= 0.0f || h <= 0.0f || screenW < 32.0f || screenH < 32.0f)
            return false;
        const uintptr_t mgr = UiManager();
        if (mgr == 0)
        {
            const std::string name = TopMenuName();
            return !name.empty() && name != "menu    buff";
        }
        const float mw = static_cast<float>(host::SafeRead<int16_t>(mgr + 0x80, static_cast<int16_t>(0)));
        const float mh = static_cast<float>(host::SafeRead<int16_t>(mgr + 0x82, static_cast<int16_t>(0)));
        if (mw < 320.0f || mh < 240.0f)
        {
            const std::string name = TopMenuName();
            return !name.empty() && name != "menu    buff";
        }
        const float sx = screenW / mw, sy = screenH / mh;
        uintptr_t node = host::SafeRead<uint32_t>(mgr, 0u);
        for (int guard = 0; node != 0 && guard < 512; ++guard, node = host::SafeRead<uint32_t>(node, 0u))
        {
            if (host::SafeRead<uint8_t>(node + 0x14, 1) != 0)
                continue;
            const uintptr_t win = host::SafeRead<uint32_t>(node + 0x10, 0u);
            if (win == 0 || host::SafeRead<uint8_t>(win + 0x70, 1) != 0)
                continue;
            // Hidden windows (we force the native status icons to 0/0) are not on screen.
            if (host::SafeRead<uint8_t>(win + 0x69, 0) == 0 && host::SafeRead<uint8_t>(win + 0x6A, 0) == 0)
                continue;
            const uintptr_t hdr = host::SafeRead<uint32_t>(win + 4, 0u);
            const uintptr_t own = host::SafeRead<uint32_t>(win + 0xC, 0u);
            if (hdr == 0 || own == 0 || host::SafeRead<uint32_t>(own + 8, 0u) != win)
                continue;
            char name[17]{};
            for (int i = 0; i < 16; ++i)
                name[i] = static_cast<char>(host::SafeRead<uint8_t>(hdr + 0x46 + static_cast<uintptr_t>(i), 0));
            if (std::strncmp(name, "menu    ", 8) != 0 || PermanentHud(name + 8))
                continue;
            int left = host::SafeRead<int16_t>(win + 0x42, static_cast<int16_t>(0));
            int top  = host::SafeRead<int16_t>(win + 0x44, static_cast<int16_t>(0));
            int right  = host::SafeRead<int16_t>(win + 0x46, static_cast<int16_t>(0));
            int bottom = host::SafeRead<int16_t>(win + 0x48, static_cast<int16_t>(0));
            // A window whose stored rect is stale still draws from the position at +0x52 / +0x54.
            const int px = host::SafeRead<int16_t>(win + 0x52, static_cast<int16_t>(0));
            const int py = host::SafeRead<int16_t>(win + 0x54, static_cast<int16_t>(0));
            if ((px != left || py != top) && right > left && bottom > top)
            {
                const int rw = right - left, rh = bottom - top;
                left = px;
                top  = py;
                right  = px + rw;
                bottom = py + rh;
            }
            if (right <= left || bottom <= top || right - left >= 4096 || bottom - top >= 4096)
                continue;
            const float x1 = static_cast<float>(left) * sx, y1 = static_cast<float>(top) * sy;
            const float x2 = static_cast<float>(right) * sx, y2 = static_cast<float>(bottom) * sy;
            if (x1 < x + w && x2 > x && y1 < y + h && y2 > y)
                return true;
        }
        return false;
    }

    auto BuffName(Context& ctx, uint16_t id) -> std::string
    {
        const char* nm = ctx.core->GetResourceManager()->GetString("buffs.names", id);
        return nm != nullptr && nm[0] != '\0' ? std::string(nm) : "Status " + std::to_string(id);
    }
    auto StatusIcon(Context& ctx, uint16_t id) -> IDirect3DTexture8*
    {
        IStatusIcon* si = ctx.core->GetResourceManager()->GetStatusIconByIndex(id);
        if (si == nullptr || si->ImageSize == 0 || si->ImageSize > sizeof(si->Bitmap))
            return nullptr;
        return ctx.textures->Memory(0x10000u | id, si->Bitmap, si->ImageSize);
    }

    namespace
    {
        struct PendingRect
        {
            bool on{false};
            std::string section, prefix, alias;
            Rect rect{};
            host::Core* core{nullptr};
        };
        PendingRect gPendingRect;

        void FlushPendingRect(void)
        {
            if (!gPendingRect.on || gPendingRect.core == nullptr)
            {
                gPendingRect.on = false;
                return;
            }
            char buf[32]{};
            auto put = [&](const char* suffix, float v) {
                ::sprintf_s(buf, "%.3f", static_cast<double>(v));
                const std::string key = gPendingRect.prefix + suffix;
                ember::rail::WriteKey(gPendingRect.core, gPendingRect.alias.c_str(), gPendingRect.section.c_str(), key.c_str(), buf, false);
            };
            put("X", gPendingRect.rect.x);
            put("Y", gPendingRect.rect.y);
            put("W", gPendingRect.rect.w);
            put("H", gPendingRect.rect.h);
            ember::rail::FlushIni(gPendingRect.core);
            gPendingRect.on = false;
        }
    }

    void EndPanel(Panel& p, Rect* user, bool docked, Context& ctx, const char* section, const char* prefix)
    {
        if (prefix == nullptr || prefix[0] == '\0')
            prefix = "win";
        const bool down = p.gui != nullptr && p.gui->GetIO().MouseDown[0];
        bool changed    = false;
        if (p.open && user != nullptr && !docked)
            changed = ui::ReadBack(p.gui, *user, p.movable, p.resizable);
        if (changed)
        {
            // A drag queues the rect and writes it once the button is up. A change with the
            // mouse up, and no drag in progress, still uses the debounced full save.
            const bool mine   = gPendingRect.on && section != nullptr && gPendingRect.section == section && gPendingRect.prefix == prefix;
            const bool canKey = section != nullptr && section[0] != '\0' && ctx.core != nullptr && user != nullptr;
            if (canKey && (down || mine) && (!gPendingRect.on || mine))
            {
                gPendingRect.on      = true;
                gPendingRect.section = section;
                gPendingRect.prefix  = prefix;
                gPendingRect.alias   = ctx.alias;
                gPendingRect.rect    = *user;
                gPendingRect.core    = ctx.core;
            }
            else
                ctx.MarkDirty();
        }
        // Only this panel flushes its own drag, so an earlier EndPanel cannot write a stale rect.
        if (!down && gPendingRect.on && section != nullptr && gPendingRect.section == section && gPendingRect.prefix == prefix)
            FlushPendingRect();
        p.gui->Dummy(ImVec2(0, 0)); // ImGui 1.92: an item must follow any SetCursorScreenPos before End
        ember::style::PopBase(p.gui, p.baseFont); // the push happened inside the window
        p.baseFont = false;
        p.gui->End();
        p.gui->PopStyleVar(p.vars);
        p.gui->PopStyleColor(p.colors);
    }

    auto DockCommand(Context& ctx, const char* name, const std::vector<std::string>& args, bool& show, bool& docked, bool& locked) -> bool
    {
        const std::string sub = args.empty() ? std::string("toggle") : ui::Lower(args[0]);
        const std::string n(name);
        if (sub == "toggle" || sub == "show" || sub == "hide" || sub == "on" || sub == "off")
        {
            show = (sub == "toggle") ? !show : (sub == "show" || sub == "on");
            ctx.Print(n + (show ? " shown." : " hidden."));
        }
        else if (sub == "dock")
        {
            docked = true;
            ctx.Print(n + " docked into the UI mask.");
        }
        else if (sub == "undock" || sub == "free")
        {
            docked = false;
            ctx.Print(n + " undocked: drag/resize it, then /fpui " + n + " lock.");
        }
        else if (sub == "lock" || sub == "unlock")
        {
            locked = (sub == "lock");
            ctx.Print(n + (locked ? " locked." : " unlocked."));
        }
        else
        {
            return false;
        }
        ctx.MarkDirty();
        return true;
    }

    void DockSettings(cfg::Grid& g, Context& ctx, bool& show, bool& docked, bool& locked)
    {
        bool ch = g.Toggle("Enabled", "Show this panel.", show);
        ch |= g.Toggle("Docked", "Positioned and sized by the UI layout. Off: drag and resize freely (saved).", docked);
        if (!docked)
            ch |= g.Toggle("Locked", "Stop the panel being moved or resized.", locked);
        if (ch)
            ctx.MarkDirty();
    }

    void LoadDock(host::Config* cfg, const char* alias, const char* sec, bool& show, bool& docked, bool& locked, Rect& user)
    {
        show   = cfg->GetBool(alias, sec, "show", show);
        docked = cfg->GetBool(alias, sec, "docked", docked);
        locked = cfg->GetBool(alias, sec, "locked", locked);
        ui::LoadRect(cfg, alias, sec, "win", user);
    }
    void SaveDock(host::Config* cfg, const char* alias, const char* sec, bool show, bool docked, bool locked, const Rect& user)
    {
        ui::SetB(cfg, alias, sec, "show", show);
        ui::SetB(cfg, alias, sec, "docked", docked);
        ui::SetB(cfg, alias, sec, "locked", locked);
        ui::SaveRect(cfg, alias, sec, "win", user);
    }
} // namespace farplaneui::mod
