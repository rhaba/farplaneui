/**
 * Farplane UI - target ground ring drawn inside the 3D scene (see worldring.hpp).
 */

#include "worldring.hpp"
#include "renderhook.hpp"
#include <TlHelp32.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace farplaneui
{
    namespace
    {
        constexpr UINT kSetRenderTargetSlot = 31; // IDirect3DDevice8 vtable index
        using SetRenderTarget_f = HRESULT(__stdcall*)(IDirect3DDevice8*, IDirect3DSurface8*, IDirect3DSurface8*);

        WorldRingRenderer* g_ring       = nullptr;
        SetRenderTarget_f g_original    = nullptr;
        void** g_vtable                 = nullptr;
        renderhook::Lifetime g_lifetime;

        struct Vertex
        {
            float x, y, z;
            D3DCOLOR color;
        };
        struct TVert
        {
            float x, y, z;
            D3DCOLOR color;
            float u, v;
        };
        struct SpriteTri
        {
            TVert a, b, c;
            IDirect3DTexture8* tex;
            unsigned char additive;
            unsigned char wrap;
        };
        constexpr DWORD kFvf     = D3DFVF_XYZ | D3DFVF_DIFFUSE;
        constexpr DWORD kTexFvf  = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1;
        std::vector<Vertex> g_front;        // shadow FRONT batch built in the scene pass, drawn by DrawFront
        std::vector<SpriteTri> g_texFront;  // textured half of that batch (kanji, wisps, Holtzman)
        uint32_t g_frontFrame = 0xFFFFFFFFu;
        // While set, Strip / Disk / the ring's triangles append world-space triangles here instead of drawing: the
        // target ring built for DrawFront when a plugin copies the scene (Phoenix Lighting) and the 3D pass is lost.
        std::vector<Vertex>* g_capture = nullptr;
        constexpr const char* kWispSub[4] = {
            "ember_dock\\wisps\\textures\\violet\\",
            "ember_dock\\wisps\\textures\\ember\\",
            "ember_dock\\wisps\\textures\\teal\\",
            "ember_dock\\wisps\\textures\\white\\",
        };
        constexpr const char* kKanjiVar[4] = {"ember", "native", "indigo", "unified"};
        constexpr const char* kKanjiGlyph[11] = {"kage", "shinobi", "semi", "utsu", "mi", "bun", "ichi", "ni", "san", "yon", "go"};
        constexpr int kKanjiSet[4][5] = {
            {0, 1, 2, 3, 4},
            {0, 0, 0, 0, 0},
            {6, 7, 8, 9, 10},
            {0, 5, 4, 3, 2},
        };
        constexpr const char* kHoltzTint[3] = {"blue", "amber", "white"};
        constexpr int kSegments  = 96;
        constexpr float kTwoPi   = 6.28318531f;
        constexpr float kPi      = 3.14159265f;

        // In-memory counters only inside the renderer. File output occurs in the host's perf window.
        struct ProbeScope
        {
            renderprobe::Sample* sample;
            uint32_t frame;
            double start;
            static auto Now() -> double
            {
                static const double frequency = [] { LARGE_INTEGER f{}; ::QueryPerformanceFrequency(&f); return static_cast<double>(f.QuadPart); }();
                LARGE_INTEGER now{}; ::QueryPerformanceCounter(&now);
                return static_cast<double>(now.QuadPart) / frequency;
            }
            ProbeScope(bool enabled, renderprobe::Stats& stats, renderprobe::Phase phase, uint32_t atFrame)
                : sample(enabled ? &stats.phases[phase] : nullptr), frame(atFrame), start(enabled ? Now() : 0) {}
            ~ProbeScope() { if (sample != nullptr) sample->Add(Now() - start, frame); }
        };

        auto Argb(const Rgba& c, float alpha) -> D3DCOLOR
        {
            const auto b = [](float v) { return static_cast<DWORD>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
            return D3DCOLOR_ARGB(b(c.a * alpha), b(c.r), b(c.g), b(c.b));
        }

        auto PatchSlot(void** slot, void* value) -> bool
        {
            DWORD old = 0;
            if (!::VirtualProtect(slot, sizeof(void*), PAGE_EXECUTE_READWRITE, &old))
                return false;
            *slot = value;
            ::VirtualProtect(slot, sizeof(void*), old, &old);
            return true;
        }

        // Resolve the actual method address; a DLL on disk is not proof it is in use.
        auto ModulePath(void* address, char* file, DWORD fileChars) -> HMODULE
        {
            file[0] = '\0';
            if (address == nullptr)
                return nullptr;
            HMODULE mod = nullptr;
            if (!::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCSTR>(address), &mod))
                return nullptr;
            if (::GetModuleFileNameA(mod, file, fileChars) == 0)
                file[0] = '\0';
            return mod;
        }

        void NoteRing(Context* ctx, const char* line, bool chat)
        {
            if (ctx == nullptr || ctx->core == nullptr)
                return;
            const std::string dir = std::string(ctx->core->GetInstallPath()) + "\\logs";
            ::CreateDirectoryA(dir.c_str(), nullptr);
            const std::string path = dir + "\\farplaneui_ring.log";
            FILE* f = nullptr;
            if (::fopen_s(&f, path.c_str(), "a") == 0 && f != nullptr)
            {
                std::fputs(line, f);
                std::fputc('\n', f);
                std::fclose(f);
            }
            if (chat)
                ctx->Print("FarplaneUI: 3D target ring left off. The flat ring stays. Details: logs\\farplaneui_ring.log");
        }

        void NoteRenderer(Context* ctx)
        {
            NoteRing(ctx, (std::string("Renderer probe build ") + __DATE__ + " " + __TIME__).c_str(), false);
            const std::string candidate = std::string(ctx->core->GetInstallPath()) + "\\bootloader\\d3d8.dll";
            const DWORD attrs = ::GetFileAttributesA(candidate.c_str());
            NoteRing(ctx, ("Bootloader candidate (disk only): " + candidate +
                (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0 ? " [present]" : " [absent]")).c_str(), false);
            const HANDLE snapshot = ::CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, ::GetCurrentProcessId());
            if (snapshot == INVALID_HANDLE_VALUE)
            {
                NoteRing(ctx, "Loaded renderer module enumeration unavailable.", false);
                return;
            }
            MODULEENTRY32 entry{};
            entry.dwSize = sizeof(entry);
            if (::Module32First(snapshot, &entry))
                do
                {
                    if (renderhook::IsD3D8(entry.szExePath) || _stricmp(entry.szModule, "Ashita.dll") == 0 || _stricmp(entry.szModule, "d3d9.dll") == 0)
                        NoteRing(ctx, (std::string("Loaded renderer module: ") + entry.szExePath).c_str(), false);
                } while (::Module32Next(snapshot, &entry));
            ::CloseHandle(snapshot);
        }
    } // namespace

    auto WorldRingRenderer::Install(IDirect3DDevice8* device, Context* ctx) -> bool
    {
        if (device == nullptr || ctx == nullptr || g_ring != nullptr)
            return false;
        // A retained callback can still execute after unload. Never overwrite its forward target
        // on reload, including when its slot now points directly back to this DLL.
        if (!g_lifetime.CanInstall())
        {
            NoteRing(ctx, "Retained forwarding hook from prior unload; restart the game to reinstall 3D rendering.", true);
            return false;
        }
        device_ = device;
        ctx_    = ctx;
        reportedDraw_ = reportedDrawFailure_ = false;
        NoteRenderer(ctx_);
        g_vtable = *reinterpret_cast<void***>(device);
        g_original = reinterpret_cast<SetRenderTarget_f>(g_vtable[kSetRenderTargetSlot]);
        char owner[MAX_PATH]{};
        const HMODULE ownerMod = ModulePath(reinterpret_cast<void*>(g_original), owner, MAX_PATH);
        if (!renderhook::Supported(owner, ownerMod != nullptr && ownerMod == ::GetModuleHandleA("Ashita.dll"),
                renderhook::ExecutableImage(reinterpret_cast<void*>(g_original), ownerMod)))
        {
            const std::string line = std::string("SetRenderTarget left unhooked. Slot owner: ") + (owner[0] != '\0' ? owner : "(unknown)");
            NoteRing(ctx_, line.c_str(), true);
            device_    = nullptr;
            ctx_       = nullptr;
            g_vtable   = nullptr;
            g_original = nullptr;
            return false;
        }
        g_ring     = this;
        if (!PatchSlot(&g_vtable[kSetRenderTargetSlot], reinterpret_cast<void*>(&WorldRingRenderer::SetRenderTargetHook)))
        {
            NoteRing(ctx_, "SetRenderTarget slot patch failed. 3D ring stays off.", true);
            g_ring     = nullptr;
            device_    = nullptr;
            ctx_       = nullptr;
            g_vtable   = nullptr;
            g_original = nullptr;
            return false;
        }
        copiersAt_ = 0;
        CheckSceneCopiers();
        SyncHooked();
        NoteRing(ctx_, (std::string("SetRenderTarget hook installed. Slot owner: ") + owner).c_str(), false);
        return true;
    }

    void WorldRingRenderer::SyncHooked(void)
    {
        if (ctx_ != nullptr)
        {
            const bool active = renderprobe::Active(enabled_, faulted_, g_ring == this);
            ctx_->ring.hooked = renderprobe::SceneShown(active, sceneCopied_);
            ctx_->ring.front  = active && sceneCopied_;
        }
    }

    void WorldRingRenderer::CheckSceneCopiers(void)
    {
        if (ctx_ == nullptr)
            return;
        // Every frame: a lost device must not find the default-pool offscreen target alive when the game resets it.
        if (offTex_ != nullptr && device_ != nullptr && device_->TestCooperativeLevel() != D3D_OK)
            ReleaseOffscreen();
        const unsigned long long now = ::GetTickCount64();
        if (copiersAt_ != 0 && now - copiersAt_ < 1000)
            return;
        copiersAt_  = now;
        bool copied = false;
        for (const char* name : renderprobe::SceneCopiers)
            copied = copied || ::GetModuleHandleA(name) != nullptr;
        if (copied == sceneCopied_)
            return;
        sceneCopied_ = copied;
        SyncHooked();
        NoteRing(ctx_, copied ? "A plugin that copies the 3D scene is loaded (Phoenix Lighting): nameplates and the target ring draw in screen space."
                              : "No scene-copying plugin loaded: nameplates and the target ring draw in the 3D scene again.", false);
    }

    void WorldRingRenderer::Uninstall(void)
    {
        // Only restore if the slot is still ours (another plugin may have hooked on top of us).
        const bool ownsSlot = g_vtable != nullptr && g_vtable[kSetRenderTargetSlot] == reinterpret_cast<void*>(&WorldRingRenderer::SetRenderTargetHook);
        const bool restored = ownsSlot && PatchSlot(&g_vtable[kSetRenderTargetSlot], reinterpret_cast<void*>(g_original));
        if (renderhook::MustPin(g_vtable != nullptr, ownsSlot, restored))
        {
            g_lifetime.RetainForwarder();
            // Another hook sits on top and still calls ours. Keep this DLL mapped for the rest of the
            // process so that call stays valid; with g_ring cleared below it just forwards to g_original.
            HMODULE self = nullptr;
            ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                 reinterpret_cast<LPCWSTR>(&WorldRingRenderer::SetRenderTargetHook), &self);
            NoteRing(ctx_, ownsSlot ? "SetRenderTarget restore failed; FarplaneUI stays loaded to forward calls." :
                "SetRenderTarget is hooked on top of ours; FarplaneUI stays loaded so that hook keeps working.", false);
        }
        ReleaseSceneDepth();
        ReleaseOffscreen();
        if (stateBlock_ != 0 && device_ != nullptr)
            device_->DeleteStateBlock(stateBlock_);
        stateBlock_ = 0;
        if (ctx_ != nullptr)
            ctx_->ring.hooked = false, ctx_->ring.front = false, ctx_->targetKnown = false;
        g_ring   = nullptr;
        g_vtable = nullptr;
        device_  = nullptr;
        ctx_     = nullptr;
    }

    auto __stdcall WorldRingRenderer::SetRenderTargetHook(IDirect3DDevice8* self, IDirect3DSurface8* target, IDirect3DSurface8* depth) -> HRESULT
    {
        auto* renderer = g_ring != nullptr && self == g_ring->device_ ? g_ring : nullptr;
        // Our work runs under the crash guard; the game's own SetRenderTarget is always called.
        // Native D3D8 can share this vtable with other devices. Never inspect or draw on them.
        if (renderer != nullptr && renderprobe::Active(renderer->enabled_, renderer->faulted_, true))
        {
            ProbeScope timing(renderer->profiling_, renderer->probe_, renderprobe::Hook, renderer->ctx_->camera.frame);
            struct Args
            {
                WorldRingRenderer* ring;
                IDirect3DDevice8* self;
                IDirect3DSurface8* target;
            } args{g_ring, self, target};
            guard::Fault fault;
            if (!guard::RunSeh(
                    fault,
                    [](void* p) {
                        auto* a = static_cast<Args*>(p);
                        if (a->ring->testArmed_)
                        {
                            a->ring->testArmed_ = false;
                            guard::FireTest(a->ring->testAccessViolation_);
                        }
                        a->ring->OnSetRenderTarget(a->self, a->target);
                    },
                    &args))
                g_ring->OnFaulted(fault);
        }
        if (renderer != nullptr)
        {
            ProbeScope timing(renderer->profiling_, renderer->probe_, renderprobe::Driver, renderer->ctx_->camera.frame);
            return g_original(self, target, depth);
        }
        return g_original(self, target, depth);
    }

    void WorldRingRenderer::SetEnabled(bool enabled)
    {
        enabled_ = enabled;
        g_front.clear();
        g_texFront.clear();
        g_frontFrame = 0xFFFFFFFFu;
        if (ctx_ != nullptr)
        {
            SyncHooked();
            ctx_->ring.drawnFrame = 0xFFFFFFFFu;
            ctx_->targetKnown = false;
        }
    }

    void WorldRingRenderer::FlushDiagnostics(void)
    {
        // Never do file I/O inside the game's render-target switch.
        if (failureNotePending_)
            NoteRing(ctx_, "3D scene pass failed to create/capture/restore its state block; fallback retained.", false);
        if (drawNotePending_)
            NoteRing(ctx_, "3D scene pass reached with state capture/restore (target/cast/shadow renderer).", false);
        drawNotePending_ = failureNotePending_ = false;
    }

    auto WorldRingRenderer::Status(void) const -> std::string
    {
        return std::string("3D renderer: ") + (enabled_ ? "on" : "off (forward-only)") +
            ", installed=" + (g_ring == this ? "yes" : "no") + ", faulted=" + (faulted_ ? "yes" : "no");
    }

    void WorldRingRenderer::SetProfiling(bool enabled)
    {
        profiling_ = enabled;
        probe_.Reset();
    }

    auto WorldRingRenderer::ProfileReport(void) -> std::string
    {
        std::string report = "    " + Status() + " | phase ms/call avg/max, peak frame (nested; do not sum)\r\n";
        char line[200]{};
        for (size_t i = 0; i < renderprobe::Count; ++i)
        {
            const auto& p = probe_.phases[i];
            if (p.calls == 0) continue;
            ::sprintf_s(line, "      %s calls=%llu avg=%.3f max=%.3f frame=%u\r\n", renderprobe::Names[i],
                static_cast<unsigned long long>(p.calls), p.total * 1000.0 / static_cast<double>(p.calls), p.peak * 1000.0, p.peakFrame);
            report += line;
        }
        probe_.Reset();
        return report;
    }

    void WorldRingRenderer::OnFaulted(const guard::Fault& fault)
    {
        faulted_      = true;
        faultPending_ = true;
        fault_        = fault;
        // A fault in the middle of our draw: give the game back the render states it had.
        if (drawing_ && stateBlock_ != 0 && device_ != nullptr)
        {
            guard::Fault ignored;
            guard::RunSeh(
                ignored, [](void* p) { auto* r = static_cast<WorldRingRenderer*>(p); r->device_->ApplyStateBlock(r->stateBlock_); }, this);
        }
        drawing_ = false;
        if (ctx_ != nullptr)
        {
            ctx_->ring.hooked = false; // the target module falls back to its 2D ring
            // The hook no longer tracks the render target, so stop claiming to know it: the mask goes back to
            // its own back-buffer test instead of trusting a stale "back buffer" for every draw.
            ctx_->targetKnown = false;
        }
    }

    auto WorldRingRenderer::TakeFault(guard::Fault& out) -> bool
    {
        if (!faultPending_)
            return false;
        faultPending_ = false;
        out           = fault_;
        return true;
    }

    auto WorldRingRenderer::Reenable(void) -> bool
    {
        // Only while our hook still owns the slot (another plugin may have hooked on top since).
        if (g_ring != this || g_vtable == nullptr || g_vtable[kSetRenderTargetSlot] != reinterpret_cast<void*>(&WorldRingRenderer::SetRenderTargetHook))
            return false;
        faulted_      = false;
        faultPending_ = false;
        drawing_      = false;
        SyncHooked();
        return true;
    }

    auto WorldRingRenderer::ArmTest(const bool accessViolation) -> bool
    {
        if (g_ring != this || faulted_)
            return false;
        testAccessViolation_ = accessViolation;
        testArmed_           = true;
        return true;
    }

    // The world is finished when the game switches away from the scene target it was drawn into.
    void WorldRingRenderer::OnSetRenderTarget(IDirect3DDevice8* self, IDirect3DSurface8* target)
    {
        if (ctx_ != nullptr && self == device_ && target != nullptr && ctx_->backBuffer != nullptr)
        {
            ctx_->targetIsBackBuffer = target == ctx_->backBuffer;
            ctx_->targetKnown        = true;
        }
        if (drawing_ || self != device_ || ctx_ == nullptr)
            return;
        auto& ring      = ctx_->ring;
        const auto& cam = ctx_->camera;
        const bool any  = ring.want || ctx_->shadows.want || !ctx_->partyShadows.empty() || ctx_->cast.want || ctx_->questPins.want || ctx_->worldSprites.want;
        if (!any || scenePassFrame_ == cam.frame || cam.lastFrame != cam.frame || cam.sceneTarget == nullptr || target == cam.sceneTarget)
            return;
        IDirect3DSurface8* current = nullptr;
        if (FAILED(device_->GetRenderTarget(&current)) || current == nullptr)
            return;
        const bool onScene = current == cam.sceneTarget;
        current->Release();
        if (!onScene)
            return;
        ReleaseSceneDepth();
        if (sceneCopied_) // hold the scene's depth buffer until DrawFront, for its depth test
        {
            IDirect3DSurface8* zs = nullptr;
            if (SUCCEEDED(device_->GetDepthStencilSurface(&zs)) && zs != nullptr)
            {
                D3DSURFACE_DESC d{};
                if (SUCCEEDED(zs->GetDesc(&d)))
                {
                    sceneDepth_ = zs, sceneDepthW_ = d.Width, sceneDepthH_ = d.Height, sceneDepthMs_ = d.MultiSampleType;
                    zs = nullptr; // the reference is kept
                }
                if (zs != nullptr)
                    zs->Release();
            }
        }
        drawing_ = true;
        const bool drew = Draw();
        drawing_        = false;
        if (!drew)
        {
            if (!reportedDrawFailure_)
            {
                reportedDrawFailure_ = true;
                failureNotePending_ = true;
            }
            return;
        }
        scenePassFrame_ = cam.frame;
        if (ring.want)
            ring.drawnFrame = cam.frame;
        if (!reportedDraw_)
        {
            reportedDraw_ = true;
            drawNotePending_ = true;
        }
    }

    auto WorldRingRenderer::Draw(void) -> bool
    {
        if (stateBlock_ == 0)
        {
            ProbeScope timing(profiling_, probe_, renderprobe::Create, ctx_->camera.frame);
            if (FAILED(device_->CreateStateBlock(D3DSBT_ALL, &stateBlock_)))
            {
                stateBlock_ = 0;
                return false;
            }
        }
        {
            ProbeScope timing(profiling_, probe_, renderprobe::Capture, ctx_->camera.frame);
            if (FAILED(device_->CaptureStateBlock(stateBlock_)))
                return false; // do not change game state without a valid snapshot
        }
        { ProbeScope timing(profiling_, probe_, renderprobe::Setup, ctx_->camera.frame); SetupStates(); }
        if (ctx_->ring.want && !sceneCopied_) // a scene copier would drop it: DrawFront draws it instead
        {
            ProbeScope timing(profiling_, probe_, renderprobe::Target, ctx_->camera.frame);
            DrawRing();
        }
        if (ctx_->cast.want)
        {
            ProbeScope timing(profiling_, probe_, renderprobe::Cast, ctx_->camera.frame);
            DrawCast();
        }
        if (ctx_->shadows.want || !ctx_->partyShadows.empty())
        {
            ProbeScope timing(profiling_, probe_, renderprobe::Shadows, ctx_->camera.frame);
            DrawShadows();
        }
        if (ctx_->questPins.want && !sceneCopied_) // DrawFront draws them instead
            DrawQuestPins();
        if (ctx_->worldSprites.want && !sceneCopied_) // DrawFront draws them instead
            DrawWorldSprites();
        ProbeScope timing(profiling_, probe_, renderprobe::Restore, ctx_->camera.frame);
        return SUCCEEDED(device_->ApplyStateBlock(stateBlock_)); // restore the captured game state
    }

    void WorldRingRenderer::ReleaseSceneDepth(void)
    {
        if (sceneDepth_ != nullptr)
            sceneDepth_->Release();
        sceneDepth_ = nullptr;
    }

    void WorldRingRenderer::ReleaseOffscreen(void)
    {
        if (offSurf_ != nullptr)
            offSurf_->Release();
        if (offTex_ != nullptr)
            offTex_->Release();
        offSurf_ = nullptr, offTex_ = nullptr, offW_ = offH_ = 0;
    }

    // The offscreen target at w x h. A default-pool texture: a lost device must not find it alive at Reset, so it is
    // dropped as soon as the device reports it's lost (and made again once the device is back).
    auto WorldRingRenderer::EnsureOffscreen(UINT w, UINT h) -> bool
    {
        if (device_->TestCooperativeLevel() != D3D_OK)
        {
            ReleaseOffscreen();
            return false;
        }
        if (offTex_ != nullptr && offW_ == w && offH_ == h)
            return true;
        ReleaseOffscreen();
        if (FAILED(device_->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &offTex_)) || offTex_ == nullptr)
        {
            offTex_ = nullptr;
            return false;
        }
        if (FAILED(offTex_->GetSurfaceLevel(0, &offSurf_)) || offSurf_ == nullptr)
        {
            offSurf_ = nullptr;
            ReleaseOffscreen();
            return false;
        }
        offW_ = w, offH_ = h;
        return true;
    }

    // Screen-space draw: each vertex is projected here (the scene's view * projection onto the back buffer)
    // and drawn as a pre-transformed (XYZRHW) triangle, the same kind of draw the mask's sprites make. The
    // game's transforms and viewport are never touched; only the few states set here are saved and put back.
    void WorldRingRenderer::DrawFront(void)
    {
        // The scene's depth buffer is held only until here, every way out.
        struct DepthRelease
        {
            WorldRingRenderer* self;
            ~DepthRelease() { self->ReleaseSceneDepth(); }
        } depthRelease{this};
        if (!renderprobe::Active(enabled_, faulted_, g_ring == this) || device_ == nullptr || ctx_ == nullptr || drawing_)
            return;
        // A plugin copies the scene, so the ring and quest pins drawn in the 3D pass would never show: build them
        // here as their own batch (world space), drawn over the finished scene.
        static std::vector<Vertex> ringTris;
        static std::vector<SpriteTri> pinTris;
        ringTris.clear();
        pinTris.clear();
        if (sceneCopied_ && ctx_->ring.want)
        {
            g_capture = &ringTris;
            DrawRing();
            g_capture = nullptr;
        }
        if (sceneCopied_ && ctx_->questPins.want)
        {
            // The same camera-facing square DrawQuestPins makes, as two textured triangles.
            const auto& cv = ctx_->camera.view;
            const float rx = cv._11, ry = cv._21, rz = cv._31, ux = cv._12, uy = cv._22, uz = cv._32;
            for (const auto& pin : ctx_->questPins.pins)
            {
                if (pin.tex == nullptr || pin.height < 0.05f)
                    continue;
                const float hw = pin.height * 0.5f, h = pin.height;
                const TVert bl{pin.x - rx * hw, pin.y - ry * hw, pin.z - rz * hw, 0xFFFFFFFFu, 0, 1};
                const TVert br{pin.x + rx * hw, pin.y + ry * hw, pin.z + rz * hw, 0xFFFFFFFFu, 1, 1};
                const TVert tr{br.x + ux * h, br.y + uy * h, br.z + uz * h, 0xFFFFFFFFu, 1, 0};
                const TVert tl{bl.x + ux * h, bl.y + uy * h, bl.z + uz * h, 0xFFFFFFFFu, 0, 0};
                pinTris.push_back({bl, br, tr, pin.tex, 0, 0});
                pinTris.push_back({bl, tr, tl, pin.tex, 0, 0});
            }
        }
        // Nameplates too: two textured triangles per world quad (corners top-left, top-right, bottom-right, bottom-left).
        static std::vector<SpriteTri> plateTris;
        plateTris.clear();
        if (sceneCopied_ && ctx_->worldSprites.want)
        {
            for (const auto& sp : ctx_->worldSprites.sprites)
            {
                if (sp.tex == nullptr)
                    continue;
                const auto& c = sp.corner;
                const TVert tl{c[0][0], c[0][1], c[0][2], sp.color, 0, 0};
                const TVert tr{c[1][0], c[1][1], c[1][2], sp.color, sp.u1, 0};
                const TVert br{c[2][0], c[2][1], c[2][2], sp.color, sp.u1, sp.v1};
                const TVert bl{c[3][0], c[3][1], c[3][2], sp.color, 0, sp.v1};
                plateTris.push_back({tl, tr, br, sp.tex, 0, 0});
                plateTris.push_back({tl, br, bl, sp.tex, 0, 0});
            }
        }
        if (g_frontFrame != ctx_->camera.frame)
        {
            g_front.clear();
            g_texFront.clear();
        }
        if (g_front.empty() && g_texFront.empty() && ringTris.empty() && pinTris.empty() && plateTris.empty())
            return;
        ProbeScope timing(profiling_, probe_, renderprobe::Front, ctx_->camera.frame);
        float W = 0, H = 0;
        IDirect3DSurface8* rt = nullptr;
        if (SUCCEEDED(device_->GetRenderTarget(&rt)) && rt != nullptr)
        {
            D3DSURFACE_DESC d{};
            if (SUCCEEDED(rt->GetDesc(&d)))
                W = static_cast<float>(d.Width), H = static_cast<float>(d.Height);
            rt->Release();
        }
        if (W < 16 || H < 16)
        {
            g_front.clear();
            g_texFront.clear();
            return;
        }
        // Depth-test the ring and pins by drawing them offscreen against the scene's own depth buffer: the one bound
        // now is the screen's, which holds nothing of the scene. Needs that buffer from this frame's scene pass, not
        // multisampled (a multisampled target can't be blended back as a texture), and the offscreen target.
        bool offscreen = false;
        if (!ringTris.empty() || !pinTris.empty() || !plateTris.empty())
        {
            const char* why = nullptr;
            if (sceneDepth_ == nullptr)
                why = "no scene depth buffer this frame";
            else if (sceneDepthMs_ != D3DMULTISAMPLE_NONE)
                why = "the scene depth buffer is multisampled";
            else if (!EnsureOffscreen(sceneDepthW_, sceneDepthH_))
                why = "the offscreen target could not be made";
            offscreen = why == nullptr;
            char note[256];
            ::sprintf_s(note, "Ring, quest pins and nameplates over the scene: screen %ux%u, scene depth %ux%u: %s%s.",
                static_cast<unsigned>(W), static_cast<unsigned>(H), sceneDepthW_, sceneDepthH_,
                offscreen ? "drawn offscreen against the scene's depth, then blended on" : "not depth-tested, ",
                offscreen ? "" : why);
            if (frontDepthNote_ != note)
            {
                frontDepthNote_ = note;
                NoteRing(ctx_, note, false);
            }
        }
        struct Rhw
        {
            float x, y, z, rhw;
            D3DCOLOR color;
        };
        static std::vector<Rhw> out;
        out.clear();
        const auto& v = ctx_->camera.view;
        const auto& p = ctx_->camera.proj;
        // World point -> screen pixel. With depth, z and rhw are the point's own (z/w, 1/w) so the depth test and
        // texture perspective are right; without, z 0 and rhw 1 as before (no depth test there).
        auto toScreen = [&](float x, float y, float z, bool depth, float& sx, float& sy, float& sz, float& rhw) -> bool {
            const float vx = x * v._11 + y * v._21 + z * v._31 + v._41;
            const float vy = x * v._12 + y * v._22 + z * v._32 + v._42;
            const float vz = x * v._13 + y * v._23 + z * v._33 + v._43;
            const float vw = x * v._14 + y * v._24 + z * v._34 + v._44;
            const float cx = vx * p._11 + vy * p._21 + vz * p._31 + vw * p._41;
            const float cy = vx * p._12 + vy * p._22 + vz * p._32 + vw * p._42;
            const float cz = vx * p._13 + vy * p._23 + vz * p._33 + vw * p._43;
            const float cw = vx * p._14 + vy * p._24 + vz * p._34 + vw * p._44;
            if (cw <= 0.01f)
                return false; // behind the camera
            const float nx = cx / cw, ny = cy / cw;
            if (std::abs(nx) > 8.0f || std::abs(ny) > 8.0f)
                return false;
            sx = (nx + 1.0f) * 0.5f * W - 0.5f, sy = (1.0f - ny) * 0.5f * H - 0.5f;
            sz  = depth ? std::clamp(cz / cw, 0.0f, 1.0f) : 0.0f;
            rhw = depth ? 1.0f / cw : 1.0f;
            return true;
        };
        auto project = [&](const Vertex& in, Rhw& o, bool depth = false) -> bool {
            o.color = in.color;
            return toScreen(in.x, in.y, in.z, depth, o.x, o.y, o.z, o.rhw);
        };
        for (size_t i = 0; i + 2 < g_front.size(); i += 3)
        {
            Rhw t[3];
            if (project(g_front[i], t[0]) && project(g_front[i + 1], t[1]) && project(g_front[i + 2], t[2]))
                out.insert(out.end(), t, t + 3);
        }
        g_front.clear();
        const bool plain     = !out.empty();
        const bool textured  = !g_texFront.empty();
        if (!plain && !textured && ringTris.empty() && pinTris.empty() && plateTris.empty())
            return;

        drawing_ = true;
        // Save exactly what we change.
        DWORD vs = 0, ps = 0;
        device_->GetVertexShader(&vs);
        device_->GetPixelShader(&ps);
        IDirect3DBaseTexture8* tex0 = nullptr;
        device_->GetTexture(0, &tex0);
        // DrawPrimitiveUP sets stream 0 to NULL in D3D8. This can run inside the game's own draw call (the mask's
        // pre-draw hook), so the game's vertex buffer has to be put back or that pending draw runs with none.
        IDirect3DVertexBuffer8* vb0 = nullptr;
        UINT vb0Stride              = 0;
        device_->GetStreamSource(0, &vb0, &vb0Stride);
        const D3DRENDERSTATETYPE rsKeys[] = {D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_ALPHATESTENABLE,
            D3DRS_CULLMODE, D3DRS_LIGHTING, D3DRS_FOGENABLE, D3DRS_STENCILENABLE, D3DRS_COLORWRITEENABLE, D3DRS_ZFUNC, D3DRS_ZBIAS};
        DWORD rs[std::size(rsKeys)]{};
        for (size_t i = 0; i < std::size(rsKeys); ++i)
            device_->GetRenderState(rsKeys[i], &rs[i]);
        const D3DTEXTURESTAGESTATETYPE tsKeys[] = {D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_COLORARG2, D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1, D3DTSS_ALPHAARG2, D3DTSS_ADDRESSU, D3DTSS_ADDRESSV,
            D3DTSS_MAGFILTER, D3DTSS_MINFILTER, D3DTSS_MIPFILTER};
        // Stage 1 (and 2, which ends the chain) take part only in the nameplates' masked draw.
        const D3DTEXTURESTAGESTATETYPE ts1Keys[] = {D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1, D3DTSS_ALPHAARG2,
            D3DTSS_TEXCOORDINDEX, D3DTSS_ADDRESSU, D3DTSS_ADDRESSV, D3DTSS_MAGFILTER, D3DTSS_MINFILTER, D3DTSS_MIPFILTER};
        DWORD ts0[std::size(tsKeys)]{}, ts1[std::size(ts1Keys)]{}, ts0Index = 0, ts2Color = 0, ts2Alpha = 0;
        for (size_t i = 0; i < std::size(tsKeys); ++i)
            device_->GetTextureStageState(0, tsKeys[i], &ts0[i]);
        for (size_t i = 0; i < std::size(ts1Keys); ++i)
            device_->GetTextureStageState(1, ts1Keys[i], &ts1[i]);
        device_->GetTextureStageState(0, D3DTSS_TEXCOORDINDEX, &ts0Index);
        device_->GetTextureStageState(2, D3DTSS_COLOROP, &ts2Color);
        device_->GetTextureStageState(2, D3DTSS_ALPHAOP, &ts2Alpha);
        IDirect3DBaseTexture8* tex1 = nullptr;
        device_->GetTexture(1, &tex1);

        device_->SetPixelShader(0);
        device_->SetTexture(0, nullptr);
        device_->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        device_->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        device_->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        device_->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        device_->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device_->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device_->SetRenderState(D3DRS_LIGHTING, FALSE);
        device_->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device_->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        device_->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0F);
        auto drawPlain = [&](const std::vector<Rhw>& tris) {
            device_->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
            device_->SetTexture(0, nullptr);
            device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
            device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
            device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
            constexpr size_t kChunk = 3 * 8000;
            for (size_t i = 0; i < tris.size(); i += kChunk)
            {
                const size_t cnt = std::min(kChunk, tris.size() - i);
                device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(cnt / 3), &tris[i], sizeof(Rhw));
            }
        };
        struct RhwT
        {
            float x, y, z, rhw;
            D3DCOLOR color;
            float u, v;
        };
        auto drawTex = [&](const std::vector<SpriteTri>& list, bool depth) {
            device_->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
            device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
            device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            device_->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
            device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
            device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            device_->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
            IDirect3DTexture8* bound = nullptr;
            int blend = -1, wrap = -1;
            auto projectT = [&](const TVert& in, RhwT& o) -> bool {
                o.color = in.color, o.u = in.u, o.v = in.v;
                return toScreen(in.x, in.y, in.z, depth, o.x, o.y, o.z, o.rhw);
            };
            for (const SpriteTri& tri : list)
            {
                RhwT q[3];
                if (!projectT(tri.a, q[0]) || !projectT(tri.b, q[1]) || !projectT(tri.c, q[2]) || tri.tex == nullptr)
                    continue;
                if (tri.tex != bound)
                {
                    device_->SetTexture(0, tri.tex);
                    bound = tri.tex;
                }
                if (static_cast<int>(tri.additive) != blend)
                {
                    device_->SetRenderState(D3DRS_DESTBLEND, tri.additive != 0 ? D3DBLEND_ONE : D3DBLEND_INVSRCALPHA);
                    blend = tri.additive;
                }
                if (static_cast<int>(tri.wrap) != wrap)
                {
                    const DWORD addr = tri.wrap != 0 ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP;
                    device_->SetTextureStageState(0, D3DTSS_ADDRESSU, addr);
                    device_->SetTextureStageState(0, D3DTSS_ADDRESSV, addr);
                    wrap = tri.wrap;
                }
                device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, q, sizeof(RhwT));
            }
        };
        if (plain)
            drawPlain(out);
        if (textured)
            drawTex(g_texFront, false);
        g_texFront.clear();

        // The ring and quest pins (scene copier loaded). Offscreen: depth-tested like the 3D pass (the scene's depth
        // function, no depth write; the ring with a small bias against the ground, the pins with none), then the
        // target is blended onto the screen. Otherwise straight onto the screen with no depth test.
        static std::vector<Rhw> ringOut;
        auto drawRingAndPins = [&](bool depth) {
            ringOut.clear();
            for (size_t i = 0; i + 2 < ringTris.size(); i += 3)
            {
                Rhw t[3];
                if (project(ringTris[i], t[0], depth) && project(ringTris[i + 1], t[1], depth) && project(ringTris[i + 2], t[2], depth))
                    ringOut.insert(ringOut.end(), t, t + 3);
            }
            device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            device_->SetRenderState(D3DRS_ZENABLE, depth ? D3DZB_TRUE : D3DZB_FALSE);
            if (depth)
                device_->SetRenderState(D3DRS_ZFUNC, ctx_->camera.zFunc);
            if (!ringOut.empty())
            {
                device_->SetRenderState(D3DRS_ZBIAS, depth ? 4 : 0);
                drawPlain(ringOut);
                ctx_->ring.drawnFrame = ctx_->camera.frame; // the target module drops its dotted fallback
            }
            if (!pinTris.empty())
            {
                device_->SetRenderState(D3DRS_ZBIAS, 0);
                drawTex(pinTris, depth);
            }
            device_->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        };
        // Nameplates. Text shrunk from the scene's size would blur, so offscreen they draw only as a visibility
        // mask (white where the scene's depth lets them show); the text itself draws at the screen's own pixels,
        // its alpha multiplied by that mask in a second texture stage.
        static std::vector<Rhw> plateMask;
        auto drawPlateMask = [&]() {
            plateMask.clear();
            auto corner = [&](const TVert& in, Rhw& o) {
                o.color = 0xFFFFFFFFu;
                return toScreen(in.x, in.y, in.z, true, o.x, o.y, o.z, o.rhw);
            };
            for (const SpriteTri& tri : plateTris)
            {
                Rhw t[3];
                if (corner(tri.a, t[0]) && corner(tri.b, t[1]) && corner(tri.c, t[2]))
                    plateMask.insert(plateMask.end(), t, t + 3);
            }
            device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
            device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ZERO);
            device_->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
            device_->SetRenderState(D3DRS_ZFUNC, ctx_->camera.zFunc);
            device_->SetRenderState(D3DRS_ZBIAS, 0);
            if (!plateMask.empty())
                drawPlain(plateMask);
            device_->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        };
        auto drawPlates = [&](bool masked) {
            device_->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
            device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            device_->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
            device_->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
            device_->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
            if (!masked)
            {
                drawTex(plateTris, false);
                return;
            }
            struct RhwT2
            {
                float x, y, z, rhw;
                D3DCOLOR color;
                float u, v, mu, mv;
            };
            device_->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX2);
            device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
            device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            device_->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
            device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
            device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            device_->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
            device_->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
            device_->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
            device_->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
            device_->SetTexture(1, offTex_);
            device_->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
            device_->SetTextureStageState(1, D3DTSS_COLORARG1, D3DTA_CURRENT);
            device_->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
            device_->SetTextureStageState(1, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            device_->SetTextureStageState(1, D3DTSS_ALPHAARG2, D3DTA_CURRENT);
            device_->SetTextureStageState(1, D3DTSS_TEXCOORDINDEX, 1);
            device_->SetTextureStageState(1, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
            device_->SetTextureStageState(1, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
            device_->SetTextureStageState(1, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
            device_->SetTextureStageState(1, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
            device_->SetTextureStageState(1, D3DTSS_MIPFILTER, D3DTEXF_NONE);
            device_->SetTextureStageState(2, D3DTSS_COLOROP, D3DTOP_DISABLE);
            device_->SetTextureStageState(2, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
            auto corner = [&](const TVert& in, RhwT2& o) -> bool {
                o.color = in.color, o.u = in.u, o.v = in.v;
                if (!toScreen(in.x, in.y, in.z, false, o.x, o.y, o.z, o.rhw))
                    return false;
                o.mu = (o.x + 0.5f) / W, o.mv = (o.y + 0.5f) / H; // the same spot in the mask
                return true;
            };
            IDirect3DTexture8* bound = nullptr;
            for (const SpriteTri& tri : plateTris)
            {
                RhwT2 q[3];
                if (!corner(tri.a, q[0]) || !corner(tri.b, q[1]) || !corner(tri.c, q[2]))
                    continue;
                if (tri.tex != bound)
                {
                    device_->SetTexture(0, tri.tex);
                    bound = tri.tex;
                }
                device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, q, sizeof(RhwT2));
            }
            device_->SetTexture(1, nullptr);
            device_->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
            device_->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
            device_->SetTexture(0, nullptr);
        };

        bool ringDone   = ringTris.empty() && pinTris.empty();
        bool platesDone = plateTris.empty();
        if (offscreen)
        {
            IDirect3DSurface8* rt0 = nullptr;
            IDirect3DSurface8* zs0 = nullptr;
            D3DVIEWPORT8 vp0{};
            device_->GetRenderTarget(&rt0);
            device_->GetDepthStencilSurface(&zs0);
            device_->GetViewport(&vp0);
            const float sw = W, sh = H;
            auto intoOffscreen = [&]() -> bool {
                if (rt0 == nullptr || FAILED(device_->SetRenderTarget(offSurf_, sceneDepth_)))
                    return false;
                device_->Clear(0, nullptr, D3DCLEAR_TARGET, 0x00000000u, 1.0f, 0);
                W = static_cast<float>(offW_), H = static_cast<float>(offH_); // project into the scene's pixels
                return true;
            };
            auto backToScreen = [&]() {
                W = sw, H = sh;
                device_->SetRenderTarget(rt0, zs0); // back to the screen (and its depth)
                device_->SetViewport(&vp0);
            };
            if (!ringDone && intoOffscreen())
            {
                drawRingAndPins(true);
                backToScreen();
                // Blend the target over the whole screen, stretched as the game stretches the scene. Its colour went
                // in already multiplied by alpha, so it goes on with ONE / INVSRCALPHA.
                const RhwT quad[6] = {
                    {-0.5f, -0.5f, 0, 1, 0xFFFFFFFFu, 0, 0}, {W - 0.5f, -0.5f, 0, 1, 0xFFFFFFFFu, 1, 0}, {W - 0.5f, H - 0.5f, 0, 1, 0xFFFFFFFFu, 1, 1},
                    {-0.5f, -0.5f, 0, 1, 0xFFFFFFFFu, 0, 0}, {W - 0.5f, H - 0.5f, 0, 1, 0xFFFFFFFFu, 1, 1}, {-0.5f, H - 0.5f, 0, 1, 0xFFFFFFFFu, 0, 1},
                };
                device_->SetVertexShader(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
                device_->SetTexture(0, offTex_);
                device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
                device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
                device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
                device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
                device_->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
                device_->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
                device_->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
                device_->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
                device_->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
                device_->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
                device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
                device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
                device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, quad, sizeof(RhwT));
                device_->SetTexture(0, nullptr);
                ringDone = true;
            }
            if (!platesDone && intoOffscreen())
            {
                drawPlateMask();
                backToScreen();
                drawPlates(true);
                platesDone = true;
            }
            if (rt0 != nullptr)
                rt0->Release();
            if (zs0 != nullptr)
                zs0->Release();
        }
        if (!ringDone)
            drawRingAndPins(false);
        if (!platesDone)
            drawPlates(false);

        // Put it all back.
        for (size_t i = 0; i < std::size(rsKeys); ++i)
            device_->SetRenderState(rsKeys[i], rs[i]);
        for (size_t i = 0; i < std::size(tsKeys); ++i)
            device_->SetTextureStageState(0, tsKeys[i], ts0[i]);
        for (size_t i = 0; i < std::size(ts1Keys); ++i)
            device_->SetTextureStageState(1, ts1Keys[i], ts1[i]);
        device_->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, ts0Index);
        device_->SetTextureStageState(2, D3DTSS_COLOROP, ts2Color);
        device_->SetTextureStageState(2, D3DTSS_ALPHAOP, ts2Alpha);
        device_->SetTexture(1, tex1);
        if (tex1 != nullptr)
            tex1->Release();
        device_->SetTexture(0, tex0);
        if (tex0 != nullptr)
            tex0->Release();
        device_->SetStreamSource(0, vb0, vb0Stride);
        if (vb0 != nullptr)
            vb0->Release();
        device_->SetPixelShader(ps);
        device_->SetVertexShader(vs);
        drawing_ = false;
    }

    void WorldRingRenderer::SetupStates(void)
    {
        const auto& cam = ctx_->camera;
        D3DMATRIX world{};
        world._11 = world._22 = world._33 = world._44 = 1.0f;
        device_->SetTransform(D3DTS_WORLD, &world);
        device_->SetTransform(D3DTS_VIEW, &cam.view);
        device_->SetTransform(D3DTS_PROJECTION, &cam.proj);
        device_->SetVertexShader(kFvf);
        device_->SetPixelShader(0);
        device_->SetTexture(0, nullptr);
        device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        device_->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        device_->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        device_->SetRenderState(D3DRS_LIGHTING, FALSE);
        device_->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device_->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
        device_->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device_->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        device_->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        device_->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0F);
        // Depth: test against the scene (the mob and terrain hide the ring), never write.
        device_->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        device_->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device_->SetRenderState(D3DRS_ZFUNC, cam.zFunc);
        device_->SetRenderState(D3DRS_ZBIAS, 4);
    }

    // A camera-facing square above each quest NPC. Depth test is the scene's, and ZBIAS stays 0 so a
    // wall in front of the NPC hides the pin instead of the pin poking through it.
    void WorldRingRenderer::DrawQuestPins(void)
    {
        const auto& pins = ctx_->questPins.pins;
        if (pins.empty())
            return;
        const auto& v = ctx_->camera.view;
        const float rx = v._11, ry = v._21, rz = v._31;
        const float ux = v._12, uy = v._22, uz = v._32;
        struct TVert
        {
            float x, y, z;
            D3DCOLOR color;
            float u, v;
        };
        const D3DCOLOR white    = 0xFFFFFFFFu;
        device_->SetVertexShader(kTexFvf);
        device_->SetRenderState(D3DRS_ZBIAS, 0);
        device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        device_->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        IDirect3DTexture8* bound = nullptr;
        for (const auto& pin : pins)
        {
            if (pin.tex == nullptr || pin.height < 0.05f)
                continue;
            if (pin.tex != bound)
            {
                device_->SetTexture(0, pin.tex);
                bound = pin.tex;
            }
            const float hw = pin.height * 0.5f;
            const float h  = pin.height;
            const TVert q[6] = {
                {pin.x - rx * hw, pin.y - ry * hw, pin.z - rz * hw, white, 0, 1},
                {pin.x + rx * hw, pin.y + ry * hw, pin.z + rz * hw, white, 1, 1},
                {pin.x + rx * hw + ux * h, pin.y + ry * hw + uy * h, pin.z + rz * hw + uz * h, white, 1, 0},
                {pin.x - rx * hw, pin.y - ry * hw, pin.z - rz * hw, white, 0, 1},
                {pin.x + rx * hw + ux * h, pin.y + ry * hw + uy * h, pin.z + rz * hw + uz * h, white, 1, 0},
                {pin.x - rx * hw + ux * h, pin.y - ry * hw + uy * h, pin.z - rz * hw + uz * h, white, 0, 0},
            };
            device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, q, sizeof(TVert));
        }
        device_->SetTexture(0, nullptr);
        device_->SetVertexShader(kFvf);
    }

    // Nameplates as world quads. Same states as the quest pins (scene depth test, no depth write, ZBIAS 0), with
    // linear filtering and clamped edges so the text stays clean at its own pixel size.
    void WorldRingRenderer::DrawWorldSprites(void)
    {
        const auto& list = ctx_->worldSprites.sprites;
        if (list.empty())
            return;
        struct TVert
        {
            float x, y, z;
            D3DCOLOR color;
            float u, v;
        };
        device_->SetVertexShader(kTexFvf);
        device_->SetRenderState(D3DRS_ZBIAS, 0);
        device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        device_->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        device_->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
        device_->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
        device_->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
        device_->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
        device_->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
        IDirect3DTexture8* bound = nullptr;
        for (const auto& s : list)
        {
            if (s.tex == nullptr)
                continue;
            if (s.tex != bound)
            {
                device_->SetTexture(0, s.tex);
                bound = s.tex;
            }
            const auto& c = s.corner;
            const TVert q[6] = {
                {c[0][0], c[0][1], c[0][2], s.color, 0, 0},
                {c[1][0], c[1][1], c[1][2], s.color, s.u1, 0},
                {c[2][0], c[2][1], c[2][2], s.color, s.u1, s.v1},
                {c[0][0], c[0][1], c[0][2], s.color, 0, 0},
                {c[2][0], c[2][1], c[2][2], s.color, s.u1, s.v1},
                {c[3][0], c[3][1], c[3][2], s.color, 0, s.v1},
            };
            device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, q, sizeof(TVert));
        }
        device_->SetTexture(0, nullptr);
        device_->SetVertexShader(kFvf);
    }

    void WorldRingRenderer::DrawRing(void)
    {
        const auto& ring = ctx_->ring;
        // Game world: up is -Y, so lift the ring a little off the ground to avoid z-fighting.
        const float cx = ring.x, cy = ring.y - 0.04f, cz = ring.z;
        const float r  = std::max(0.3f, ring.radius);

        if (ring.style == 2) // classic: the original wide band + arrowhead
        {
            const float band  = std::max(0.10f, r * 0.13f); // solid width
            const float soft  = band * 0.45f;               // feathered edges
            const float rIn   = r - band * 0.5f, rOut = r + band * 0.5f;
            const D3DCOLOR solid = Argb(ring.color, 0.85f), clear = Argb(ring.color, 0.0f);
            const float radii[4]     = {std::max(0.01f, rIn - soft), rIn, rOut, rOut + soft};
            const D3DCOLOR colors[4] = {clear, solid, solid, clear};
            for (int b = 0; b < 3; ++b)
                Strip(cx, cy, cz, radii[b], radii[b + 1], 0.0f, kTwoPi, colors[b], colors[b + 1]);
            if (ring.arrow)
            {
                const float fx = std::cos(ring.yaw), fz = -std::sin(ring.yaw);
                const float tx = -fz, tz = fx; // tangent
                const float base = rOut - band * 0.2f, tip = rOut + band * 2.2f, half = band * 1.6f;
                const Vertex tri[3] = {
                    {cx + fx * tip, cy, cz + fz * tip, solid},
                    {cx + fx * base + tx * half, cy, cz + fz * base + tz * half, solid},
                    {cx + fx * base - tx * half, cy, cz + fz * base - tz * half, solid},
                };
                if (g_capture != nullptr)
                    g_capture->insert(g_capture->end(), tri, tri + 3);
                else
                    device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, tri, sizeof(Vertex));
            }
            return;
        }

        // Ember ring (incoming/ember_dock3 WIRING.md T1-T7). Widths are screen px converted to world
        // units at the target (ring.pxWorld = yalms per screen pixel), so lines keep their thickness.
        const float px    = std::max(0.002f, ring.pxWorld);
        const float face  = -ring.yaw;               // angle of the facing direction in (X, Z) ring space
        const float notch = ring.notch;
        const float a0 = face + notch, a1 = face + kTwoPi - notch;
        const float alpha = std::clamp(ring.alpha, 0.0f, 1.0f);
        const float core  = ring.lineWidth * px * 0.5f; // half width
        auto glowLine = [&](float rc, float b0, float b1, const Rgba& c, float coreHalf, float a) {
            for (int i = ring.glowPasses; i >= 1; --i) // wide and faint -> narrow
            {
                const float hw = coreHalf + static_cast<float>(i) * ring.glowStep * px * 0.5f;
                const float ga = a * ring.glowAlpha / static_cast<float>(i) * 0.35f;
                Strip(cx, cy, cz, std::max(0.0f, rc - hw), rc, b0, b1, Argb(c, 0.0f), Argb(c, ga));
                Strip(cx, cy, cz, rc, rc + hw, b0, b1, Argb(c, ga), Argb(c, 0.0f));
            }
            Strip(cx, cy, cz, std::max(0.0f, rc - coreHalf), rc + coreHalf, b0, b1, Argb(c, a), Argb(c, a));
        };
        // Inner fill, very faint.
        Disk(cx, cy, cz, r, Argb(ring.color, ring.innerAlpha * alpha));
        // TP move / cast pulse: two staggered waves growing out from the ring.
        if (ring.pulseAge >= 0.0f)
            for (int k = 0; k < 2; ++k)
            {
                const float ph = std::fmod(ring.pulseAge * ring.pulseHz + static_cast<float>(k) * 0.5f, 1.0f);
                Strip(cx, cy, cz, r * (1.0f + ph * ring.pulseGrow) - px, r * (1.0f + ph * ring.pulseGrow) + px, 0.0f, kTwoPi,
                    Argb(ring.color, (1.0f - ph) * 0.6f * alpha), Argb(ring.color, (1.0f - ph) * 0.6f * alpha));
            }
        if (ring.style == 1)
        {
            // HP arc: dark track over the notched arc, the claim colour over hp, a fading ivory segment
            // for the HP just lost, an ivory end cap.
            const Rgba trackCol{0.04f, 0.05f, 0.09f, 1.0f};
            const float tw = ring.trackWidth * px * 0.5f;
            Strip(cx, cy, cz, r - tw, r + tw, a0, a1, Argb(trackCol, 0.59f * alpha), Argb(trackCol, 0.59f * alpha));
            const float span = a1 - a0;
            const float hp   = std::clamp(ring.hp, 0.0f, 1.0f), ghost = std::clamp(ring.hpGhost, hp, 1.0f);
            if (ghost > hp && ring.ghostAlpha > 0.0f)
                Strip(cx, cy, cz, r - tw, r + tw, a0 + span * hp, a0 + span * ghost, Argb(Rgba{0.95f, 0.91f, 0.85f, 1}, 0.35f * ring.ghostAlpha * alpha),
                    Argb(Rgba{0.95f, 0.91f, 0.85f, 1}, 0.35f * ring.ghostAlpha * alpha));
            if (hp > 0.0f)
            {
                glowLine(r, a0, a0 + span * hp, ring.color, ring.arcWidth * px * 0.5f, alpha);
                Strip(cx, cy, cz, r * 0.99f - px * 0.5f, r * 0.99f + px * 0.5f, a0, a0 + span * hp, Argb(Rgba{1.0f, 0.86f, 0.75f, 1}, 0.43f * alpha),
                    Argb(Rgba{1.0f, 0.86f, 0.75f, 1}, 0.43f * alpha));
                const float ea = a0 + span * hp;
                Disk(cx + std::cos(ea) * r, cy, cz + std::sin(ea) * r, 3.5f * px, Argb(Rgba{0.95f, 0.91f, 0.85f, 1}, alpha));
            }
            // Distance tick at angle pi (screen-left side of the ring).
            Strip(cx, cy, cz, r, r * 1.14f, kPi - 0.5f * px / r * 2.0f, kPi + 0.5f * px / r * 2.0f, Argb(ring.tickColor, alpha), Argb(ring.tickColor, alpha));
        }
        else
            glowLine(r, a0, a1, ring.color, core, alpha);

        // Rear arc (sneak attack zone), just inside the ring.
        if (ring.rear)
        {
            const float ra = std::clamp(ring.rearAlpha * (ring.rearIn ? ring.rearBoost : 1.0f), 0.0f, 1.0f) * alpha;
            glowLine(r * 0.95f, face + kPi - ring.rearArc, face + kPi + ring.rearArc, ring.color, 0.75f * px, ra);
        }

        // Chevron in the notch: base on the ring, tip outside, notched back.
        if (ring.arrow)
        {
            const float ux = std::cos(face), uz = std::sin(face), tx = -uz, tz = ux;
            const float L = ring.chevronLen * r, W = ring.chevronWidth * r;
            const D3DCOLOR c = Argb(ring.color, alpha);
            const Vertex tip{cx + ux * (r + L), cy, cz + uz * (r + L), c};
            const Vertex b1{cx + ux * r + tx * W, cy, cz + uz * r + tz * W, c};
            const Vertex b2{cx + ux * r - tx * W, cy, cz + uz * r - tz * W, c};
            const Vertex mid{cx + ux * (r + L * 0.35f), cy, cz + uz * (r + L * 0.35f), c};
            const Vertex tris[6] = {b1, tip, mid, mid, tip, b2};
            if (g_capture != nullptr)
                g_capture->insert(g_capture->end(), tris, tris + 6);
            else
                device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, tris, sizeof(Vertex));
        }
    }

    // Utsusemi shadows and Blink (incoming ember_dock_wiring WIRING.md U3, U7, K3, D2-D6), drawn in the 3D
    // scene. Every primitive is sorted into a BACK batch (depth-tested, so your character hides it) or a
    // FRONT batch (no depth test, always over your character) by which side of your body it is on, seen
    // from the camera; pieces near the sides go into both with complementary alpha. This works whether the
    // game draws your character before or after this pass. Sizes in px are 1080p screen pixels at the
    // player's distance, converted with pw (yalms per pixel).
    void WorldRingRenderer::DrawShadows(void)
    {
        // The FRONT batches collect every character's front pieces for DrawFront.
        g_front.clear();
        g_texFront.clear();
        g_frontFrame = ctx_->camera.frame;
        if (ctx_->shadows.want)
            DrawShadowsOf(ctx_->shadows);
        for (const WorldShadows& m : ctx_->partyShadows)
            DrawShadowsOf(m);
    }

    void WorldRingRenderer::DrawShadowsOf(const WorldShadows& sh)
    {
        const auto& v   = ctx_->camera.view;
        struct V3
        {
            float x, y, z;
        };
        auto add   = [](V3 a, V3 b) { return V3{a.x + b.x, a.y + b.y, a.z + b.z}; };
        auto sub   = [](V3 a, V3 b) { return V3{a.x - b.x, a.y - b.y, a.z - b.z}; };
        auto mul   = [](V3 a, float k) { return V3{a.x * k, a.y * k, a.z * k}; };
        auto dot3  = [](V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
        auto cross = [](V3 a, V3 b) { return V3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
        auto len   = [](V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); };
        auto norm  = [&](V3 a) { const float l = len(a); return l > 1e-5f ? mul(a, 1.0f / l) : V3{0, 0, 0}; };
        // Camera axes and position from the view matrix (rows of its rotation part).
        const V3 camR{v._11, v._21, v._31}, camU{v._12, v._22, v._32};
        V3 camF{v._13, v._23, v._33};
        const V3 camPos = mul(add(add(mul(camR, v._41), mul(camU, v._42)), mul(camF, v._43)), -1.0f);
        const V3 up{0, -1, 0}; // game world: up is -Y
        const V3 feet{sh.x, sh.y - 0.04f, sh.z};
        const V3 chest = add(feet, mul(up, 0.55f * sh.height));
        if (dot3(sub(chest, camPos), camF) < 0.0f) // forward must point from the camera towards you
            camF = mul(camF, -1.0f);
        const float projY = std::abs(ctx_->camera.proj._22) > 0.01f ? std::abs(ctx_->camera.proj._22) : 1.0f;
        const float pw    = 2.0f * len(sub(chest, camPos)) / (projY * 1080.0f);
        const float h     = sh.height * sh.size * sh.outScale;
        const float A     = std::clamp(sh.opacity * sh.outA, 0.0f, 1.0f);
        const Rgba hot{1.0f, 0.47f, 0.24f, 1}, ivory{0.95f, 0.91f, 0.85f, 1}, grey{0.55f, 0.58f, 0.66f, 1}, dark{0.06f, 0.07f, 0.11f, 1};
        const Rgba& col = sh.color;
        const int n     = std::max(1, sh.maxShown);

        // --- batches (FRONT is kept for DrawFront, after the scene)
        static std::vector<Vertex> back;
        std::vector<Vertex>& front = g_front;
        back.clear();
        constexpr float kOverlay = -1.0f; // ground / overhead pieces: on top in split mode (D4)
        // Back weight for a point: 0 = in front of your body (towards the camera), 1 = behind it. The
        // anchor is the body axis at the point's own height, never the feet (D2).
        auto backWeight = [&](V3 p, float radius) -> float {
            if (sh.depthMode == 0)
                return 0.0f;
            if (sh.depthMode == 2)
                return 1.0f;
            if (radius < 0.0f)
                return 0.0f;
            const V3 axis{feet.x, p.y, feet.z};
            const float side = dot3(sub(p, axis), camF);
            const float w    = std::max(0.02f, sh.crossfade * std::max(radius, 0.1f));
            const float t    = std::clamp((side + w) / (2.0f * w), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        };
        auto scaled = [](D3DCOLOR c, float k) -> D3DCOLOR {
            const DWORD a = static_cast<DWORD>(std::clamp(static_cast<float>(c >> 24) * k, 0.0f, 255.0f) + 0.5f);
            return (c & 0x00FFFFFFu) | (a << 24);
        };
        auto put = [&](const Vertex& a, const Vertex& b, const Vertex& c, float bw) {
            if (bw > 0.001f)
                back.push_back({a.x, a.y, a.z, scaled(a.color, bw)}), back.push_back({b.x, b.y, b.z, scaled(b.color, bw)}),
                    back.push_back({c.x, c.y, c.z, scaled(c.color, bw)});
            if (bw < 0.999f)
                front.push_back({a.x, a.y, a.z, scaled(a.color, 1.0f - bw)}), front.push_back({b.x, b.y, b.z, scaled(b.color, 1.0f - bw)}),
                    front.push_back({c.x, c.y, c.z, scaled(c.color, 1.0f - bw)});
        };
        auto vx = [](V3 p, D3DCOLOR c) { return Vertex{p.x, p.y, p.z, c}; };

        // --- primitives (radius: orbit radius for the front/back crossfade, or kOverlay)
        auto tri = [&](V3 a, V3 b, V3 c, D3DCOLOR k, float radius) {
            put(vx(a, k), vx(b, k), vx(c, k), backWeight(mul(add(add(a, b), c), 1.0f / 3.0f), radius));
        };
        // Camera-facing line of `wPx` screen pixels.
        auto line = [&](V3 a, V3 b, float wPx, D3DCOLOR k, float radius) {
            const V3 mid = mul(add(a, b), 0.5f);
            const V3 o   = mul(norm(cross(sub(b, a), sub(mid, camPos))), wPx * pw * 0.5f);
            const float bw = backWeight(mid, radius);
            put(vx(add(a, o), k), vx(sub(a, o), k), vx(add(b, o), k), bw);
            put(vx(sub(a, o), k), vx(sub(b, o), k), vx(add(b, o), k), bw);
        };
        auto glowLine = [&](V3 a, V3 b, const Rgba& c, float a0, float radius) {
            if (sh.glow)
                line(a, b, 4.0f, Argb(c, a0 * 0.18f), radius);
            line(a, b, 1.5f, Argb(c, a0), radius);
        };
        // Camera-facing soft dot: centre colour fading to the rim colour (radius r in world units).
        auto dot = [&](V3 p, float r, D3DCOLOR cIn, D3DCOLOR cOut, float radius, int seg = 12) {
            if ((cIn >> 24) == 0 && (cOut >> 24) == 0)
                return;
            const float bw = backWeight(p, radius);
            V3 prev = add(p, mul(camR, r));
            for (int i = 1; i <= seg; ++i)
            {
                const float a = static_cast<float>(i) * kTwoPi / static_cast<float>(seg);
                const V3 cur  = add(p, add(mul(camR, std::cos(a) * r), mul(camU, std::sin(a) * r)));
                put(vx(p, cIn), vx(prev, cOut), vx(cur, cOut), bw);
                prev = cur;
            }
        };
        // Diamond: camera-facing (ground = false) or flat on the ground (ground = true), half size r.
        auto diamond = [&](V3 p, float r, D3DCOLOR k, bool ground) {
            const V3 ax = ground ? V3{r, 0, 0} : mul(camR, r), ay = ground ? V3{0, 0, r} : mul(camU, r);
            tri(add(p, ay), add(p, ax), sub(p, ay), k, kOverlay);
            tri(add(p, ay), sub(p, ax), sub(p, ay), k, kOverlay);
        };
        // Horizontal ring (width in px) around the body axis at centre c; ground rings use kOverlay.
        auto ring = [&](V3 c, float R, float wPx, D3DCOLOR cIn, D3DCOLOR cOut, float radius) {
            constexpr int kSeg = 64;
            const float hw = wPx * pw * 0.5f;
            for (int i = 0; i < kSeg; ++i)
            {
                const float a0 = kTwoPi * static_cast<float>(i) / kSeg, a1 = kTwoPi * static_cast<float>(i + 1) / kSeg;
                const V3 i0 = {c.x + std::cos(a0) * (R - hw), c.y, c.z + std::sin(a0) * (R - hw)}, o0 = {c.x + std::cos(a0) * (R + hw), c.y, c.z + std::sin(a0) * (R + hw)};
                const V3 i1 = {c.x + std::cos(a1) * (R - hw), c.y, c.z + std::sin(a1) * (R - hw)}, o1 = {c.x + std::cos(a1) * (R + hw), c.y, c.z + std::sin(a1) * (R + hw)};
                const float bw = backWeight(mul(add(i0, o1), 0.5f), radius);
                put(vx(i0, cIn), vx(o0, cOut), vx(o1, cOut), bw);
                put(vx(i0, cIn), vx(o1, cOut), vx(i1, cIn), bw);
            }
        };
        // Flat soft disc on the ground (smoke pool).
        auto pool = [&](V3 c, float R, D3DCOLOR k) {
            constexpr int kSeg = 24;
            for (int i = 0; i < kSeg; ++i)
            {
                const float a0 = kTwoPi * static_cast<float>(i) / kSeg, a1 = kTwoPi * static_cast<float>(i + 1) / kSeg;
                tri(c, {c.x + std::cos(a0) * R, c.y, c.z + std::sin(a0) * R}, {c.x + std::cos(a1) * R, c.y, c.z + std::sin(a1) * R}, k, kOverlay);
            }
        };
        // Per-slot state: lit, the one just lost (flash), or empty.
        auto lit  = [&](int k) { return k < sh.count; };
        auto lost = [&](int k) { return k == sh.lostIdx && sh.lostA > 0.0f; };
        const float litA = A * sh.inA;

        // --- K4 order: ground, body volume (Blink), orbiters, overhead
        if (sh.style == 3) // rune ring: a ground circle with one rune per shadow
        {
            const float R = 0.62f * h, rr = 0.09f * h;
            ring(feet, R, 2.0f, Argb(col, 0.55f * A), Argb(col, 0.55f * A), kOverlay);
            if (sh.glow)
                ring(feet, R + 3.5f * pw, 5.0f, Argb(col, 0.15f * A), Argb(col, 0.0f), kOverlay);
            for (int k = 0; k < n; ++k)
            {
                const float a = -kPi * 0.5f + kTwoPi * static_cast<float>(k) / static_cast<float>(n);
                const V3 p    = {feet.x + std::cos(a) * R, feet.y - 0.01f, feet.z + std::sin(a) * R};
                if (lost(k))
                {
                    diamond(p, rr * (1.0f + 0.8f * (1.0f - sh.lostA)), Argb(hot, sh.lostA * A), true);
                    continue;
                }
                diamond(p, rr * 1.2f, Argb(lit(k) ? col : grey, 0.35f * (lit(k) ? litA : A)), true);
                diamond(p, rr, Argb(lit(k) ? col : dark, lit(k) ? litA : 0.7f * A), true);
                if (lit(k))
                    diamond(p, rr * 0.4f, Argb(ivory, litA), true);
            }
        }

        if (sh.blinkA > 0.0f) // Blink shimmer: motes in a body-shaped volume, a faint veil
        {
            const float bh = sh.height * sh.blinkSize, R = 0.34f * bh, k = sh.blinkDissipate;
            const float ripple = sh.blinkRipple >= 0.0f ? 1.0f - sh.blinkRipple : 0.0f; // 1 at the hit -> 0
            const float BA = sh.blinkA;
            // Veil (fades first when dissipating).
            const float veil = sh.veilAlpha * BA * (1.0f - std::min(1.0f, k / 0.375f)) * (1.0f - sh.blinkCondense);
            for (int i = 0; i < 3; ++i)
                dot(add(feet, mul(up, (0.25f + 0.25f * static_cast<float>(i)) * bh)), 0.42f * bh, Argb(sh.blinkColor, veil), Argb(sh.blinkColor, 0.0f), R, 16);
            for (int i = 0; i < sh.blinkMotes; ++i)
            {
                // Fixed pseudo-random body-space offsets per mote.
                auto hash = [](uint32_t x) { x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16; return static_cast<float>(x & 0xFFFFFF) / 16777215.0f; };
                const auto ui = static_cast<uint32_t>(i);
                const float hv = hash(ui * 3 + 1), phi0 = hash(ui * 3 + 2) * kTwoPi, wr = 0.55f + 0.45f * hash(ui * 3 + 3), rate = 1.5f + 3.0f * hash(ui * 7 + 5);
                float r = R * std::sin(kPi * (0.15f + 0.85f * hv)) * wr;
                r *= 1.0f + 0.8f * sh.blinkCondense; // cast: start further out
                r *= 1.0f + 0.5f * k;                // wear-off: spread
                r *= 1.0f + 0.35f * ripple;          // hit: pushed outward
                const float phi = phi0 + sh.blinkTime * 0.4f;
                V3 p = add(feet, add(mul(up, hv * bh + 0.6f * bh * k), V3{std::cos(phi) * r, 0, std::sin(phi) * r}));
                float a = (0.5f + 0.5f * std::sin(sh.blinkTime * rate + phi0)) * BA * (1.0f - k) * (1.0f - sh.blinkCondense * 0.9f);
                a = std::min(1.0f, a * (1.0f + 0.6f * ripple));
                const bool big = (i % 10) == 0;
                const float ms = (big ? 3.0f : 1.8f) * pw * sh.blinkSize;
                dot(p, ms, Argb(big ? sh.blinkAccent : sh.blinkColor, a), Argb(sh.blinkColor, 0.0f), R, 6);
                if (big) // 4-point star
                {
                    const float s = ms * 2.6f;
                    line(sub(p, mul(camR, s)), add(p, mul(camR, s)), 1.0f, Argb(sh.blinkAccent, a * 0.7f), R);
                    line(sub(p, mul(camU, s)), add(p, mul(camU, s)), 1.0f, Argb(sh.blinkAccent, a * 0.7f), R);
                }
            }
            if (sh.blinkFlash > 0.0f)
                dot(chest, 0.6f * bh, Argb(sh.blinkAccent, 0.25f * sh.blinkFlash * BA), Argb(sh.blinkAccent, 0.0f), kOverlay, 20);
            if (ripple > 0.0f) // one faint ivory ellipse at the chest
                ring(chest, R * (1.0f + 0.6f * (1.0f - ripple)), 1.5f, Argb(sh.blinkAccent, 0.35f * ripple * BA), Argb(sh.blinkAccent, 0.35f * ripple * BA), R);
        }

        switch (sh.style)
        {
        case 1: // wisps: baked sprites when the pack is installed, otherwise the mote fallback
        {
            if (TexturedWisps(sh))
                break;
            const float R = 0.5f * h;
            ring(feet, R, 3.0f, Argb(col, 0.43f * A), Argb(col, 0.43f * A), kOverlay);
            for (int k = 0; k < n; ++k)
            {
                const float phi = sh.time + kTwoPi * static_cast<float>(k) / static_cast<float>(n);
                auto at = [&](float a, float r) { return add(chest, V3{std::cos(a) * r, 0, std::sin(a) * r}); };
                if (lost(k))
                {
                    dot(at(phi, R * (1.0f + 0.6f * (1.0f - sh.lostA))), 9.0f * pw * sh.size, Argb(hot, sh.lostA * A), Argb(hot, 0.0f), R);
                    continue;
                }
                if (!lit(k))
                {
                    dot(at(phi, R), 2.5f * pw, Argb(grey, 0.3f * A), Argb(grey, 0.0f), R);
                    continue;
                }
                for (int j = 6; j >= 1; --j) // trail along the past angles
                    dot(at(phi - 0.12f * static_cast<float>(j), R), 2.0f * pw * sh.size, Argb(col, litA * 0.5f * (1.0f - j / 7.0f)), Argb(col, 0.0f), R, 8);
                const V3 p = at(phi, R);
                if (sh.glow) // soft halo in the wisp's own colour (no dark ink ring: it read as a black circle on bright ground)
                {
                    dot(p, 16.0f * pw * sh.size, Argb(col, 0.16f * litA), Argb(col, 0.0f), R, 16);
                    dot(p, 9.0f * pw * sh.size, Argb(col, 0.35f * litA), Argb(col, 0.0f), R, 16);
                }
                dot(p, 5.5f * pw * sh.size, Argb(col, litA), Argb(col, 0.0f), R);
                dot(p, 2.5f * pw * sh.size, Argb(ivory, litA), Argb(ivory, 0.3f * litA), R);
            }
            break;
        }
        case 2: // diamond: a slowly turning octahedron, one side facet per shadow
        {
            const float R = 0.42f * h;
            const V3 top = add(chest, mul(up, 0.62f * h)), bot = add(chest, mul(up, -0.58f * h));
            std::vector<V3> e(static_cast<size_t>(n));
            for (int k = 0; k < n; ++k)
            {
                const float a = sh.time + kTwoPi * static_cast<float>(k) / static_cast<float>(n);
                e[static_cast<size_t>(k)] = add(chest, V3{std::cos(a) * R, 0, std::sin(a) * R});
            }
            const Rgba amber{0.90f, 0.71f, 0.47f, 1};
            for (int k = 0; k < n; ++k) // faint fills, classified by facet centroid
            {
                const V3 a = e[static_cast<size_t>(k)], b = e[static_cast<size_t>((k + 1) % n)];
                if (lit(k) || lost(k))
                {
                    const Rgba& c  = lost(k) ? hot : col;
                    const float fa = lost(k) ? 0.45f * sh.lostA * A : 0.06f * litA;
                    tri(top, a, b, Argb(c, fa), R);
                    tri(bot, a, b, Argb(c, fa), R);
                }
            }
            for (int k = 0; k < n; ++k)
            {
                const int kp     = (k + n - 1) % n;
                const V3 a       = e[static_cast<size_t>(k)], b = e[static_cast<size_t>((k + 1) % n)];
                const bool on    = lit(k), onSide = lit(k) || lit(kp);
                const bool flash = lost(k) || lost(kp);
                if (lost(k))
                    glowLine(a, b, hot, sh.lostA * A, R);
                else if (on)
                    glowLine(a, b, amber, 0.9f * litA, R);
                else
                    line(a, b, 1.0f, Argb(grey, 0.27f * A), R);
                const Rgba& sc = flash ? hot : amber;
                const float sa = flash ? sh.lostA * A : onSide ? 0.9f * litA : 0.0f;
                if (sa > 0.0f)
                    glowLine(top, a, sc, sa, R), glowLine(bot, a, sc, sa, R);
                else
                    line(top, a, 1.0f, Argb(grey, 0.27f * A), R), line(bot, a, 1.0f, Argb(grey, 0.27f * A), R);
            }
            dot(top, 3.0f * pw, Argb(ivory, A), Argb(ivory, 0.4f * A), kOverlay);
            dot(bot, 3.0f * pw, Argb(ivory, A), Argb(ivory, 0.4f * A), R);
            break;
        }
        case 4: // smoke: soft clone columns beside the player, a lost clone disperses
        {
            const float offs[6] = {-0.55f, 0.55f, -1.0f, 1.0f, -1.45f, 1.45f};
            const V3 side = norm(V3{camR.x, 0, camR.z}); // sideways relative to the camera, on the ground
            for (int k = 0; k < std::min(n, 6); ++k)
            {
                const bool gone = lost(k);
                if (!lit(k) && !gone)
                    continue;
                const float spread = gone ? 1.0f + 1.5f * (1.0f - sh.lostA) : 1.0f;
                const float ka     = gone ? sh.lostA * A * 0.8f : litA;
                const V3 base      = add(feet, mul(side, offs[k] * h));
                pool(base, 0.22f * h * spread, Argb(dark, 0.25f * ka));
                constexpr int kPuffs = 14;
                for (int i = 0; i < kPuffs; ++i)
                {
                    const float t  = static_cast<float>(i) / static_cast<float>(kPuffs - 1);
                    const float ph = sh.time * 2.0f + static_cast<float>(i * 7 + k * 13);
                    const V3 jit{std::sin(ph) * 0.05f * h * spread, 0, std::cos(ph * 1.3f) * 0.05f * h * spread};
                    const float r = (0.13f + 0.05f * std::sin(ph * 0.7f)) * h * spread;
                    // The clones stand beside you: classify against your body like the other orbiters.
                    dot(add(add(base, mul(up, (0.08f + 0.8f * t) * h)), jit), r, Argb(col, 0.3f * ka), Argb(col, 0.0f), std::abs(offs[k]) * h);
                }
                dot(add(base, mul(up, 0.95f * h)), 0.12f * h * spread, Argb(dark, 0.45f * ka), Argb(dark, 0.0f), std::abs(offs[k]) * h); // head
            }
            break;
        }
        case 5: // pips: a row of small diamonds above the head
        {
            const V3 anchor  = add(feet, mul(up, 1.18f * sh.height));
            const float step = 24.0f * pw * sh.size, r = 7.0f * pw * sh.size;
            for (int k = 0; k < n; ++k)
            {
                const V3 p = add(anchor, mul(camR, (static_cast<float>(k) - static_cast<float>(n - 1) * 0.5f) * step));
                if (lost(k))
                {
                    diamond(p, r * (1.0f + 0.6f * (1.0f - sh.lostA)), Argb(hot, sh.lostA * A), false);
                    continue;
                }
                if (lit(k) && sh.glow)
                    diamond(p, r * 1.6f, Argb(col, 0.18f * litA), false);
                diamond(p, r, lit(k) ? Argb(col, litA) : Argb(dark, 0.75f * A), false);
                diamond(p, r * 0.45f, lit(k) ? Argb(ivory, litA) : Argb(grey, 0.45f * A), false);
            }
            break;
        }
        default:
            break;
        }

        // --- BACK pass (depth-tested against the scene), then FRONT pass (over everything)
        auto flush = [&](const std::vector<Vertex>& vs) {
            constexpr size_t kChunk = 3 * 8000;
            for (size_t i = 0; i < vs.size(); i += kChunk)
            {
                const size_t cnt = std::min(kChunk, vs.size() - i);
                device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(cnt / 3), &vs[i], sizeof(Vertex));
            }
        };
        device_->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
        flush(back);
        DrawTexShadows(sh);
        // The front batch waits for DrawFront: the game may still draw your character after this pass.
    }

    auto WorldRingRenderer::TexturedWisps(const WorldShadows& sh) -> bool
    {
        if (ctx_ == nullptr || ctx_->textures == nullptr || sh.style != 1)
            return false;
        const int variant = std::clamp(sh.variant, 0, 3);
        return ctx_->textures->Under(ctx_->resourceDir, kWispSub[variant], "wisp_sheet@2x") != nullptr;
    }

    // Baked Utsusemi art: wisps (ember_dock_wisps), kanji (ember_dock_shadows), Holtzman (ember_dock_marker).
    // Back faces are drawn here with the scene depth test. Front faces go to g_texFront for DrawFront.
    void WorldRingRenderer::DrawTexShadows(const WorldShadows& sh)
    {
        const bool wisps = sh.style == 1 && TexturedWisps(sh);
        const bool kanji = sh.style == 6;
        const bool holtz = sh.style == 7;
        if ((!wisps && !kanji && !holtz) || ctx_->textures == nullptr)
            return;

        const auto& view = ctx_->camera.view;
        struct V3
        {
            float x, y, z;
        };
        auto add   = [](V3 a, V3 b) { return V3{a.x + b.x, a.y + b.y, a.z + b.z}; };
        auto sub   = [](V3 a, V3 b) { return V3{a.x - b.x, a.y - b.y, a.z - b.z}; };
        auto mul   = [](V3 a, float k) { return V3{a.x * k, a.y * k, a.z * k}; };
        auto dot3  = [](V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
        auto len   = [](V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); };
        const V3 camR{view._11, view._21, view._31}, camU{view._12, view._22, view._32};
        V3 camF{view._13, view._23, view._33};
        const V3 camPos = mul(add(add(mul(camR, view._41), mul(camU, view._42)), mul(camF, view._43)), -1.0f);
        const V3 up{0, -1, 0};
        const V3 feet{sh.x, sh.y - 0.04f, sh.z};
        const V3 chest = add(feet, mul(up, 0.55f * sh.height));
        if (dot3(sub(chest, camPos), camF) < 0.0f)
            camF = mul(camF, -1.0f);
        const float projY = std::abs(ctx_->camera.proj._22) > 0.01f ? std::abs(ctx_->camera.proj._22) : 1.0f;
        const float pw    = 2.0f * len(sub(chest, camPos)) / (projY * 1080.0f);
        const float h     = sh.height * sh.size * sh.outScale;
        const float A     = std::clamp(sh.opacity * sh.outA, 0.0f, 1.0f);
        const float camYaw = std::atan2(camF.x, camF.z);
        const int slots    = std::max(1, sh.maxShown);
        const Rgba white{1, 1, 1, 1};
        auto lit  = [&](int k) { return k < sh.count; };
        auto lost = [&](int k) { return k == sh.lostIdx && sh.lostA > 0.0f; };
        auto backWeight = [&](V3 p, float radius) -> float {
            if (sh.depthMode == 0 || radius < 0.0f)
                return 0.0f;
            if (sh.depthMode == 2)
                return 1.0f;
            const V3 axis{feet.x, p.y, feet.z};
            const float side = dot3(sub(p, axis), camF);
            const float w    = std::max(0.02f, sh.crossfade * std::max(radius, 0.1f));
            const float t    = std::clamp((side + w) / (2.0f * w), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        };
        static std::vector<SpriteTri> batch;
        batch.clear();
        auto paint = [&](TVert a, TVert b, TVert c, IDirect3DTexture8* tex, float bw, bool additive, bool wrap) {
            if (tex == nullptr || (a.color >> 24) == 0)
                return;
            auto scaled = [](TVert v, float k) {
                const auto al = static_cast<DWORD>(std::clamp(static_cast<float>(v.color >> 24) * k, 0.0f, 255.0f) + 0.5f);
                v.color       = (v.color & 0x00FFFFFFu) | (al << 24);
                return v;
            };
            const auto flag = static_cast<unsigned char>(additive ? 1 : 0);
            const auto wr   = static_cast<unsigned char>(wrap ? 1 : 0);
            if (bw > 0.001f)
                batch.push_back(SpriteTri{scaled(a, bw), scaled(b, bw), scaled(c, bw), tex, flag, wr});
            if (bw < 0.999f)
                g_texFront.push_back(SpriteTri{scaled(a, 1.0f - bw), scaled(b, 1.0f - bw), scaled(c, 1.0f - bw), tex, flag, wr});
        };
        auto quad = [&](V3 p0, V3 p1, V3 p2, V3 p3, float u0, float v0, float u1, float v1, D3DCOLOR col, float bw, IDirect3DTexture8* tex, bool additive, bool wrap) {
            paint({p0.x, p0.y, p0.z, col, u0, v0}, {p1.x, p1.y, p1.z, col, u1, v0}, {p2.x, p2.y, p2.z, col, u1, v1}, tex, bw, additive, wrap);
            paint({p0.x, p0.y, p0.z, col, u0, v0}, {p2.x, p2.y, p2.z, col, u1, v1}, {p3.x, p3.y, p3.z, col, u0, v1}, tex, bw, additive, wrap);
        };
        auto bill = [&](V3 p, float half, float u0, float v0, float u1, float v1, D3DCOLOR col, float radius, IDirect3DTexture8* tex, bool additive) {
            const V3 rgt = mul(camR, half), upv = mul(camU, half);
            quad(add(sub(p, rgt), upv), add(add(p, rgt), upv), sub(add(p, rgt), upv), sub(sub(p, rgt), upv), u0, v0, u1, v1, col, backWeight(p, radius), tex, additive, false);
        };

        if (wisps)
        {
            const int variant = std::clamp(sh.variant, 0, 3);
            const bool tint   = variant == 3;
            const char* folder = kWispSub[variant];
            auto wtex          = [&](const char* name) { return ctx_->textures->Under(ctx_->resourceDir, folder, name); };
            IDirect3DTexture8* sheet = wtex("wisp_sheet@2x");
            IDirect3DTexture8* ink   = wtex("wisp_ink@2x");
            IDirect3DTexture8* mote  = wtex("wisp_mote@2x");
            const float ringR = 0.85f * h, halfE = ringR / 0.86f;
            auto ringLayer = [&](IDirect3DTexture8* tex, float yaw, float alpha, bool additive) {
                if (tex == nullptr || alpha <= 0.0f)
                    return;
                const D3DCOLOR col = Argb(tint ? sh.color : white, alpha);
                const float ca = std::cos(yaw), sa = std::sin(yaw);
                for (int j = 0; j < 4; ++j)
                    for (int i = 0; i < 4; ++i)
                    {
                        auto corner = [&](int ii, int jj) {
                            const float lx = (static_cast<float>(ii) / 4.0f - 0.5f) * 2.0f * halfE;
                            const float lz = (static_cast<float>(jj) / 4.0f - 0.5f) * 2.0f * halfE;
                            return V3{feet.x + ca * lx - sa * lz, feet.y, feet.z + sa * lx + ca * lz};
                        };
                        const V3 p00 = corner(i, j), p10 = corner(i + 1, j), p11 = corner(i + 1, j + 1), p01 = corner(i, j + 1);
                        const V3 mid = mul(add(add(p00, p10), add(p11, p01)), 0.25f);
                        const float u0 = static_cast<float>(i) / 4.0f, v0 = static_cast<float>(j) / 4.0f;
                        quad(p00, p10, p11, p01, u0, v0, u0 + 0.25f, v0 + 0.25f, col, backWeight(mid, ringR), tex, additive, false);
                    }
            };
            ringLayer(wtex("ring_ink@2x"), 0.0f, 0.55f * A, false);
            ringLayer(wtex("ring_base@2x"), 0.0f, 0.90f * A, true);
            ringLayer(wtex("ring_inner@2x"), -sh.time * 0.12f, 0.55f * A, true);
            ringLayer(wtex("ring_runes@2x"), sh.time * 0.18f, 0.70f * A, true);
            IDirect3DTexture8* trail = wtex("wisp_trail@2x");
            // Live shadows share the circle. maxShown only caps how many, so two copies sit opposite, not a quarter turn apart.
            int wispsN = sh.count;
            if (sh.lostIdx >= wispsN)
                wispsN = sh.lostIdx + 1;
            wispsN = std::clamp(wispsN, 1, std::max(1, sh.maxShown));
            const float orbit = 0.75f * h;
            auto hash01 = [](int n) {
                auto x = static_cast<uint32_t>(n) * 0x9E3779B9u;
                x ^= x >> 16;
                x *= 0x7FEB352Du;
                x ^= x >> 15;
                return static_cast<float>(x & 0xFFFFFFu) / 16777215.0f;
            };
            // Width axis of the comet in the camera plane, so the streak stays wide when the orbit runs toward the camera.
            auto screenNormal = [&](V3 tangent) {
                const float sx = dot3(tangent, camR), sy = dot3(tangent, camU);
                const V3 nrm = add(mul(camR, -sy), mul(camU, sx));
                const float ln = len(nrm);
                return ln > 1.0e-5f ? mul(nrm, 1.0f / ln) : camU;
            };
            constexpr int kTrailN = 14;
            constexpr float kTrailStep = 0.05f;
            for (int k = 0; k < wispsN; ++k)
            {
                if (!lit(k) && !lost(k))
                    continue;
                const bool gone = lost(k);
                const float grow = gone ? 1.0f + 0.3f * (1.0f - sh.lostA) : 1.0f;
                const float phi  = sh.time + camYaw + kTwoPi * static_cast<float>(k) / static_cast<float>(wispsN);
                const float rad  = orbit * (gone ? 1.0f + 0.6f * (1.0f - sh.lostA) : 0.6f + 0.4f * sh.inA);
                const float aa   = A * sh.inA * (gone ? sh.lostA : 1.0f);
                const float full = std::clamp(0.30f * h, 18.0f * pw, 96.0f * pw) * grow;
                auto at = [&](int j) {
                    const float back = kTrailStep * static_cast<float>(j);
                    const float ang  = phi - back;
                    const float bob  = 0.035f * h * std::sin(kTwoPi * 0.6f * (sh.time - back) + 1.9f * static_cast<float>(k));
                    return V3{chest.x + std::cos(ang) * rad, chest.y - bob, chest.z + std::sin(ang) * rad};
                };
                V3 q[kTrailN];
                float hw[kTrailN];
                float tuv[kTrailN];
                V3 axis[kTrailN];
                for (int j = 0; j < kTrailN; ++j)
                {
                    q[j] = at(j);
                    const float along = static_cast<float>(j) / static_cast<float>(kTrailN - 1);
                    const float taper = 0.12f + 0.88f * std::pow(1.0f - along, 1.2f);
                    hw[j]  = 0.16f * full * taper;
                    tuv[j] = 1.0f - along;
                }
                for (int j = 0; j < kTrailN; ++j)
                {
                    const V3 prev = q[j == 0 ? 0 : j - 1];
                    const V3 next = q[j + 1 < kTrailN ? j + 1 : j];
                    axis[j] = screenNormal(sub(next, prev));
                }
                const D3DCOLOR glow = Argb(tint ? sh.color : white, aa);
                if (ink != nullptr)
                    for (int j = 0; j < kTrailN; j += 2)
                    {
                        const float along = static_cast<float>(j) / static_cast<float>(kTrailN - 1);
                        bill(q[j], full * 0.18f * (1.0f - 0.5f * along), 0.0f, 0.0f, 1.0f, 1.0f,
                            Argb(tint ? Rgba{0.12f, 0.10f, 0.08f, 1.0f} : white, aa * 0.35f * (1.0f - along)), rad, ink, false);
                    }
                if (trail != nullptr)
                    for (int j = 0; j < kTrailN - 1; ++j)
                    {
                        const V3 a = add(q[j], mul(axis[j], hw[j]));
                        const V3 b = add(q[j + 1], mul(axis[j + 1], hw[j + 1]));
                        const V3 c = sub(q[j + 1], mul(axis[j + 1], hw[j + 1]));
                        const V3 dpt = sub(q[j], mul(axis[j], hw[j]));
                        const V3 mid = mul(add(add(a, b), add(c, dpt)), 0.25f);
                        quad(a, b, c, dpt, tuv[j], 0.0f, tuv[j + 1], 1.0f, glow, backWeight(mid, rad), trail, true, false);
                    }
                else if (!gone && mote != nullptr)
                    for (int j = 1; j <= 5; ++j)
                    {
                        const float along = static_cast<float>(j) / 6.0f;
                        const float ta = aa * 0.55f * std::pow(1.0f - along, 1.6f);
                        bill(q[j * 2], full * (0.45f - 0.30f * along) * 0.5f, 0.0f, 0.0f, 1.0f, 1.0f, Argb(tint ? sh.color : white, ta), rad, mote, true);
                    }
                if (mote != nullptr)
                {
                    for (int m = 0; m < 4; ++m)
                    {
                        const float seed = hash01(k * 17 + m * 5 + 3);
                        const float life = 1.0f + 0.6f * seed;
                        float age = std::fmod(sh.time * 0.65f + seed * life, life) / life;
                        if (age < 0.0f)
                            age += 1.0f;
                        const int ji = std::min(kTrailN - 1, 3 + 3 * m);
                        const float wave = std::sin(kPi * age);
                        const V3 mp = add(q[ji], add(mul(up, 0.45f * full * age), mul(camR, 0.12f * full * std::sin(kTwoPi * age + seed * 6.0f))));
                        bill(mp, full * (0.26f + 0.08f * hash01(m * 13 + k + 1)) * 0.5f, 0.0f, 0.0f, 1.0f, 1.0f,
                            Argb(tint ? sh.color : white, aa * 0.8f * wave * wave), rad, mote, true);
                    }
                    if (gone)
                        for (int m = 0; m < 3; ++m)
                        {
                            const float age = std::clamp((1.0f - sh.lostA) * 1.15f - 0.12f * static_cast<float>(m), 0.0f, 1.0f);
                            const float wave = std::sin(kPi * age);
                            const V3 mp = add(q[0], add(mul(up, 0.55f * full * age), mul(camR, (static_cast<float>(m) - 1.0f) * 0.16f * full)));
                            bill(mp, full * 0.16f, 0.0f, 0.0f, 1.0f, 1.0f, Argb(tint ? sh.color : white, A * 0.85f * wave * wave), rad, mote, true);
                        }
                }
                const V3 p = q[0];
                int frame = static_cast<int>(std::floor(std::fmod(sh.time * 10.0f + 3.0f * static_cast<float>(k), 8.0f)));
                if (frame < 0)
                    frame += 8;
                const float u0 = static_cast<float>(frame) / 8.0f, u1 = u0 + 0.125f;
                if (ink != nullptr)
                    bill(p, full * 0.525f, 0.0f, 0.0f, 1.0f, 1.0f, Argb(tint ? Rgba{0.12f, 0.10f, 0.08f, 1.0f} : white, aa * 0.9f), rad, ink, false);
                bill(p, full * 0.5f, u0, 0.0f, u1, 1.0f, Argb(tint ? sh.color : white, aa), rad, sheet, true);
            }
        }

        if (kanji)
        {
            const int variant = std::clamp(sh.variant, 0, 3);
            const int set     = std::clamp(sh.variantSet, 0, 3);
            const float orbit = 0.62f * h;
            char folder[96], file[48];
            for (int k = 0; k < slots && k < 6; ++k)
            {
                if (!lit(k) && !lost(k))
                    continue;
                const int glyph = kKanjiSet[set][std::min(k, 4)];
                const bool gone = lost(k);
                bool strip      = false;
                int frame       = 0;
                float alpha     = A * (gone ? sh.lostA : 1.0f);
                float scale     = 1.0f;
                if (gone)
                {
                    const float f = (1.0f - sh.lostA) * 7.0f;
                    frame         = std::clamp(static_cast<int>(f), 0, 7);
                    scale         = 1.0f + 0.06f * f;
                    strip         = true;
                    ::sprintf_s(folder, "ember_dock\\shadows\\kanji\\dissolve\\%s\\", kKanjiVar[variant]);
                    ::sprintf_s(file, "%s_dissolve@2x", kKanjiGlyph[glyph]);
                }
                else
                {
                    const float local = sh.inT - static_cast<float>(k) * 0.2f;
                    if (local < 0.0f)
                        continue;
                    const float f = local * 22.0f;
                    if (f < 8.0f)
                    {
                        frame = std::clamp(static_cast<int>(f), 0, 7);
                        strip = true;
                        alpha *= std::min(1.0f, local * 4.0f);
                        ::sprintf_s(folder, "ember_dock\\shadows\\kanji\\inkin\\%s\\", kKanjiVar[variant]);
                        ::sprintf_s(file, "%s_inkin@2x", kKanjiGlyph[glyph]);
                    }
                    else
                    {
                        alpha *= sh.inA;
                        ::sprintf_s(folder, "ember_dock\\shadows\\kanji\\glyphs\\%s\\", kKanjiVar[variant]);
                        ::sprintf_s(file, "%s@2x", kKanjiGlyph[glyph]);
                    }
                }
                IDirect3DTexture8* tex = ctx_->textures->Under(ctx_->resourceDir, folder, file);
                const float rad        = orbit * (gone ? 1.0f + 0.35f * (1.0f - sh.lostA) : 1.0f);
                const float phi        = sh.time + camYaw + kTwoPi * static_cast<float>(k) / static_cast<float>(slots);
                const float bob        = 0.04f * sh.height * std::sin(kTwoPi * 0.7f * sh.time + static_cast<float>(k) * 1.7f);
                const V3 p{chest.x + std::cos(phi) * rad, chest.y - bob, chest.z + std::sin(phi) * rad};
                const float bw         = backWeight(p, orbit);
                const float full       = std::clamp(0.42f * h * scale, 22.0f * pw, 120.0f * pw);
                const float u0         = strip ? static_cast<float>(frame) / 8.0f : 0.0f;
                const float u1         = strip ? u0 + 0.125f : 1.0f;
                const float aa         = alpha * (0.5f + 0.5f * (1.0f - bw));
                bill(p, full * 0.5f, u0, 0.0f, u1, 1.0f, Argb(white, aa), orbit, tex, false);
                if (sh.glow && variant != 0 && !strip)
                    bill(p, full * 0.5f, u0, 0.0f, u1, 1.0f, Argb(white, aa * 0.35f), orbit, tex, true);
            }
        }

        if (holtz)
        {
            const int tint = std::clamp(sh.variant, 0, 2);
            const bool custom = tint == 2;
            char tintSub[72];
            ::sprintf_s(tintSub, "ember_dock\\marker\\textures\\%s\\", kHoltzTint[tint]);
            constexpr const char* kShared = "ember_dock\\marker\\textures\\";
            UINT panelH = 512;
            IDirect3DTexture8* panel = ctx_->textures->Under(ctx_->resourceDir, tintSub, "panel@2x", nullptr, &panelH);
            IDirect3DTexture8* glint = ctx_->textures->Under(ctx_->resourceDir, tintSub, "glint@2x");
            IDirect3DTexture8* facet = ctx_->textures->Under(ctx_->resourceDir, tintSub, "facet@2x");
            IDirect3DTexture8* scan  = ctx_->textures->Under(ctx_->resourceDir, kShared, "scanroll@2x");
            IDirect3DTexture8* sweep = ctx_->textures->Under(ctx_->resourceDir, kShared, "sweep@2x");
            IDirect3DTexture8* ripple = ctx_->textures->Under(ctx_->resourceDir, kShared, "ripple@2x");
            IDirect3DTexture8* brass = ctx_->textures->Under(ctx_->resourceDir, kShared, "brass_corner@2x");
            IDirect3DTexture8* stud  = ctx_->textures->Under(ctx_->resourceDir, kShared, "brass_stud@2x");
            const float inset = 0.5f / static_cast<float>(std::max(1u, panelH));
            const D3DCOLOR hot = Argb(custom ? sh.color : white, 1.0f);
            auto tone = [&](float a) { return Argb(custom ? sh.color : white, a); };
            if (sh.variantSet == 0 && panel != nullptr)
            {
                constexpr float kProf[6] = {0.15f, 0.26f, 0.24f, 0.21f, 0.18f, 0.17f};
                const float yHead = 0.96f * h, yFeet = -0.02f * h;
                const float yaw = sh.time;
                V3 topC[6][4], botC[6][4];
                for (int r = 0; r < 6; ++r)
                {
                    const float ya = yHead + (yFeet - yHead) * (static_cast<float>(r) / 6.0f);
                    const float yb = yHead + (yFeet - yHead) * (static_cast<float>(r + 1) / 6.0f);
                    const float rr = kProf[r] * h * 1.41421356f * sh.width;
                    for (int k = 0; k < 4; ++k)
                    {
                        const float ang = yaw + kPi * 0.25f + static_cast<float>(k) * kPi * 0.5f;
                        const float cs = std::cos(ang), sn = std::sin(ang);
                        topC[r][k] = {feet.x + cs * rr, feet.y - ya, feet.z + sn * rr};
                        botC[r][k] = {feet.x + cs * rr, feet.y - yb, feet.z + sn * rr};
                    }
                }
                for (int r = 0; r < 6; ++r)
                {
                    const float v0 = static_cast<float>(r) / 6.0f + inset, v1 = static_cast<float>(r + 1) / 6.0f - inset;
                    for (int k = 0; k < 4; ++k)
                    {
                        const int j = (k + 1) & 3;
                        const V3 c0 = topC[r][k], c1 = topC[r][j], c2 = botC[r][j], c3 = botC[r][k];
                        const V3 mid = mul(add(add(c0, c1), add(c2, c3)), 0.25f);
                        const float bw = backWeight(mid, kProf[r] * h);
                        const float flash = (k == sh.lostIdx && sh.lostA > 0.0f) ? sh.lostA : 0.0f;
                        const float faceA = ((k < sh.count ? 1.0f : 0.30f) * (1.0f - flash) + flash) * (bw < 0.5f ? 0.34f : 0.75f) * A;
                        quad(c0, c1, c2, c3, inset, v0, 1.0f - inset, v1, tone(faceA), bw, panel, false, false);
                        if (!sh.glow)
                            continue;
                        quad(c0, c1, c2, c3, inset, v0, 1.0f - inset, v1, tone(faceA * (bw < 0.5f ? 0.18f : 0.35f)), bw, panel, true, false);
                        const float flick = std::sin(sh.time * 40.0f + static_cast<float>(k) * 11.0f);
                        const float ga    = faceA * 0.5f * (flick > 0.0f ? flick * flick * flick : 0.0f);
                        if (ga > 0.02f && glint != nullptr)
                        {
                            const int jump = static_cast<int>(std::floor(sh.time * 9.0f + static_cast<float>(k) * 3.0f));
                            const int row  = (r + (jump % 6 + 6) % 6) % 6;
                            const float gv0 = static_cast<float>(row) / 6.0f + inset, gv1 = static_cast<float>(row + 1) / 6.0f - inset;
                            quad(c0, c1, c2, c3, inset, gv0, 1.0f - inset, gv1, tone(ga), bw, glint, true, false);
                        }
                        if (scan != nullptr)
                        {
                            float sv = sh.time * 0.35f + static_cast<float>(r) / 6.0f;
                            sv -= std::floor(sv);
                            quad(c0, c1, c2, c3, 0.0f, sv, 1.0f, sv + 1.0f / 6.0f, tone(faceA * 0.08f), bw, scan, true, true);
                        }
                    }
                }
                if (sh.glow && sweep != nullptr)
                {
                    float phase = sh.time / 2.4f;
                    phase -= std::floor(phase);
                    const float along = (-0.17f + phase * 1.28f) * h;
                    const float yc = feet.y - along, hh = 0.22f * h;
                    const float rr = 0.24f * h * 1.41421356f * sh.width;
                    V3 ring[4];
                    for (int k = 0; k < 4; ++k)
                    {
                        const float ang = yaw + kPi * 0.25f + static_cast<float>(k) * kPi * 0.5f;
                        ring[k] = {feet.x + std::cos(ang) * rr, yc, feet.z + std::sin(ang) * rr};
                    }
                    for (int k = 0; k < 4; ++k)
                    {
                        const int j = (k + 1) & 3;
                        const V3 a{ring[k].x, yc - hh, ring[k].z}, b{ring[j].x, yc - hh, ring[j].z};
                        const V3 c{ring[j].x, yc + hh, ring[j].z}, d{ring[k].x, yc + hh, ring[k].z};
                        const V3 mid = mul(add(add(a, b), add(c, d)), 0.25f);
                        quad(a, b, c, d, 0.0f, 0.0f, 1.0f, 1.0f, tone(0.45f * A), backWeight(mid, 0.24f * h), sweep, true, false);
                    }
                }
                if (brass != nullptr)
                {
                    const float halfB = std::clamp(6.0f * pw, 4.0f * pw, 9.0f * pw);
                    int skip = 0;
                    float furthest = -1.0e9f;
                    V3 pts[8];
                    for (int i = 0; i < 8; ++i)
                    {
                        const int r = i < 4 ? 0 : 5, k = i & 3;
                        pts[i] = i < 4 ? topC[r][k] : botC[r][k];
                        const float bw = backWeight(pts[i], 0.2f * h);
                        if (bw > furthest)
                        {
                            furthest = bw;
                            skip     = i;
                        }
                    }
                    for (int i = 0; i < 8; ++i)
                        if (i != skip)
                            bill(pts[i], halfB, 0.0f, 0.0f, 1.0f, 1.0f, hot, 0.2f * h, brass, false);
                }
            }
            else if (facet != nullptr)
            {
                const float Rd = 0.50f * h * sh.width;
                const V3 top = add(feet, mul(up, 1.06f * h)), bot = add(feet, mul(up, 0.04f * h));
                V3 eq[4];
                for (int k = 0; k < 4; ++k)
                {
                    const float a = sh.time + kTwoPi * static_cast<float>(k) / 4.0f;
                    eq[k] = add(chest, V3{std::cos(a) * Rd, 0.0f, std::sin(a) * Rd});
                }
                auto facetTri = [&](V3 a, V3 b, V3 c, float alpha) {
                    const V3 mid = mul(add(add(a, b), c), 1.0f / 3.0f);
                    const float bw = backWeight(mid, Rd);
                    const D3DCOLOR col = tone(alpha * (bw < 0.5f ? 0.26f : 0.75f) * A);
                    paint({a.x, a.y, a.z, col, 0.5f, 0.0f}, {b.x, b.y, b.z, col, 0.0f, 1.0f}, {c.x, c.y, c.z, col, 1.0f, 1.0f}, facet, bw, false, false);
                    if (sh.glow)
                        paint({a.x, a.y, a.z, tone(alpha * 0.22f * A), 0.5f, 0.0f}, {b.x, b.y, b.z, tone(alpha * 0.22f * A), 0.0f, 1.0f},
                            {c.x, c.y, c.z, tone(alpha * 0.22f * A), 1.0f, 1.0f}, facet, bw, true, false);
                };
                for (int k = 0; k < 4; ++k)
                {
                    const int j = (k + 1) & 3;
                    const float flash = (k == sh.lostIdx && sh.lostA > 0.0f) ? sh.lostA : 0.0f;
                    const float on = (k < sh.count ? 1.0f : 0.30f) * (1.0f - flash) + flash;
                    facetTri(top, eq[k], eq[j], on);
                    facetTri(bot, eq[j], eq[k], on);
                }
                if (stud != nullptr)
                {
                    const float halfS = std::clamp(5.0f * pw, 3.5f * pw, 7.0f * pw);
                    bill(top, halfS, 0.0f, 0.0f, 1.0f, 1.0f, hot, -1.0f, stud, false);
                    bill(bot, halfS, 0.0f, 0.0f, 1.0f, 1.0f, hot, Rd, stud, false);
                    for (int k = 0; k < 4; ++k)
                        if (backWeight(eq[k], Rd) < 0.5f)
                            bill(eq[k], halfS, 0.0f, 0.0f, 1.0f, 1.0f, hot, Rd, stud, false);
                }
            }
            if (sh.lostA > 0.0f && ripple != nullptr)
            {
                const float hr = 1.0f - sh.lostA;
                bill(chest, (0.35f + 0.75f * hr) * h * 0.5f, 0.0f, 0.0f, 1.0f, 1.0f, tone((1.0f - hr) * 0.85f), 0.4f * h, ripple, true);
            }
        }

        if (!batch.empty())
        {
            device_->SetVertexShader(kTexFvf);
            device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
            device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
            device_->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
            device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
            device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
            device_->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
            device_->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
            device_->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
            IDirect3DTexture8* bound = nullptr;
            int blend = -1, wrap = -1;
            for (const SpriteTri& tri : batch)
            {
                if (tri.tex == nullptr)
                    continue;
                if (tri.tex != bound)
                {
                    device_->SetTexture(0, tri.tex);
                    bound = tri.tex;
                }
                if (static_cast<int>(tri.additive) != blend)
                {
                    device_->SetRenderState(D3DRS_DESTBLEND, tri.additive != 0 ? D3DBLEND_ONE : D3DBLEND_INVSRCALPHA);
                    blend = tri.additive;
                }
                if (static_cast<int>(tri.wrap) != wrap)
                {
                    const DWORD addr = tri.wrap != 0 ? D3DTADDRESS_WRAP : D3DTADDRESS_CLAMP;
                    device_->SetTextureStageState(0, D3DTSS_ADDRESSU, addr);
                    device_->SetTextureStageState(0, D3DTSS_ADDRESSV, addr);
                    wrap = tri.wrap;
                }
                const TVert q[3] = {tri.a, tri.b, tri.c};
                device_->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 1, q, sizeof(TVert));
            }
        }
        device_->SetTexture(0, nullptr);
        device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        device_->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_WRAP);
        device_->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_WRAP);
        device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
        device_->SetVertexShader(kFvf);
    }

    // Cast ring: a dark track on the ground around your feet, the progress arc filling clockwise (as seen on
    // screen) from the direction you face (so it starts and finishes there), a bright head at its end; finished = the full ring
    // flashing out. Widths in 1080p screen px, converted at your distance like the target ring.
    void WorldRingRenderer::DrawCast(void)
    {
        const auto& c  = ctx_->cast;
        const auto& v  = ctx_->camera.view;
        const float cx = c.x, cy = c.y - 0.04f, cz = c.z;
        // Camera position and right vector from the view matrix.
        const float rx = v._11, ry = v._21, rz = v._31;
        const float px = -(v._41 * v._11 + v._42 * v._12 + v._43 * v._13);
        const float py = -(v._41 * v._21 + v._42 * v._22 + v._43 * v._23);
        const float pz = -(v._41 * v._31 + v._42 * v._32 + v._43 * v._33);
        (void)ry;
        const float dx = cx - px, dy = cy - py, dz = cz - pz;
        const float dist  = std::sqrt(dx * dx + dy * dy + dz * dz);
        const float projY = std::abs(ctx_->camera.proj._22) > 0.01f ? std::abs(ctx_->camera.proj._22) : 1.0f;
        const float pw    = 2.0f * dist / (projY * 1080.0f);
        const float r     = std::max(0.3f, c.radius) * (1.0f + 0.25f * c.grow);
        const float A     = std::clamp(c.alpha, 0.0f, 1.0f);
        // Clockwise on screen: at the point away from the camera a clockwise sweep moves towards screen-right
        // (that decides the direction for the whole circle). It starts where you face (same angle as the
        // target ring's chevron: -yaw in ring space).
        const float aFar = std::atan2(cz - pz, cx - px);
        const float dir  = (-std::sin(aFar) * rx + std::cos(aFar) * rz) >= 0.0f ? 1.0f : -1.0f;
        const float a0   = -c.yaw;
        const float span = kTwoPi * std::clamp(c.progress, 0.0f, 1.0f);
        auto arc = [&](float rIn, float rOut, float from, float len, D3DCOLOR cIn, D3DCOLOR cOut) {
            if (len <= 0.0f)
                return;
            if (dir > 0)
                Strip(cx, cy, cz, rIn, rOut, from, from + len, cIn, cOut);
            else
                Strip(cx, cy, cz, rIn, rOut, from - len, from, cIn, cOut);
        };
        const Rgba track{0.04f, 0.05f, 0.09f, 1.0f}, ivory{0.95f, 0.91f, 0.85f, 1.0f};
        const float tw = 4.0f * pw, lw = 2.5f * pw;
        if (!c.flash)
            Strip(cx, cy, cz, r - tw, r + tw, 0.0f, kTwoPi, Argb(track, 0.55f * A), Argb(track, 0.55f * A));
        // glow, then the solid arc
        for (int i = 3; i >= 1; --i)
        {
            const float hw = lw + static_cast<float>(i) * 2.5f * pw;
            const float ga = A * 0.16f / static_cast<float>(i);
            arc(std::max(0.0f, r - hw), r, a0, span, Argb(c.color, 0.0f), Argb(c.color, ga));
            arc(r, r + hw, a0, span, Argb(c.color, ga), Argb(c.color, 0.0f));
        }
        arc(r - lw, r + lw, a0, span, Argb(c.color, A), Argb(c.color, A));
        arc(r * 0.995f - 0.5f * pw, r * 0.995f + 0.5f * pw, a0, span, Argb(ivory, 0.45f * A), Argb(ivory, 0.45f * A));
        if (!c.flash && span > 0.0f) // bright head at the leading edge
        {
            const float ea = a0 + dir * span;
            Disk(cx + std::cos(ea) * r, cy, cz + std::sin(ea) * r, 4.5f * pw, Argb(ivory, A));
            Disk(cx + std::cos(ea) * r, cy, cz + std::sin(ea) * r, 9.0f * pw, Argb(c.color, 0.25f * A));
        }
        // faint fill inside
        Disk(cx, cy, cz, r, Argb(c.color, (c.flash ? 0.10f : 0.05f) * A));
    }

    // Ring segment between radii rIn..rOut over angles b0..b1 (colours at the inner / outer edge).
    void WorldRingRenderer::Strip(float cx, float cy, float cz, float rIn, float rOut, float b0, float b1, D3DCOLOR cIn, D3DCOLOR cOut)
    {
        if (b1 <= b0 || rOut <= rIn)
            return;
        const int n = std::clamp(static_cast<int>((b1 - b0) / kTwoPi * kSegments) + 1, 2, kSegments);
        Vertex strip[(kSegments + 1) * 2];
        for (int i = 0; i <= n; ++i)
        {
            const float a = b0 + (b1 - b0) * static_cast<float>(i) / static_cast<float>(n), ca = std::cos(a), sa = std::sin(a);
            strip[i * 2]     = {cx + ca * rIn, cy, cz + sa * rIn, cIn};
            strip[i * 2 + 1] = {cx + ca * rOut, cy, cz + sa * rOut, cOut};
        }
        if (g_capture != nullptr)
        {
            for (int i = 0; i < n * 2; ++i) // strip -> list: triangle i is (i, i+1, i+2)
                g_capture->insert(g_capture->end(), {strip[i], strip[i + 1], strip[i + 2]});
            return;
        }
        device_->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, n * 2, strip, sizeof(Vertex));
    }
    // Filled disc (triangle fan).
    void WorldRingRenderer::Disk(float cx, float cy, float cz, float rad, D3DCOLOR c)
    {
        if (rad <= 0.0f || (c >> 24) == 0)
            return;
        Vertex fan[kSegments + 2];
        fan[0] = {cx, cy, cz, c};
        for (int i = 0; i <= kSegments; ++i)
        {
            const float a = static_cast<float>(i) * kTwoPi / kSegments;
            fan[i + 1]    = {cx + std::cos(a) * rad, cy, cz + std::sin(a) * rad, c};
        }
        if (g_capture != nullptr)
        {
            for (int i = 1; i <= kSegments; ++i) // fan -> list
                g_capture->insert(g_capture->end(), {fan[0], fan[i], fan[i + 1]});
            return;
        }
        device_->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, kSegments, fan, sizeof(Vertex));
    }
} // namespace farplaneui
