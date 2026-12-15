#include "gui_switch.hpp"

#if FARPLANEUI_HOST_DIFF

#include "gui_tsunagi.hpp"

#include <cstdio>
#include <utility>

namespace host
{
    GuiSwitch::GuiSwitch(IGuiManager* ashita, std::string installPath) : ashita_{ashita}, installPath_{std::move(installPath)} {}

    GuiSwitch::~GuiSwitch(void)
    {
        try
        {
            if (inFrame_)
                tsu::EndFrame();
            tsu::Stop();
        }
        catch (...)
        {
            // Unloading: nothing useful can be done with a failure here, and a destructor must not throw.
        }
    }

    // Appended to the host comparison log (the config comparison starts the file).
    void GuiSwitch::Note(const std::string& line) const
    {
        const std::string path = installPath_ + "\\logs\\farplaneui_hostdiff.log";
        FILE* f                = nullptr;
        if (::fopen_s(&f, path.c_str(), "a") != 0 || f == nullptr)
            return;
        std::fputs(("gui: " + line + "\n").c_str(), f);
        std::fclose(f);
    }

    auto GuiSwitch::Status(void) const -> std::string
    {
        std::string s = useTsunagi_ ? "FarplaneUI is drawn by Tsunagi's GUI" : "FarplaneUI is drawn by Ashita's GUI";
        if (broken_)
            s += " (Tsunagi's GUI was turned off after a problem: see logs\\farplaneui_hostdiff.log; restart the game to try it again)";
        else if (wantTsunagi_ != useTsunagi_)
            s += " (switching at the next frame)";
        return s + ". Switch with /fpui host gui tsunagi or /fpui host gui ashita.";
    }

    auto GuiSwitch::TakeNotice(void) -> std::string
    {
        std::string out;
        out.swap(notice_);
        return out;
    }

    // Tsunagi's GUI misbehaved: go back to Ashita's and do not touch Tsunagi's again this session.
    void GuiSwitch::GiveUp(const std::string& why)
    {
        broken_      = true;
        useTsunagi_  = false;
        wantTsunagi_ = false;
        inFrame_     = false;
        Note("turned off: " + why);
        notice_ = "Tsunagi's GUI was turned off and FarplaneUI is back on Ashita's. Details: logs\\farplaneui_hostdiff.log";
    }

    void GuiSwitch::LoadPendingFonts(void)
    {
        for (const FontRequest& r : fonts_)
        {
            if (fontMap_.contains(r.ashita))
                continue;
            ImFont* mine = tsunagi_->AddFontFromFileTTF(r.file.c_str(), r.size, nullptr);
            if (mine != nullptr)
                fontMap_[r.ashita] = mine;
            else
                Note("could not load font " + r.file);
        }
    }

    void GuiSwitch::OpenFrame(IDirect3DDevice8* device)
    {
        if (broken_)
            return;
        // The plugin's present callback has a structured-exception translator alive, so an access
        // violation inside Tsunagi's GUI arrives here as a C++ exception (the build uses /EHa).
        try
        {
            if (wantTsunagi_ != useTsunagi_)
            {
                if (!wantTsunagi_)
                {
                    useTsunagi_ = false;
                    Note("switched to Ashita's GUI");
                }
                else if (!tsu::Started() && !tsu::Start(device, installPath_ + "\\config\\farplaneui\\imgui_tsunagi.ini"))
                {
                    GiveUp("it could not start (no device, or the renderer refused it)");
                    return;
                }
                else
                {
                    tsunagi_ = tsu::Gui();
                    // First, so it is our default font too: text drawn without PushFont uses it.
                    if (!defaultFontTried_)
                    {
                        defaultFontTried_ = true;
                        Note("Ashita's default font " + tsu::MirrorDefaultFont(&ashita_->GetIO()));
                    }
                    LoadPendingFonts();
                    useTsunagi_ = true;
                    Note("switched to Tsunagi's GUI; " + std::to_string(fontMap_.size()) + " of " + std::to_string(fonts_.size()) +
                         " FarplaneUI fonts loaded; Ashita's default font is " + tsu::DescribeDefaultFont(&ashita_->GetIO()));
                }
            }
            if (useTsunagi_)
            {
                tsu::BeginFrame(&ashita_->GetIO(), &ashita_->GetStyle(), false);
                inFrame_ = true;
            }
        }
        catch (...)
        {
            GiveUp("a fault while starting a frame");
        }
    }

    void GuiSwitch::CloseFrame(void)
    {
        if (!inFrame_)
            return;
        inFrame_ = false;
        try
        {
            tsu::EndFrame();
        }
        catch (...)
        {
            GiveUp("a fault while drawing a frame");
            return;
        }
        // One of ImGui's internal checks failed: it means we used it wrongly. Stop before it matters.
        if (tsu::AssertCount() != 0)
            GiveUp("ImGui reported a problem:\n" + tsu::AssertText());
    }

    // Ashita-specific: whether Ashita's own GUI layer is shown. Always Ashita's to answer.
    auto GuiSwitch::GetVisible(void) const -> bool { return ashita_->GetVisible(); }
    void GuiSwitch::SetVisible(const bool visible) { ashita_->SetVisible(visible); }

    // Load into both atlases; FarplaneUI keeps Ashita's pointer as the font's identity.
    auto GuiSwitch::AddFontFromFileTTF(const char* filename, const float size_pixels, const ImFontConfig* font_cfg) -> ImFont*
    {
        ImFont* font = ashita_->AddFontFromFileTTF(filename, size_pixels, font_cfg);
        if (font == nullptr || filename == nullptr)
            return font;
        if (font_cfg != nullptr)
        {
            Note(std::string("font loaded with a custom config is not mirrored: ") + filename);
            return font;
        }
        fonts_.push_back(FontRequest{font, filename, size_pixels});
        if (tsunagi_ != nullptr && !broken_)
            LoadPendingFonts();
        return font;
    }

    // FarplaneUI does not use these; they stay with Ashita and draw in the default font under Tsunagi.
    auto GuiSwitch::AddFontFromMemoryCompressedTTF(const void* compressed_font_data, const int compressed_font_size, const float size_pixels,
                                                   const ImFontConfig* font_cfg) -> ImFont*
    {
        return ashita_->AddFontFromMemoryCompressedTTF(compressed_font_data, compressed_font_size, size_pixels, font_cfg);
    }
    auto GuiSwitch::AddFontFromMemoryCompressedBase85TTF(const char* compressed_font_data_base85, const float size_pixels, const ImFontConfig* font_cfg) -> ImFont*
    {
        return ashita_->AddFontFromMemoryCompressedBase85TTF(compressed_font_data_base85, size_pixels, font_cfg);
    }

    void GuiSwitch::PushFont(ImFont* font, const float font_size_base_unscaled)
    {
        if (!useTsunagi_ || tsunagi_ == nullptr)
        {
            ashita_->PushFont(font, font_size_base_unscaled);
            return;
        }
        ImFont* mine = nullptr; // nullptr = keep the current font, only change the size
        if (font != nullptr)
        {
            const auto it = fontMap_.find(font);
            if (it != fontMap_.end())
                mine = it->second;
            else if (unknownFonts_++ == 0)
                Note("PushFont with a font Tsunagi's GUI does not have; drawn in the current font instead");
        }
        tsunagi_->PushFont(mine, font_size_base_unscaled);
    }
} // namespace host

#endif // FARPLANEUI_HOST_DIFF
