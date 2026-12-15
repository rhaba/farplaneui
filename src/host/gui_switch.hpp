/**
 * The GUI object FarplaneUI is handed in a comparison build: every call goes to whichever GUI is
 * active, Ashita's (the default, as in a normal build) or Tsunagi's. `/fpui host gui tsunagi` and
 * `/fpui host gui ashita` switch between them live, so the same scene can be compared.
 *
 * Fonts are the one thing that cannot simply be forwarded: an ImFont belongs to one ImGui's atlas.
 * Every font FarplaneUI loads is loaded into both, FarplaneUI keeps Ashita's pointer, and PushFont
 * translates it when Tsunagi is drawing.
 */
#pragma once

#if FARPLANEUI_HOST_DIFF

#include "host.hpp"

#include <cstdarg>
#include <string>
#include <unordered_map>
#include <vector>

namespace host
{
    class GuiSwitch final : public IGuiManager
    {
    public:
        GuiSwitch(IGuiManager* ashita, std::string installPath);
        ~GuiSwitch(void);

        // Ask for a GUI; takes effect at the start of the next frame, never in the middle of one.
        void Request(bool tsunagi) { wantTsunagi_ = tsunagi; }
        auto UsingTsunagi(void) const -> bool { return useTsunagi_; }
        auto Status(void) const -> std::string;
        // A chat line to show once, after Tsunagi's GUI had to be turned off; empty otherwise.
        auto TakeNotice(void) -> std::string;

        // Bracket the part of the frame in which FarplaneUI draws.
        void OpenFrame(IDirect3DDevice8* device);
        void CloseFrame(void);

#include "generated/gui_switch.generated.inc"

    private:
        auto Active(void) const -> IGuiManager* { return useTsunagi_ && tsunagi_ != nullptr ? tsunagi_ : ashita_; }
        void Note(const std::string& line) const;
        void LoadPendingFonts(void);
        void GiveUp(const std::string& why);

        struct FontRequest
        {
            ImFont* ashita{nullptr};
            std::string file;
            float size{0};
        };

        IGuiManager* ashita_;
        IGuiManager* tsunagi_{nullptr};
        std::string installPath_;
        bool wantTsunagi_{false};
        bool useTsunagi_{false};
        bool inFrame_{false};
        bool defaultFontTried_{false};
        bool broken_{false}; // Tsunagi's GUI failed this session: stay on Ashita's
        std::string notice_;
        std::vector<FontRequest> fonts_;                 // every file font FarplaneUI has loaded
        std::unordered_map<ImFont*, ImFont*> fontMap_;   // Ashita's font -> Tsunagi's copy of it
        mutable unsigned unknownFonts_{0};
    };
} // namespace host

#endif // FARPLANEUI_HOST_DIFF
