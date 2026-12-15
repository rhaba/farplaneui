// usability/src/ember_alerts.h
// Item 6: readable alert banners. One banner at a time (top centre or screen centre), Cinzel title + Inter detail,
// size and colour by priority, a queue, optional sound, per-category toggles, a minimum time on screen.
// Mockups: usability/mockups/alerts.png, alerts_ingame.png.  Generator: usability/tools/gen_alerts.py
//
// Event sources (the plugin calls the On* helpers; every source is VERIFY in USABILITY.md section 6.4):
//   Ko      party / alliance member HP hits 0           (IParty::GetMemberHP / status, or packet 0x0DD)
//   Debuff  a listed status lands on YOU                (IPlayer::GetStatusIcons diff, or packet 0x063 / 0x076)
//   Loot    Rare or Ex item enters the treasure pool    (packet 0x0D2 + IItem::Flags 0x8000 / 0x4000)
//   Tell    incoming tell                               (packet 0x017, chat mode 3 / text_in mode 12)
//   Craft   Craft All finished / stopped                (ember_craft Crafter state change)
//   Update  a newer FarplaneUI is out, once per version (mod_update.cpp, via host::AlertUpdate)
#pragma once

#include "ember_usab_common.h"

#include <deque>

namespace farplaneui::ember::usab::alerts {

enum class Cat { Ko = 0, Debuff, Loot, Tell, Craft, Update, Count_ };
enum class Pos { Top, Centre };

// WAV in sounds/usability/ (deployed to <install>\resources\farplaneui\sounds\usability\).
// Categories with a distinct cue use that file; Ko / Debuff use the matching priority sting.
inline const char* SoundFile(Cat c) {
    switch (c) {
    case Cat::Ko:     return "alert_critical.wav";
    case Cat::Debuff: return "alert_high.wav";
    case Cat::Loot:   return "alert_loot.wav";
    case Cat::Tell:   return "alert_tell.wav";
    case Cat::Craft:  return "alert_craft.wav";
    default:          return "alert_normal.wav";
    }
}

struct CatCfg {
    bool  on = true, sound = false;
    Prio  prio = Prio::Normal;
    float duration = 3.f;            // seconds on screen (at least Settings::minShow)
};
struct Settings {
    bool   enabled = true;
    Pos    pos = Pos::Top;           // default: top centre (horizontally centred at topY)
    float  topY = 96.f;              // logical px from the top (Pos::Top); edit mode can move it (layout id "alerts")
    float  centreY = 0.30f;          // fraction of screen height (Pos::Centre)
    float  minShow = 2.5f;           // a banner never leaves before this, even when replaced
    float  mergeWindow = 2.f;        // same key again within this -> "x2" instead of a new banner
    int    maxQueue = 6;
    bool   queuePills = true;        // show up to 2 queued items under the banner
    bool   escDismiss = false;       // put banners on the Esc stack (item 8)
    CatCfg cat[(int)Cat::Count_] = {
        { true, true,  Prio::Critical, 6.f },   // Ko
        { true, true,  Prio::High,     4.f },   // Debuff
        { true, false, Prio::High,     4.f },   // Loot
        { true, true,  Prio::Normal,   3.f },   // Tell
        { true, false, Prio::Normal,   3.f },   // Craft
        { true, false, Prio::Normal,   8.f },   // Update
    };
};

struct Alert {
    Cat         cat = Cat::Tell;
    Prio        prio = Prio::Normal;
    std::string title, sub, key;
    float       duration = 3.f, remaining = 3.f, shown = 0.f;   // seconds
    int         count = 1;
    double      created = 0.0;
};

class Center {
public:
    Settings settings;
    float anchorY = -1.f;                         // logical y from the "alerts" layout row; < 0 uses settings.topY. Not saved.
    std::function<void(Cat)> playSound;           // plugin: PlaySoundA(SoundPath(c), SND_ASYNC | SND_NODEFAULT)

    void Push(Cat c, const std::string& title, const std::string& sub, const std::string& key = std::string(), double now = -1.0);
    // Typed helpers so the call sites stay one line and the wording stays consistent.
    void OnPartyKo(const std::string& name)                               { Push(Cat::Ko, Upper(name) + " IS DOWN", "KO  .  Raise or Arise needed", "ko:" + name); }
    void OnDebuffSelf(const std::string& status, const std::string& cure) { Push(Cat::Debuff, Upper(status), cure.empty() ? "On you" : "On you  .  " + cure, "debuff:" + status); }
    void OnRareLoot(const std::string& item, bool ex, int poolSeconds);
    void OnTell(const std::string& from, const std::string& text)         { Push(Cat::Tell, "TELL  .  " + Upper(from), text, "tell:" + from + ":" + text); }
    void OnCraftDone(int made, const std::string& why)                    { Push(Cat::Craft, "CRAFT ALL FINISHED", std::to_string(made) + " made  .  " + why, "craft"); }
    void OnUpdate(const std::string& latest, const std::string& have)     { Push(Cat::Update, "FARPLANEUI " + latest + " IS OUT", "You have " + have + "  .  /fpui update to download", "update:" + latest); }

    void Update(const Input& in);
    void Draw(Pen* dl, const Input& in);
    bool Showing() const { return cur_.has; }
    bool WantsMouse(const Input& in) const;       // only the close area takes the mouse (banners are click-through)
    bool Dismiss();                               // close the current banner (click, Esc when escDismiss)
    void Clear() { q_.clear(); cur_.has = false; }

    // /fpui alerts [on|off|test [cat]|clear|pos top|centre|sound on|off|min <s>|<cat> on|off|<cat> sound on|off|list]
    std::string Command(const std::string& args, double now, bool* changed = nullptr);
    void Preview(Cat c);                          // one sample banner, even when that category is off
    void Save(const Setter& set) const;           // alerts.enabled, alerts.pos, alerts.minShow, alerts.<cat>, alerts.<cat>.sound ...
    void Load(const Getter& get);

    static const char* CatName(Cat c);            // "ko", "debuff", "loot", "tell", "craft", "update"
    static bool ParseCat(const std::string& s, Cat& out);

private:
    struct Cur { bool has = false; Alert a; float in = 0.f, out = -1.f; } cur_;   // in: 0..1 slide; out >= 0 fading
    std::deque<Alert> q_;
    ImVec2 a_{0, 0}, b_{0, 0}, closeA_{0, 0}, closeB_{0, 0};
    bool   hover_ = false;
    double now_ = 0.0;
    static std::string Upper(std::string s);
    void   Promote();
};

} // namespace farplaneui::ember::usab::alerts
