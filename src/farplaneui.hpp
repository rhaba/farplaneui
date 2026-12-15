/**
 * Farplane UI - Copyright (c) 2026
 *
 * A holistic refined/ornate UI replacement for Final Fantasy XI (Ashita v4).
 *
 * Based on the official Ashita example plugin template.
 */

#ifndef FARPLANEUI_HPP_INCLUDED
#define FARPLANEUI_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include "host/host.hpp"
#include "ember.hpp"
#include "emberglow.hpp"
#include "modeldraw.hpp"
#include "guard.hpp"
#include "mask.hpp"
#include "settings.hpp"
#include "theme.hpp"
#include "worldring.hpp"

#include "modules.hpp"

#include <memory>
#include <string>
#include <vector>

namespace farplaneui
{
    class plugin final : public IPlugin
    {
        host::Core* core_;
        host::Log* log_;
        IDirect3DDevice8* device_;
        WorldRingRenderer worldRing_;
        EmberGlow glow_;            // model outlines (Ember Glow), drawn inside the indexed-draw hook
        bool glowFaulted_{false};   // a fault inside the outline draw: off until reload
        uint32_t id_;

        // Modules (order = render order; the mask is first and also gets the D3D draw hooks).
        MaskModule* mask_{nullptr};
        ChatModule* chat_{nullptr};
        GearSwapModule* gearswap_{nullptr}; // also gets every command and outgoing packet
        size_t gearswapIndex_{0};
        NativeUiModule* native_{nullptr};
        size_t chatIndex_{0};   // index of chat_ / native_ in modules_ (and health_)
        size_t nativeIndex_{0};
        CommandMenuModule* cmdmenu_{nullptr}; // its item description pin also runs at BeginScene
        size_t cmdmenuIndex_{0};
        bool chatHookReportPending_{false}; // a chat publish hook fault waits for the next Present to be reported
        bool nativeChatFreed_{false};       // the native log was given back after the native module faulted
        std::vector<std::unique_ptr<IModule>> modules_;
        // Crash guard (guard.hpp): one entry per module, same index. A faulted module is skipped
        // for the rest of the session; details go to <Ashita>\logs\farplaneui_fault.log.
        std::vector<guard::Health> health_;
        bool faultLogStarted_{false}; // the fault log is started fresh at the first fault of the session
        bool faultReported_{false};   // one chat line per fault "episode"; /fpui faults reset starts a new one
        // Host paths that run inside the game's own Direct3D calls: the draw hooks (mask + camera capture)
        // and the world ring's SetRenderTarget hook. A fault there turns that path off; it is reported at
        // the next Present instead of from inside the game's draw call.
        guard::Health drawHealth_{};
        bool drawReportPending_{false};
        guard::Health ringHealth_{};
        action::Packet actionPacket_{}; // the current 0x028, decoded once for every module (ctx_.action)
        bool anyReadsBlockedPackets_{false}; // some module opted in to blocked packets (set once in the constructor)
        Context ctx_{};
        TextureCache textures_{};
        float chatWidth_{0.38f}; // [layout] chat width as a fraction of the screen

