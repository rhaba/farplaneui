// usability/src/ember_help.h
// Item 7: first-run tour (5 steps, skippable, callouts pointing at the rail / dock / alert zone) and the
// /fpui help cheat-sheet overlay. Mockups: usability/mockups/tour_help.png, tour_ingame.png, help_overlay_ingame.png
// The command table below is the ONE list: the overlay, `/fpui help <topic>` in chat and the parser usage lines
// all read it, so the sheet cannot drift from the real commands.
#pragma once

#include "ember_usab_common.h"

namespace farplaneui::ember::usab::help {

struct Cmd { const char* section; const char* cmd; const char* desc; };
const std::vector<Cmd>& Commands();
std::vector<std::string> ChatHelp(const std::string& topic);   // lines for the chat log; topic "" = section list

// A tour step points at a target rect supplied at runtime (the rail strip, the dock party module, the alert zone).
struct Step {
    const char* title; const char* body;
    enum class Anchor { None, Right, Above, Below } anchor = Anchor::None;   // where the card sits relative to the target
    std::function<bool(ImVec2& a, ImVec2& b)> target;                       // false = target hidden -> step skipped
};

class Tour {
public:
    std::vector<Step> steps;          // filled by the facade (ember_usability.cpp) with the 5 default steps
    bool done = false;                // persisted per character: tour_done
    bool Active() const { return on_; }
    void Start() { on_ = true; i_ = 0; SkipHidden(+1); }
    void Skip()  { on_ = false; done = true; }
    void Next()  { if (++i_ >= (int)steps.size()) Skip(); else SkipHidden(+1); }
    void Back()  { if (i_ > 0) { --i_; SkipHidden(-1); } }
    bool OnEsc() { if (!on_) return false; Skip(); return true; }
    void Update(const Input& in);     // keys: Right/Enter next, Left back (only when chat is closed)
    void Draw(Pen* dl, const Input& in);
    bool WantsMouse(const Input& in) const;
private:
    bool on_ = false; int i_ = 0; float t_ = 0.f;
    ImVec2 card_a_{0, 0}, card_b_{0, 0};
    struct Btn { ImVec2 a, b; int id; }; std::vector<Btn> btns_;
    void SkipHidden(int dir);
};

class Overlay {
public:
    bool Active() const { return on_; }
    void Toggle() { on_ = !on_; t_ = 0.f; }
    void Close() { on_ = false; }
    bool OnEsc() { if (!on_) return false; on_ = false; return true; }
    void Draw(Pen* dl, const Input& in);
    bool WantsMouse(const Input&) const { return on_; }   // modal while open (click outside closes)
private:
    bool on_ = false; float t_ = 0.f; ImVec2 a_{0, 0}, b_{0, 0};
};

// /fpui help [topic|close]   /fpui tour [restart|skip|next|back]
std::vector<std::string> CommandHelp(Overlay& ov, const std::string& args);
std::string CommandTour(Tour& t, const std::string& args);

} // namespace farplaneui::ember::usab::help
