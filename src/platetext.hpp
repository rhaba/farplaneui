/**
 * Farplane UI - nameplate text as textures (platetext.cpp).
 *
 * Nameplates draw in the under-UI sprite pass (Mask::overlay_), which takes textured quads, not text. Each distinct
 * string is drawn once with GDI into a texture: white glyphs over a dark outline, so a sprite's colour tints the glyphs
 * and leaves the outline dark. Faces are the dock's Inter SemiBold (names) and Oxanium SemiBold (levels), loaded
 * privately from the resource fonts folder; Tahoma Bold if those files are missing.
 *
 * Ember Glow: a name can also have a glow texture, the glyphs' coverage blurred (gaussian, sigma 0.32 x the glyph
 * height), white, drawn under the name and tinted with the glow colour. Its margin is wider, so it records where its
 * top-left sits against the name texture's (ox, oy, in texels).
 */
#ifndef FARPLANEUI_PLATETEXT_HPP_INCLUDED
#define FARPLANEUI_PLATETEXT_HPP_INCLUDED
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Ashita.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace farplaneui
{
    class PlateText
    {
    public:
        enum class Face : uint8_t
        {
            Name,
            Level,
        };
        // tex covers [0,u1] x [0,v1]; w, h are the text's size in texels, drawn at 1:1 for a scale of 1.
        struct Image
        {
            IDirect3DTexture8* tex{nullptr};
            float w{0}, h{0}, u1{1}, v1{1};
            float ox{0}, oy{0}; // glow textures: top-left against the matching name texture's top-left, in texels
            uint32_t usedFrame{0};
        };
        // Glyph heights the textures are drawn at; plates scale them down.
        static constexpr int kNamePx = 30, kLevelPx = 24;

        PlateText(void) = default;
        PlateText(const PlateText&)            = delete;
        PlateText& operator=(const PlateText&) = delete;
        ~PlateText(void) { Release(); }

        // resourceDir ends with a backslash (Context::resourceDir).
        void Initialize(IDirect3DDevice8* device, const std::string& resourceDir);
        void Release(void);
        // The texture for text in face, built on first use (nullptr if it cannot be built). frame marks it used.
        auto Get(Face face, std::string_view text, uint32_t frame) -> const Image*;
        // The glow under a Face::Name text (nullptr if it cannot be built).
        auto GetGlow(std::string_view text, uint32_t frame) -> const Image*;
        // Past kMaxImages, drops textures not used in the last kKeepFrames frames.
        void Trim(uint32_t frame);

    private:
        static constexpr size_t kMaxImages     = 256;
        static constexpr uint32_t kKeepFrames = 600;
        struct SvHash
        {
            using is_transparent = void;
            auto operator()(std::string_view s) const noexcept -> size_t { return std::hash<std::string_view>{}(s); }
        };
        using Map = std::unordered_map<std::string, Image, SvHash, std::equal_to<>>;

        auto Build(Face face, std::string_view text) -> Image;
        auto BuildGlow(std::string_view text) -> Image;
        auto Font(Face face) -> HFONT;

        IDirect3DDevice8* device_{nullptr};
        std::string resourceDir_;
        Map names_, levels_, glows_;
        HFONT nameFont_{nullptr}, levelFont_{nullptr};
        std::string loadedFiles_[2];
        bool fontsTried_{false};
    };
} // namespace farplaneui

#endif