        bool show_settings_window_{false};
        bool padNav_{false}; // the settings window is being driven by the controller
        int settingsModule_{0}, settingsSection_{0};
        bool reported_{false};
        bool active_{false}; // set once the character is logged in (the linkshell gate is off for now)
        double gateCheckedAt_{0};
        bool d3dInit_{false};
        // Direct3DInitialize only stores this. The first BeginScene takes it and creates resources.
        void* volatile pendingDevice_{nullptr};
        bool dirty_{false};
        bool cameraThisFrame_{false};
        bool drawMaskEnabled_{true}; // session-only isolation switch; camera capture stays active
        // /fpui perf [minutes]: time spent per module (Frame + Render, text, packets) and in the draw-call
        // hook, plus the gap between frames (stutter), written to <Ashita>/logs every 5 seconds.
        struct Perf
        {
            bool on{false};
            std::string file;
            double sessionStart{0}, sessionLen{300}, lastPresent{0};
            // current 5 s window
            double startedAt{0}, frames{0}, present{0}, presentMax{0}, draw{0}, drawCalls{0}, gapMax{0}, drawMask{0}, drawCamera{0};
            int hitches{0};
            std::vector<double> frame, render, text, packet; // seconds, by module index
            std::vector<double> cur, peak;                   // this frame / worst frame (Frame + Render), by module
            uint32_t gapFrame{0}; // correlate the worst gap with renderer phase peaks
            renderprobe::Sample maskCall, endScene, prePresent, save, ingress, logWrite;
            // Parts of a settings save: Ashita reads, Ashita writes (one sample each); the usability layer per frame
            // (its session.ini save runs inside it).
            renderprobe::Sample saveGet, saveSet, usability;
            uint32_t saveUnchanged{0};
            uint64_t packetBytes{0};
            uint16_t peakPacketId{0};
            // whole session
            double totalFrames{0}, totalPresent{0}, worstGap{0}, worstOurs{0};
            int totalHitches{0}, windows{0};
            std::vector<double> totalModule, worstModule;
        } perf_;
        static auto Qpc(void) -> double;
        void PerfStart(double minutes);
        void PerfWindow(void);
        void PerfFinish(const char* why);
        void PerfWrite(const std::string& text);
        auto PerfExtraReport(void) -> std::string;
        struct PerfScope
        {
            plugin& host;
            renderprobe::Sample& sample;
            double start;
            uint32_t frame;
            uint16_t packetId;
            bool ingress;
            PerfScope(plugin& h, renderprobe::Sample& s, uint16_t id = 0, bool packet = false)
                : host(h), sample(s), start(h.perf_.on ? Qpc() : 0), frame(h.ctx_.camera.frame), packetId(id), ingress(packet) {}
            ~PerfScope()
            {
                if (start == 0 || !host.perf_.on) return;
                const double elapsed = Qpc() - start;
                if (ingress && elapsed > sample.peak) host.perf_.peakPacketId = packetId;
                sample.Add(elapsed, frame);
            }
        };
        void ComputeEmberLayout(void);
        void RenderPerfSettings(host::Gui* gui);
        std::vector<std::string> perfLogList_; // Performance page: the logs folder, listed every 2 s
        ULONGLONG perfLogListAt_{0};
        bool perfLogListOn_{false};
        float perfMinutes_{5.0f};
        std::string perfLastWindow_, perfLastSummary_; // shown on the Performance settings page
        double dirty_at_{0.0};

    public:
        plugin(void);
        ~plugin(void) override;

        auto GetName(void) const -> const char* override;
        auto GetAuthor(void) const -> const char* override;
        auto GetDescription(void) const -> const char* override;
        auto GetLink(void) const -> const char* override;
        auto GetVersion(void) const -> double override;
        auto GetInterfaceVersion(void) const -> double override;
        auto GetPriority(void) const -> int32_t override;
        auto GetFlags(void) const -> uint32_t override;

        auto Initialize(host::Core* core, host::Log* logger, uint32_t id) -> bool override;
        auto Release(void) -> void override;
        // Lines from the client's chat publish hook (chatpublish.cpp), run under the crash guard.
        void AcceptPublishedChat(int mode, const char* text);

        auto HandleEvent(const char* eventName, const void* eventData, const uint32_t eventSize) -> void override;
        auto HandleCommand(int32_t mode, const char* command, bool injected) -> bool override;
        auto HandleIncomingText(int32_t mode, bool indent, const char* message, int32_t* modifiedMode, bool* modifiedIndent, char* modifiedMessage, bool injected, bool blocked) -> bool override;
        auto HandleOutgoingText(int32_t mode, const char* message, int32_t* modifiedMode, char* modifiedMessage, bool injected, bool blocked) -> bool override;
        auto HandleIncomingPacket(uint16_t id, uint32_t size, const uint8_t* data, uint8_t* modified, uint32_t sizeChunk, const uint8_t* dataChunk, bool injected, bool blocked) -> bool override;
        auto HandleOutgoingPacket(uint16_t id, uint32_t size, const uint8_t* data, uint8_t* modified, uint32_t sizeChunk, const uint8_t* dataChunk, bool injected, bool blocked) -> bool override;

