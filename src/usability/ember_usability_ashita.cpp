// usability/src/ember_usability_ashita.cpp
// Ashita v4 glue for the usability pack. Compiled only with EMBER_USABILITY_ASHITA defined, so the pack
// itself stays SDK-free. Everything marked VERIFY is the best reading of the SDK headers, not yet run in game.
//
// The plugin calls:
//   usab_ashita::Install(core, &usability)       in Initialize, after rail panels + Usability::Init
//   usab_ashita::Frame(core, in, ctx)            once per frame BEFORE usability.Update (fills in.chatOpen, keys, login/job/party/debuff)
//   usab_ashita::OnIncomingPacket(id, data, size) from HandleIncomingPacket (does not block anything)
//   usab_ashita::Uninstall(core)                  in Release (also calls usability.OnUnload)
#ifdef EMBER_USABILITY_ASHITA

#include "ember_usability.h"
#include "tellpacket.hpp"

#include <Ashita.h>
#include <atomic>
#include <mmsystem.h>                 // PlaySoundA; link winmm.lib
#pragma comment(lib, "winmm.lib")

namespace farplaneui::ember::usab::usab_ashita {

namespace {
Usability*        g_u = nullptr;
IAshitaCore*      g_core = nullptr;
std::atomic<int>  g_escPending{0};    // keyboard hook -> frame (VERIFY which thread the hook runs on; the atomic makes either safe)
std::atomic<bool> g_blockEscUp{false};
std::atomic<bool> g_wantsEsc{false};  // published by Frame(), read by the hook
std::atomic<bool> g_chatOpen{false};
std::atomic<int>  g_keys{0};          // bit 0 L, 1 R, 2 U, 3 D, 4 Enter (edge, consumed by Frame)

session::CharKey  g_char;
bool              g_loggedIn = false;
uint8_t           g_lastJob = 0;
bool              g_wasDown[6] = {};
int16_t           g_lastIcons[32];
std::string       g_soundDir;         // <install>\resources\farplaneui\sounds\usability\  (VERIFY)

// Debuffs worth a banner (status id -> cure hint). Ids are the standard status ids; names come from the resource table.
struct Watch { int16_t id; const char* cure; };
const Watch kWatch[] = {
    { 2, "Wake: damage or Cure" }, { 3, "Poisona or Antidote" }, { 4, "Paralyna or Remedy" }, { 5, "Blindna or Eye Drops" },
    { 6, "Silena or Echo Drops" }, { 7, "Stona" }, { 10, "Wait it out" }, { 14, "Charm: Sleep or Bind" },
    { 15, "Holy Water or Cursna" }, { 16, "Wait it out" }, { 28, "Wait it out" }, { 31, "Viruna or Remedy" },
};

// Window-message hook. Return TRUE = swallow the key (the game never sees it).
// FFXI's Esc only clears or closes open game menus; it never opens one. We swallow Esc only while
// one of our layers is open (and chat is closed). Otherwise it passes through untouched. When both
// a FarplaneUI layer and a game menu are open, ours close first (one layer per press).
BOOL __stdcall KeyboardCb(WPARAM w, LPARAM l, bool /*blocked*/) {
    const bool up = (l & 0x80000000) != 0;
    if (g_chatOpen.load()) return FALSE;            // typing: never steal keys
    if (w == VK_ESCAPE) {
        if (!up && g_wantsEsc.load()) { g_escPending.fetch_add(1); g_blockEscUp = true; return TRUE; }
        if (up && g_blockEscUp.exchange(false)) return TRUE;   // swallow the matching key-up too
        return FALSE;                               // none of ours is open: the game keeps Esc
    }
    // Arrow / Enter edges only matter while edit mode or the tour is up; the game keeps them otherwise.
    if (!up && g_u && (g_u->editor.Active() || g_u->tour.Active())) {
        int bit = -1;
        switch (w) { case VK_LEFT: bit = 0; break; case VK_RIGHT: bit = 1; break; case VK_UP: bit = 2; break; case VK_DOWN: bit = 3; break; case VK_RETURN: bit = 4; break; default: break; }
        if (bit >= 0) { g_keys.fetch_or(1 << bit); return TRUE; }
    }
    return FALSE;
}

} // namespace

void Install(IAshitaCore* core, Usability* u) {
    g_core = core; g_u = u;
    std::string base = core->GetInstallPath();
    if (!base.empty() && base.back() != '\\') base += '\\';
    u->memory.baseDir = base + "config\\farplaneui\\";        // VERIFY: matches where the plugin keeps theme_ember_dock.ini
    g_soundDir = base + "resources\\farplaneui\\sounds\\usability\\";
    u->alerts.playSound = [](alerts::Cat c) {
        const std::string wav = g_soundDir + alerts::SoundFile(c);   // missing file = silent (SND_NODEFAULT)
        ::PlaySoundA(wav.c_str(), nullptr, SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
    };
    // Keyboard hook only. nullptr device-data / state callbacks: we do not filter DirectInput Esc.
    auto* input = core->GetInputManager();
    auto* keys = input != nullptr ? input->GetKeyboard() : nullptr;
    if (keys != nullptr)
        keys->AddCallback("farplaneui_usab", nullptr, nullptr, KeyboardCb);
    for (auto& x : g_lastIcons) x = -1;
}

void Uninstall(IAshitaCore* core) {
    if (g_u) g_u->OnUnload();
    if (core != nullptr && core->GetInputManager() != nullptr && core->GetInputManager()->GetKeyboard() != nullptr)
        core->GetInputManager()->GetKeyboard()->RemoveCallback("farplaneui_usab");
    g_u = nullptr; g_core = nullptr;
    g_loggedIn = false;
    g_lastJob = 0;
    g_char = {};
    for (auto& d : g_wasDown) d = false;
    for (auto& x : g_lastIcons) x = -1;
}

// Fills the platform half of Input and drives the event helpers. Call before usability.Update(in).
void Frame(IAshitaCore* core, Input& in, profiles::Context& ctx) {
    if (!g_u || !core) return;
    auto* chat = core->GetChatManager();
    in.chatOpen = chat && chat->IsInputOpen() != 0;            // VERIFY: true only while the input line is open
    g_chatOpen = in.chatOpen;
    const int k = g_keys.exchange(0);
    in.keyLeft = k & 1; in.keyRight = k & 2; in.keyUp = k & 4; in.keyDown = k & 8; in.keyEnter = k & 16;
    for (int n = g_escPending.exchange(0); n > 0; --n) g_u->OnEscKey();

    auto* mm = core->GetMemoryManager();
    auto* party = mm != nullptr ? mm->GetParty() : nullptr;
    auto* player = mm != nullptr ? mm->GetPlayer() : nullptr;
    auto* res = core->GetResourceManager();
    if (party == nullptr || player == nullptr || res == nullptr) { g_wantsEsc = g_u->WantsEsc(); return; }

    // Login: the name / server id become valid a few frames after 0x00A. VERIFY GetLoginStatus value for "in game" (2).
    if (!g_loggedIn && player->GetLoginStatus() == 2) {
        session::CharKey c{ party->GetMemberName(0) ? party->GetMemberName(0) : "", party->GetMemberServerId(0) };
        if (c.Valid()) { g_char = c; g_loggedIn = true; g_u->OnLogin(c, in.now); }
    }

    // Context for /fpui layout shorthands and auto rules.
    const uint8_t job = player->GetMainJob();
    const char* jn = res->GetString("jobs.names_abbr", job);      // VERIFY table name
    ctx.job = jn ? jn : "";
    ctx.zoneId = party->GetMemberZone(0);
    const char* zn = res->GetString("zones.names", ctx.zoneId);
    ctx.zoneName = zn ? zn : "";
    ctx.inMogHouse = ctx.zoneName.find("Mog House") != std::string::npos || ctx.zoneName.find("Residential") != std::string::npos;  // VERIFY: a real flag
    if (g_loggedIn && job != 0 && job != g_lastJob) { if (g_lastJob != 0) g_u->OnJobChange(ctx); g_lastJob = job; }

    // Party KO (edge: alive -> 0 HP while active and in our zone).
    for (uint32_t i = 1; i < 6; ++i) {
        const bool active = party->GetMemberIsActive(i) != 0 && party->GetMemberZone(i) == ctx.zoneId;
        const bool down = active && party->GetMemberHP(i) == 0;
        if (down && !g_wasDown[i]) { const char* nm = party->GetMemberName(i); g_u->alerts.OnPartyKo(nm ? nm : "Party member"); }
        g_wasDown[i] = down;
    }

    // Debuffs on you (icon newly present).
    if (const int16_t* icons = player->GetStatusIcons()) {
        for (int s = 0; s < 32; ++s) {
            const int16_t id = icons[s];
            if (id <= 0 || id == 255) continue;
            bool had = false; for (auto x : g_lastIcons) if (x == id) { had = true; break; }
            if (had) continue;
            for (const auto& w : kWatch) if (w.id == id) {
                const char* nm = res->GetString("buffs.names", (uint32_t)id);   // VERIFY table name
                g_u->alerts.OnDebuffSelf(nm ? nm : "Debuff", w.cure);
            }
        }
        for (int s = 0; s < 32; ++s) g_lastIcons[s] = icons[s];
    }
    g_wantsEsc = g_u->WantsEsc();
}

// Packets (never blocked here).
void OnIncomingPacket(uint16_t id, const uint8_t* data, uint32_t size, double now, profiles::Context& ctx) {
    if (!g_u || data == nullptr) return;
    switch (id) {
    case 0x00A: g_u->OnZoneIn(now, ctx); break;                        // zone in (also first login)
    case 0x00B: g_u->OnZoneOut(now); break;   // zone out / logout
    case 0x017: {                                                      // chat; layout in tellpacket.hpp
        std::string name, text;
        if (farplaneui::tellpacket::Parse(data, size, name, text)) g_u->alerts.OnTell(name, text);
        break;
    }
    case 0x0D2: {                                                      // treasure pool add. VERIFY: item id @0x10, pool slot @0x14
        if (size < 0x16 || g_core == nullptr || g_core->GetResourceManager() == nullptr) break;
        const uint16_t item = *reinterpret_cast<const uint16_t*>(data + 0x10);
        auto* ri = g_core->GetResourceManager()->GetItemById(item);    // VERIFY flags: Rare 0x8000, Ex 0x4000
        if (ri && (ri->Flags & 0x8000)) g_u->alerts.OnRareLoot(ri->Name[0] ? ri->Name[0] : "Rare item", (ri->Flags & 0x4000) != 0, 300);
        break;
    }
    default: break;
    }
}

} // namespace farplaneui::ember::usab::usab_ashita

#endif // EMBER_USABILITY_ASHITA
