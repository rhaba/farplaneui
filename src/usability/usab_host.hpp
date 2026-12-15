// Frame glue for the usability pack. The plugin calls these from Load, Present, commands, and packets.
#pragma once

#include "module.hpp"

#include <Ashita.h>

#include <string>
#include <vector>

namespace farplaneui::ember::usab::host {

void Install(IAshitaCore* core, IConfigurationManager* cfg, const char* alias);
void Uninstall(IAshitaCore* core);
void Save(IConfigurationManager* cfg, const char* alias);
// Seed, login, and rail update. hudVisible is false while the GUI is hidden: session still runs, the rail does not.
void BeforeFrame(::farplaneui::Context& ctx, IGuiManager* gui, bool hudVisible, double now);
void Draw(::farplaneui::Context& ctx, IGuiManager* gui);
void OnPacket(uint16_t id, uint32_t size, const uint8_t* data, double now);
auto Handles(const std::string& sub) -> bool;
auto Command(const std::string& sub, const std::string& args, bool* globalChanged = nullptr) -> std::vector<std::string>;
// /fpui settings page. Party death and the other banners. Changes are saved with the rest of the window.
void RenderAlertsSettings(::farplaneui::Context& ctx, IGuiManager* gui);
// The "new version" banner. False while alerts are not loaded yet (try again later); true once queued or turned off.
auto AlertUpdate(const std::string& latest, const std::string& have) -> bool;

// Edit-layout rect for one registered panel, in 1080p logical pixels.
// False when that panel is not registered yet.
auto PanelLogical(const char* id, float& x, float& y, float& w, float& h) -> bool;
// Same rect in screen pixels: floor(logical * screenH/1080), size also times the UI scale.
auto PanelPx(const char* id, float screenScale, float& x, float& y, float& w, float& h) -> bool;
// True when this character has not moved the panel off its default.
auto PanelAtDefault(const char* id) -> bool;
// Writes the placement and marks the per-character session dirty. asDefault also updates the reset rect.
auto SetPanelLogical(const char* id, float x, float y, float w, float h, bool asDefault) -> bool;
// screenH/1080 times the global UI scale times this panel's scale. 1 when the panel is not registered.
// @2x art is for a result of 1.5 or more (1440p at scale 1 stays on @1x).
auto DrawScale(const char* id, float screenScale) -> float;

} // namespace farplaneui::ember::usab::host