        auto Direct3DInitialize(IDirect3DDevice8* device) -> bool override;
        auto Direct3DBeginScene(bool isRenderingBackBuffer) -> void override;
        auto Direct3DEndScene(bool isRenderingBackBuffer) -> void override;
        auto Direct3DPresent(const RECT* pSourceRect, const RECT* pDestRect, HWND hDestWindowOverride, const RGNDATA* pDirtyRegion) -> void override;
        auto Direct3DSetRenderState(D3DRENDERSTATETYPE State, DWORD* Value) -> bool override;
        auto Direct3DDrawPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT StartVertex, UINT PrimitiveCount) -> bool override;
        auto Direct3DDrawIndexedPrimitive(D3DPRIMITIVETYPE PrimitiveType, UINT minIndex, UINT NumVertices, UINT startIndex, UINT primCount) -> bool override;
        auto Direct3DDrawPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT PrimitiveCount, CONST void* pVertexStreamZeroData, UINT VertexStreamZeroStride) -> bool override;
        auto Direct3DDrawIndexedPrimitiveUP(D3DPRIMITIVETYPE PrimitiveType, UINT MinVertexIndex, UINT NumVertexIndices, UINT PrimitiveCount, CONST void* pIndexData, D3DFORMAT IndexDataFormat, CONST void* pVertexStreamZeroData, UINT VertexStreamZeroStride) -> bool override;

        // Host services for modules (Context callbacks).
        void MarkDirty(void);
        void Print(const std::string& text) const;

    private:
        // The dock's look (Ember / Modern): its colours, and the texture cache's redirect to the theme's art folder.
        void ApplyDockTheme(ember::DockTheme theme);
        void HandOffDevice(IDirect3DDevice8* device);
        void LoadAll(void);
        void SaveAll(void);
        void ComputeLayout(void);
        // Every dockable panel back as it ships and the layout editor's moves undone (/fpui reset layout, Settings).
        void ResetLayout(void);
        auto InCutscene(void) const -> bool;
        auto SuppressUi(void) const -> bool;
        void ReportStatus(void);
        void RenderSettingsWindow(host::Gui* gui);
        void OnDraw(void);
        auto TryCaptureCamera(int source) -> bool;
        // Runs fn for module i under the crash guard; returns false (and turns the module off) on a fault.
        // detail (may be null) only goes to the log, e.g. the packet id. evenIfOff: run it even if the
        // module is already off (Release, so a faulted module still frees what it holds).
        template <class F>
        auto Guarded(size_t i, const char* phase, const char* detail, F&& fn, bool evenIfOff = false) -> bool;
        // Marks h faulted, logs it, and prints the one chat line of the session.
        void OnFault(guard::Health& h, const char* name, const char* title, const char* phase, const char* detail, const guard::Fault& fault);
        auto FaultCommand(const std::vector<std::string>& args) -> bool;
        // Module command under the guard: a fault prints one line and counts as handled.
        auto GuardedCommand(size_t i, const std::vector<std::string>& args) -> bool;
        // The draw hooks' host work (OnDraw, the mask's end-of-scene draw) under guard::RunSeh.
        void SafeOnDraw(void);
        void SafeGlow(D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT startIndex, UINT primCount);
        void SafeEndScene(bool isRenderingBackBuffer);
        void ReportDeferredFaults(void); // called from Present
        // /fpui faults reset: brings a module back (Release, Load, Initialize, Direct3DInit); false if it faults again.
        auto ResetModule(size_t i) -> bool;
    };

} // namespace farplaneui

#endif // FARPLANEUI_HPP_INCLUDED
