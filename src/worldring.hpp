/**
 * Farplane UI - target ground ring drawn inside the 3D scene.
 *
 * The game renders the world into an offscreen target, then switches render targets to composite it
 * and draw its UI. Hooking IDirect3DDevice8::SetRenderTarget (a vtable slot patch on the device Ashita
 * hands us) gives the moment the world is finished while its depth buffer is still bound: the ring is
 * drawn there, so the mob and terrain occlude it like real geometry. The slot is patched when the
 * function already in it belongs to executable image memory in Ashita.dll or d3d8.dll
 * (including Windows D3D8 and loader proxies). Other owners retain the dotted fallback.
 */

#ifndef FARPLANEUI_WORLDRING_HPP_INCLUDED
#define FARPLANEUI_WORLDRING_HPP_INCLUDED

#include "guard.hpp"
#include "module.hpp"
#include "renderprobe.hpp"

namespace farplaneui
{
    class WorldRingRenderer
    {
    public:
        // Patches SetRenderTarget on the device's vtable. `ctx` must outlive Uninstall().
        auto Install(IDirect3DDevice8* device, Context* ctx) -> bool;
        void Uninstall(void);
        void SetEnabled(bool enabled);
        auto Status(void) const -> std::string;
        void SetProfiling(bool enabled);
        auto ProfileReport(void) -> std::string;
        void FlushDiagnostics(void);
        // True while our own draw is running (the host skips its draw-call hooks).
        auto Drawing(void) const -> bool { return drawing_; }
        // Draws this frame's FRONT batch of the shadow effects on the back buffer, once the 3D scene is
        // finished (called by the mask at the start of the game's UI): nothing in the scene, your own
        // character included, can paint over it.
        void DrawFront(void);
        // Crash guard: the hook's work runs under guard::RunSeh. A fault turns the 3D ring off (the target
        // module falls back to its 2D ring); the host collects it at the next Present.
        auto TakeFault(guard::Fault& out) -> bool; // true once per fault
        auto ArmTest(bool accessViolation) -> bool; // /fpui faults test ring: false if not hooked / already off
        auto Reenable(void) -> bool;                // /fpui faults reset ring: false if our hook is no longer installed
        // Checks (about once a second) whether a plugin that copies the scene is loaded (renderprobe::SceneCopiers);
        // while one is, ctx.ring.hooked is false so nameplates and the target ring draw in screen space.
        void CheckSceneCopiers(void);

    private:
        void OnFaulted(const guard::Fault& fault);
        static auto __stdcall SetRenderTargetHook(IDirect3DDevice8* self, IDirect3DSurface8* target, IDirect3DSurface8* depth) -> HRESULT;
        void OnSetRenderTarget(IDirect3DDevice8* self, IDirect3DSurface8* target);
        auto Draw(void) -> bool;
        void SetupStates(void);
        void DrawRing(void);
        void DrawShadows(void); // Utsusemi shadows: yours (ctx.shadows), then party members' (ctx.partyShadows)
        void DrawShadowsOf(const WorldShadows& sh); // one character's, depth-split around that character's body
        void DrawTexShadows(const WorldShadows& sh); // baked kanji, wisp and Holtzman sprites (same depth split)
        auto TexturedWisps(const WorldShadows& sh) -> bool;
        void DrawCast(void);    // cast ring around the player (ctx.cast)
        void DrawQuestPins(void); // quest markers, depth-tested so walls hide them (ctx.questPins)
        void DrawWorldSprites(void); // nameplates, depth-tested the same way (ctx.worldSprites)
        void Strip(float cx, float cy, float cz, float rIn, float rOut, float b0, float b1, D3DCOLOR cIn, D3DCOLOR cOut);
        void Disk(float cx, float cy, float cz, float rad, D3DCOLOR c);

        IDirect3DDevice8* device_{nullptr};
        Context* ctx_{nullptr};
        DWORD stateBlock_{0};
        bool drawing_{false};
        bool enabled_{true}, profiling_{false};
        renderprobe::Stats probe_;
        bool reportedDraw_{false}, reportedDrawFailure_{false};
        uint32_t scenePassFrame_{0xFFFFFFFFu}; // scene extras already drawn for this camera frame
        bool drawNotePending_{false}, failureNotePending_{false};
        bool faulted_{false}, faultPending_{false};
        guard::Fault fault_{};
        bool testArmed_{false}, testAccessViolation_{false};
        bool sceneCopied_{false};          // a scene-copying plugin is loaded (CheckSceneCopiers)
        unsigned long long copiersAt_{0}; // GetTickCount64 of the last check
        void SyncHooked(void);             // ctx.ring.hooked from enabled / faulted / installed / sceneCopied
        // While a scene copier is loaded, DrawFront draws the target ring and quest pins over the finished scene. To
        // depth-test them it draws them into an offscreen target the scene's size, against the scene's own depth
        // buffer (held from the scene pass to DrawFront of the same frame), then blends that onto the screen.
        IDirect3DSurface8* sceneDepth_{nullptr}; // AddRef'd in the scene pass, released by DrawFront
        UINT sceneDepthW_{0}, sceneDepthH_{0};
        D3DMULTISAMPLE_TYPE sceneDepthMs_{D3DMULTISAMPLE_NONE};
        IDirect3DTexture8* offTex_{nullptr}; // the offscreen target (default pool: freed when the device is lost)
        IDirect3DSurface8* offSurf_{nullptr};
        UINT offW_{0}, offH_{0};
        void ReleaseSceneDepth(void);
        void ReleaseOffscreen(void);
        auto EnsureOffscreen(UINT w, UINT h) -> bool;
        std::string frontDepthNote_;       // last logged depth decision, so it is logged once per change
    };
} // namespace farplaneui

#endif // FARPLANEUI_WORLDRING_HPP_INCLUDED
