// src/ember_fonts.cpp
// Ember font loader + diagnostics for an Ashita v4 plugin (ImGui 1.92 dynamic fonts).
// Pair with ember_style.h. Uses ONLY IGuiManager + ImFont/ImFontAtlas data members, so it links
// even when ImDrawList member functions are not available (they are not exported by Ashita.dll).
// See FONT_FIX.md.

#include "ember_style.h"

#include <Windows.h>

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>

namespace farplaneui::ember::style {
namespace { Fonts gFonts; }

// ============================================================================
// Fonts
// ============================================================================
namespace {

IGuiManager* gGui = nullptr;
bool         gTestOpen = false;

ImFont*& Slot(Fonts& f, EmberFont r) {
    switch (r) {
        case EmberFont::Header:       return f.display;
        case EmberFont::Section:      return f.section;
        case EmberFont::Body:         return f.body;
        case EmberFont::BodyBold:     return f.bodyB;
        case EmberFont::BodyRegular:  return f.bodyReg;
        case EmberFont::Number:       return f.num;
        case EmberFont::NumberBold:   return f.numB;
        case EmberFont::NumberMedium: return f.numMd;
        default:                      return f.body;
    }
}
const char* RoleName(EmberFont r) {
    switch (r) {
        case EmberFont::Header:       return "Header";
        case EmberFont::Section:      return "Section";
        case EmberFont::Body:         return "Body";
        case EmberFont::BodyBold:     return "BodyBold";
        case EmberFont::BodyRegular:  return "BodyRegular";
        case EmberFont::Number:       return "Number";
        case EmberFont::NumberBold:   return "NumberBold";
        case EmberFont::NumberMedium: return "NumberMedium";
        default:                      return "?";
    }
}
const char* RoleFile(EmberFont r) {
    switch (r) {
        case EmberFont::Header:       return font::display;
        case EmberFont::Section:      return font::section;
        case EmberFont::Body:         return font::body;
        case EmberFont::BodyBold:     return font::bodyB;
        case EmberFont::BodyRegular:  return font::bodyReg;
        case EmberFont::Number:       return font::num;
        case EmberFont::NumberBold:   return font::numB;
        case EmberFont::NumberMedium: return font::numMd;
        default:                      return font::body;
    }
}

bool FileExists(const std::string& p) {
    const DWORD a = ::GetFileAttributesA(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::string JoinDir(const std::string& a, const std::string& b) {
    std::string s = a;
    for (char& c : s) if (c == '/') c = '\\';
    if (!s.empty() && s.back() != '\\') s.push_back('\\');
    s += b;
    if (!s.empty() && s.back() != '\\') s.push_back('\\');
    return s;
}

struct Logger {
    LogFn  fn = nullptr;
    void*  user = nullptr;
    FILE*  file = nullptr;
    void operator()(const char* fmt, ...) const {
        char buf[600];
        va_list ap; va_start(ap, fmt);
        std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        std::string line = std::string("[fonts] ") + buf;
        ::OutputDebugStringA((line + "\n").c_str());
        if (fn)   fn(user, line.c_str());
        if (file) { std::fputs(line.c_str(), file); std::fputc('\n', file); std::fflush(file); }
    }
};

const char* BaseName(ImFont* f) {
    return (f && f->Sources.Size > 0 && f->Sources[0]) ? f->Sources[0]->Name : "<none>";
}

} // namespace (fonts)

void SetGui(IGuiManager* gui) { gGui = gui; }
IGuiManager* Gui() { return gGui; }
bool& FontTestOpen() { return gTestOpen; }

namespace {
TextScaleFn gTextScale = nullptr;
}
void SetTextScaleFn(TextScaleFn fn) { gTextScale = fn; }
float TextScaleNow() {
    const float s = gTextScale != nullptr ? gTextScale() : 1.f;
    return s > 0.f ? s : 1.f;
}

ImFont* FontPtr(EmberFont role) { return Slot(gFonts, role); }

ImFont* FontByFile(const char* file) {
    if (!file || !file[0]) return nullptr;
    for (const auto& e : gFonts.entries) {
        if (!e.font || !e.loaded) continue;
        if (_stricmp(e.file.c_str(), file) == 0) return e.font;
    }
    return nullptr;
}

ScopedFont::ScopedFont(IGuiManager* gui, EmberFont role, float px) {
    ImFont* f = FontPtr(role);
    if (px > 0.f)
        px *= TextScaleNow();
    if (gui && f) { gui->PushFont(f, px); gui_ = gui; }   // px <= 0 keeps current size
}
ScopedFont::~ScopedFont() { if (gui_) gui_->PopFont(); }

bool PushBase(IGuiManager* gui, float scale) {
    ImFont* f = FontPtr(EmberFont::Body);
    if (!gui || !f) return false;
    gui->PushFont(f, font::bodyPx * (scale > 0.f ? scale : 1.f) * TextScaleNow());
    return true;
}
void PopBase(IGuiManager* gui, bool pushed) { if (gui && pushed) gui->PopFont(); }

ImVec2 MeasureText(ImFont* font, float px, const char* text, const char* textEnd) {
    if (!text) return ImVec2(0.f, 0.f);
    if (px > 0.f)
        px *= TextScaleNow();
#if defined(FP_TEXTSIZE_VIA_MEMBER)
    // Only if your tree really links ImFont::CalcTextSizeA (vendored imgui_draw.cpp of the SAME commit).
    return font ? font->CalcTextSizeA(px, FLT_MAX, 0.f, text, textEnd) : ImVec2(0.f, 0.f);
#else
    if (!gGui) return ImVec2(0.f, 0.f);
    gGui->PushFont(font, px);                 // font == nullptr -> current font at px
    const ImVec2 sz = gGui->CalcTextSize(text, textEnd, false, -1.f);
    gGui->PopFont();
    return sz;
#endif
}

Fonts& GetFonts() { return gFonts; }

bool LoadFonts(IGuiManager* gui, const FontLoadOptions& opt) {
    gGui = gui;

    Logger log;
    log.fn = opt.log; log.user = opt.logUser;
    std::string logPath;
    if (opt.installPath && opt.installPath[0]) {
        logPath = JoinDir(opt.installPath, "logs");
        ::CreateDirectoryA(logPath.c_str(), nullptr);      // no-op if it exists
        logPath += "farplaneui_fonts.log";
        ::fopen_s(&log.file, logPath.c_str(), "w");
    }
    struct Closer { FILE* f; ~Closer() { if (f) std::fclose(f); } } closer{log.file};

    if (!gui) { log("FAIL: IGuiManager is null (core->GetGuiManager()). Call LoadFonts from Direct3DInitialize, not from Initialize."); return false; }
    if (gFonts.loaded && !opt.force) { log("already loaded (%u faces) - skipping", static_cast<unsigned>(gFonts.entries.size())); return true; }

    ImGuiIO& io = gui->GetIO();
    log("IGuiManager ok. io.Fonts=%p  atlas fonts=%d  TexIsBuilt=%d  io.FontDefault=%p (%s)",
        (void*)io.Fonts, io.Fonts ? io.Fonts->Fonts.Size : -1, io.Fonts ? (int)io.Fonts->TexIsBuilt : -1,
        (void*)io.FontDefault, BaseName(io.FontDefault));

    // Candidate directories, most specific first.
    std::vector<std::string> dirs;
    if (opt.resourceDir && opt.resourceDir[0]) {
        dirs.push_back(JoinDir(opt.resourceDir, "ember_dock\\fonts"));
        dirs.push_back(JoinDir(opt.resourceDir, "fonts"));
    }
    if (opt.installPath && opt.installPath[0]) {
        dirs.push_back(JoinDir(opt.installPath, "resources\\farplaneui\\ember_dock\\fonts"));
        dirs.push_back(JoinDir(opt.installPath, "resources\\farplaneui\\fonts"));
    }
    for (const auto& d : dirs) log("search dir: %s", d.c_str());
    if (dirs.empty()) log("WARN: no resourceDir/installPath given - nothing to search");

    gFonts = Fonts{};
    gFonts.logFile = logPath;

    for (int i = 0; i < int(EmberFont::Count_); ++i) {
        const EmberFont role = static_cast<EmberFont>(i);
        FontLoadEntry e;
        e.role = role;
        e.file = RoleFile(role);

        for (const auto& d : dirs) {
            const std::string p = d + e.file;
            if (FileExists(p)) { e.path = p; e.found = true; break; }
        }
        if (!e.found) {
            e.note = "file not found in any search dir";
            log("FAIL %-12s %-22s %s", RoleName(role), e.file.c_str(), e.note.c_str());
            gFonts.entries.push_back(e);
            continue;
        }

        // nullptr config: ImFontConfig's ctor is a non-exported member, and 1.92 needs no
        // oversample / glyph-range setup (dynamic baking, all glyphs available).
        ImFont* f = gui->AddFontFromFileTTF(e.path.c_str(), font::baseLoadPx, nullptr);
        e.font = f;
        if (!f) {
            e.note = "AddFontFromFileTTF returned null (corrupt/unsupported TTF or read error)";
        } else {
            e.loaded = f->IsLoaded();
            e.inIoAtlas = (f->ContainerAtlas == io.Fonts);
            if (!e.loaded)    e.note = "ImFont has no atlas";
            else if (!e.inIoAtlas) e.note = "font belongs to a DIFFERENT atlas than gui->GetIO().Fonts";
        }
        log("%s %-12s %-22s %s%s%s", e.loaded && e.inIoAtlas ? "OK  " : "FAIL", RoleName(role), e.file.c_str(),
            e.path.c_str(), e.note.empty() ? "" : "  <- ", e.note.c_str());
        if (e.loaded && e.inIoAtlas) Slot(gFonts, role) = f;
        gFonts.entries.push_back(e);
    }
    gFonts.title = gFonts.display;

    gFonts.loaded = gFonts.body && gFonts.num && gFonts.display;
    for (const auto& e : gFonts.entries)
        if (e.role == EmberFont::Body && e.found) { gFonts.loadedFrom = e.path.substr(0, e.path.find_last_of('\\') + 1); }

    if (gFonts.loaded && opt.setDefault) {
        io.FontDefault = gFonts.body;
        gFonts.defaultSet = true;
        log("io.FontDefault -> Inter-Medium (%p). NOTE: affects every plugin/addon ImGui window.", (void*)gFonts.body);
    }
    log("RESULT: %s  (Header=%p Body=%p Number=%p)", gFonts.loaded ? "LOADED" : "NOT LOADED",
        (void*)gFonts.display, (void*)gFonts.body, (void*)gFonts.num);
    if (!gFonts.loaded)
        log("-> The UI keeps the stock font. Fix the file path(s) above, then /unload + /load FarplaneUI.");
    return gFonts.loaded;
}

// ---- diagnostics -------------------------------------------------------------------------------
void PrintFontReport(IGuiManager* gui, LogFn fn, void* user) {
    Logger log; log.fn = fn; log.user = user;
    const Fonts& F = gFonts;
    log("loaded=%d  defaultSet=%d  dir=%s", (int)F.loaded, (int)F.defaultSet, F.loadedFrom.empty() ? "(none)" : F.loadedFrom.c_str());
    for (const auto& e : F.entries)
        log("%s %-12s %-22s font=%p atlasOK=%d%s%s", (e.loaded && e.inIoAtlas) ? "OK  " : "FAIL", RoleName(e.role),
            e.file.c_str(), (void*)e.font, (int)e.inIoAtlas, e.note.empty() ? "" : "  ", e.note.c_str());
    if (gui) {
        ImGuiIO& io = gui->GetIO();
        ImFont* cur = gui->GetFont();
        log("live: io.FontDefault=%p (%s)  GetFont()=%p (%s)  size=%.1f  atlasFonts=%d TexIsBuilt=%d",
            (void*)io.FontDefault, BaseName(io.FontDefault), (void*)cur, BaseName(cur), gui->GetFontSize(),
            io.Fonts ? io.Fonts->Fonts.Size : -1, io.Fonts ? (int)io.Fonts->TexIsBuilt : -1);
        log("live: style.FontSizeBase=%.1f FontScaleMain=%.2f (keep FontScaleMain at 1.0)",
            gui->GetStyle().FontSizeBase, gui->GetStyle().FontScaleMain);
    }
    if (!F.logFile.empty()) log("load log file: %s", F.logFile.c_str());
}

void RenderFontTestWindow(IGuiManager* gui) {
    if (!gui || !gTestOpen) return;
    gui->SetNextWindowSize(ImVec2(560.f, 470.f), ImGuiCond_FirstUseEver);
    if (!gui->Begin("FarplaneUI fonts##fp_fonts_test", &gTestOpen, 0)) { gui->End(); return; }

    const ImVec4 ok(0.45f, 0.90f, 0.50f, 1.f), bad(1.f, 0.40f, 0.35f, 1.f), dim(0.65f, 0.65f, 0.70f, 1.f);
    const Fonts& F = gFonts;
    gui->TextColored(F.loaded ? ok : bad, "%s", F.loaded ? "Fonts loaded" : "Fonts NOT loaded - see /fpui fonts report and the log");
    gui->TextColored(dim, "Default font in this window (io.FontDefault %s):", F.defaultSet ? "= Inter" : "NOT set");
    gui->Text("The quick brown fox 0123456789  <- should be Inter if the default took");
    gui->Separator();

    gui->TextColored(dim, "Header  - Cinzel SemiBold");
    { ScopedFont f(gui, EmberFont::Header, font::titlePx);
      gui->TextUnformatted("FARPLANE UI  -  PARTY  -  QUESTS"); }
    gui->TextColored(dim, "Body  - Inter Medium / SemiBold / Regular");
    { ScopedFont f(gui, EmberFont::Body, 14.f);
      gui->TextUnformatted("Rykeo: Tuning in, give me 5. Cure III > Aspir. (chat/labels)"); }
    { ScopedFont f(gui, EmberFont::BodyBold, 14.f);
      gui->TextUnformatted("Inter SemiBold - emphasis, selected nav"); }
    { ScopedFont f(gui, EmberFont::BodyRegular, 14.f);
      gui->TextUnformatted("Inter Regular - descriptions, footer"); }
    gui->TextColored(dim, "Numbers  - Oxanium (tabular: the two rows below must be the same width)");
    { ScopedFont f(gui, EmberFont::Number, 16.f);
      gui->TextUnformatted("HP 522   MP 261   TP 1,000   XP 5,702/7,200   32,874 gil   12:34:56");
      gui->TextUnformatted("1111111111111111");
      gui->TextUnformatted("0000000000000000"); }
    { ScopedFont f(gui, EmberFont::NumberBold, 24.f);
      gui->TextUnformatted("3000  99.9%  1,234,567"); }
    gui->TextColored(dim, "Glyph check (dash, minus, times, middle dot, ellipsis):");
    { ScopedFont f(gui, EmberFont::Body, 14.f);
      gui->TextUnformatted("\xE2\x80\x93  \xE2\x88\x92  \xC3\x97  \xC2\xB7  \xE2\x80\xA6"); }

#if defined(FP_HAVE_DRAWLIST)   // define when ImDrawList members link (ember_style.cpp builds)
    gui->Separator();
    gui->TextColored(dim, "Draw-list text (what AddText-based panels use) - Number font @ 16px:");
    if (ImDrawList* dl = gui->GetWindowDrawList()) {
        const ImVec2 p = gui->GetCursorScreenPos();
        dl->AddText(FontPtr(EmberFont::Number), 16.f, p, IM_COL32(255, 220, 140, 255), "dl->AddText  522 / 1,234  MP 261  TP 3000");
        gui->Dummy(ImVec2(10.f, 22.f));
    }
#endif
    gui->Separator();
    gui->TextColored(dim, "Faces:");
    for (const auto& e : F.entries)
        gui->TextColored((e.loaded && e.inIoAtlas) ? ok : bad, "%s  %-12s %s", (e.loaded && e.inIoAtlas) ? "OK  " : "FAIL",
                         RoleName(e.role), e.file.c_str());
    gui->End();
}

bool FontsCommand(IGuiManager* gui, const char* args, LogFn fn, void* user) {
    std::string a = args ? args : "";
    for (char& c : a) c = char(std::tolower((unsigned char)c));
    while (!a.empty() && a.front() == ' ') a.erase(a.begin());
    while (!a.empty() && a.back() == ' ') a.pop_back();

    if (a.empty() || a == "test") {
        gTestOpen = !gTestOpen;
        PrintFontReport(gui, fn, user);
        return true;
    }
    if (a == "report" || a == "status") { PrintFontReport(gui, fn, user); return true; }
    if (a.rfind("default", 0) == 0 && gui && gFonts.body) {
        const bool on = a.find("off") == std::string::npos;
        gui->GetIO().FontDefault = on ? gFonts.body : nullptr;
        gFonts.defaultSet = on;
        Logger log; log.fn = fn; log.user = user;
        log("io.FontDefault %s", on ? "= Inter" : "cleared (Ashita default)");
        return true;
    }
    Logger log; log.fn = fn; log.user = user;
    log("usage: /fpui fonts [test|report|default on|off]");
    return true;
}

} // namespace farplaneui::ember::style
