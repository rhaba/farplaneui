/**
 * Farplane UI - Ember Glow renderer (emberglow.hpp). Outline technique inspired by HeadsUp
 * (github.com/Subligar/headsup); no code used.
 */
#include "emberglow.hpp"
#include "ember_glow.h"
#include "modeldraw.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <intrin.h>

namespace farplaneui
{
    namespace
    {
        constexpr D3DRENDERSTATETYPE kRs[] = {D3DRS_STENCILENABLE, D3DRS_STENCILFUNC, D3DRS_STENCILREF, D3DRS_STENCILMASK, D3DRS_STENCILWRITEMASK,
            D3DRS_STENCILPASS, D3DRS_STENCILFAIL, D3DRS_STENCILZFAIL, D3DRS_ZWRITEENABLE, D3DRS_FOGENABLE, D3DRS_TEXTUREFACTOR,
            D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_ALPHAFUNC, D3DRS_ALPHAREF, D3DRS_ALPHATESTENABLE};
        constexpr D3DTEXTURESTAGESTATETYPE kTs0[] = {D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_COLORARG2, D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1,
            D3DTSS_ALPHAARG2};
        constexpr D3DTEXTURESTAGESTATETYPE kTs1[] = {D3DTSS_COLOROP, D3DTSS_ALPHAOP};
        constexpr size_t kScanStart = 16384; // bytes above us searched for the first return address into FFXiMain
        constexpr size_t kScanOwner = 4096;  // bytes above that searched for an outlined actor

        // Which glow-set entry the mesh being drawn belongs to: the first dword on the stack, above the first return
        // address into FFXiMain.dll, that is any nearby actor. Returns its glow entry, -1 when that actor is not outlined
        // (you, a party member fighting the target), -2 when no actor was found. Only our own thread's stack is read, and
        // never past its base.
        __declspec(noinline) auto FindOwner(const GlowSet& set, uintptr_t lo, uintptr_t hi) -> int
        {
            volatile uintptr_t here = 0;
            const auto* p           = reinterpret_cast<const volatile uintptr_t*>(&here);
            const auto base         = static_cast<uintptr_t>(__readfsdword(4)); // TIB StackBase: one past the top
            const auto at           = reinterpret_cast<uintptr_t>(p);
            if (base <= at)
                return -1;
            const uintptr_t startEnd = std::min(base, at + kScanStart);
            uintptr_t q              = at;
            for (; q + sizeof(uintptr_t) <= startEnd; q += sizeof(uintptr_t))
            {
                const uintptr_t v = *reinterpret_cast<const volatile uintptr_t*>(q);
                if (v >= lo && v < hi)
                    break;
            }
            if (q + sizeof(uintptr_t) > startEnd || set.knownCount <= 0)
                return -2;
            const uintptr_t lowest = set.known[0].actor, highest = set.known[set.knownCount - 1].actor;
            const GlowSet::Known* kb = set.known;
            const GlowSet::Known* ke = set.known + set.knownCount;
            const uintptr_t ownerEnd = std::min(base, q + kScanOwner);
            for (q += sizeof(uintptr_t); q + sizeof(uintptr_t) <= ownerEnd; q += sizeof(uintptr_t))
            {
                const uintptr_t v = *reinterpret_cast<const volatile uintptr_t*>(q);
                if (v < lowest || v > highest)
                    continue;
                const auto* it = std::lower_bound(kb, ke, v, [](const GlowSet::Known& a, uintptr_t x) { return a.actor < x; });
                if (it != ke && it->actor == v)
                    return it->glow;
            }
            return -2;
        }
    } // namespace

    struct EmberGlow::Saved
    {
        DWORD rs[std::size(kRs)]{};
        DWORD ts0[std::size(kTs0)]{};
        DWORD ts1[std::size(kTs1)]{};
        D3DMATRIX proj{};
    };
    namespace
    {
        EmberGlow::Saved* g_saved = nullptr; // one device: one set of saved states
    }

    void EmberGlow::NewFrame(GlowSet& set)
    {
        frame_.depthFormat = set.stats.depthFormat != 0 && frame_.depthFormat == 0 ? set.stats.depthFormat : frame_.depthFormat;
        frame_.noStencil   = set.stats.noStencil || frame_.noStencil;
        frame_.faults      = set.stats.faults;
        set.stats          = frame_;
        frame_             = GlowSet::Stats{};
        frame_.depthFormat = set.stats.depthFormat;
        frame_.noStencil   = set.stats.noStencil;
        frame_.faults      = set.stats.faults;
        clearedCount_      = 0;
    }

    auto EmberGlow::ClearStencilOnce(IDirect3DSurface8* depth) -> bool
    {
        for (int i = 0; i < clearedCount_; ++i)
            if (cleared_[i] == depth)
                return true;
        if (clearedCount_ >= static_cast<int>(std::size(cleared_)))
            return false; // more depth surfaces in one frame than expected: leave the rest alone
        cleared_[clearedCount_++] = depth;
        return SUCCEEDED(device_->Clear(0, nullptr, D3DCLEAR_STENCIL, 0, 1.0f, 0));
    }

    void EmberGlow::OnDrawIndexed(GlowSet& set, D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT startIndex, UINT primCount)
    {
        if (busy_ || device_ == nullptr || !set.on || set.count <= 0 || frame_.noStencil)
            return;
        ++frame_.draws;
        DWORD vs = 0;
        // D3D8 marks a declaration shader's handle with bit 0; an FVF code never has it (UI, effects, terrain).
        if (FAILED(device_->GetVertexShader(&vs)) || (vs & 1u) == 0)
            return;
        ++frame_.shaderDraws;
        D3DMATRIX world{};
        if (FAILED(device_->GetTransform(D3DTS_WORLD, &world)) || !glow::NearIdentity(&world._11))
        {
            ++frame_.worldNotIdentity;
            return;
        }
        IDirect3DSurface8* depth = nullptr;
        if (FAILED(device_->GetDepthStencilSurface(&depth)) || depth == nullptr)
            return; // the shadow pass
        D3DSURFACE_DESC desc{};
        const bool described = SUCCEEDED(depth->GetDesc(&desc));
        depth->Release(); // the device keeps it; the pointer stays valid as a key for this frame
        if (!described)
            return;
        frame_.depthFormat = static_cast<uint32_t>(desc.Format);
        if (!glow::HasStencil(static_cast<uint32_t>(desc.Format)))
        {
            frame_.noStencil = true;
            return;
        }
        ++frame_.candidates;
        if (codeLo_ == 0)
        {
            const HMODULE m = ::GetModuleHandleA("FFXiMain.dll");
            if (m == nullptr)
                return;
            const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(m);
            const auto* nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(m) + dos->e_lfanew);
            codeLo_         = reinterpret_cast<uintptr_t>(m);
            codeHi_         = codeLo_ + nt->OptionalHeader.SizeOfImage;
        }
        int owner = -2;
        if (modeldraw::Installed())
        {
            // Exact: the game is inside one character's model draw, and says whose.
            const uintptr_t actor = modeldraw::Drawing();
            if (actor == 0)
                return; // not a character's model
            owner = -1;
            for (int k = 0; k < set.count && owner < 0; ++k)
                if (set.e[k].actor == actor)
                    owner = k;
            ++frame_.exact;
        }
        else
        {
            // Fallback. The stack says whether this is some actor's model at all (cheap); where its vertices are says
            // whose. Stack leftovers from the actor drawn before, or the one it faces, made neighbours light up.
            owner = FindOwner(set, codeLo_, codeHi_);
            if (owner == -2)
                return;
            if (const int byPos = SpatialOwner(set, vs, minIndex, numVertices); byPos != -3)
            {
                ++frame_.spatial;
                owner = byPos;
            }
        }
        if (owner < 0)
        {
            frame_.otherOwner += owner == -1 ? 1u : 0u;
            return;
        }
        if (!ClearStencilOnce(depth))
            return;
        ++frame_.owned;
        Outline(set, set.e[owner], type, minIndex, numVertices, startIndex, primCount);
    }

    auto EmberGlow::SpatialOwner(const GlowSet& set, DWORD vs, UINT minIndex, UINT numVertices) -> int
    {
        if (set.knownCount <= 0 || numVertices == 0)
            return -3;
        // Stream 0 must start with a float3 position: the game's character declaration does.
        if (vs != declVs_)
        {
            declVs_ = vs;
            DWORD decl[32]{};
            DWORD size = sizeof(decl);
            declOk_    = SUCCEEDED(device_->GetVertexShaderDeclaration(vs, decl, &size)) && size >= 3 * sizeof(DWORD) &&
                      decl[0] == D3DVSD_STREAM(0) && decl[1] == D3DVSD_REG(D3DVSDE_POSITION, D3DVSDT_FLOAT3);
        }
        if (!declOk_)
            return -3;
        IDirect3DVertexBuffer8* vb = nullptr;
        UINT stride                = 0;
        if (FAILED(device_->GetStreamSource(0, &vb, &stride)) || vb == nullptr)
            return -3;
        IDirect3DIndexBuffer8* ib = nullptr;
        UINT baseVertex           = 0;
        if (SUCCEEDED(device_->GetIndices(&ib, &baseVertex)) && ib != nullptr)
            ib->Release();
        int result = -3;
        D3DVERTEXBUFFER_DESC d{};
        if (SUCCEEDED(vb->GetDesc(&d)))
        {
            frame_.vbPool  = static_cast<uint32_t>(d.Pool);
            frame_.vbUsage = d.Usage;
            const UINT first = baseVertex + minIndex;
            // Reading back video memory is slow or garbage: only buffers the CPU keeps a copy of.
            const bool readable = d.Pool != D3DPOOL_DEFAULT && (d.Usage & D3DUSAGE_WRITEONLY) == 0;
            BYTE* p             = nullptr;
            if (readable && stride >= 12 && static_cast<uint64_t>(first + numVertices) * stride <= d.Size &&
                SUCCEEDED(vb->Lock(first * stride, numVertices * stride, &p, D3DLOCK_READONLY | D3DLOCK_NOSYSLOCK)) && p != nullptr)
            {
                // Centre of up to 16 vertices spread over the mesh.
                const UINT n = std::min<UINT>(16, numVertices);
                float cx = 0, cz = 0;
                for (UINT i = 0; i < n; ++i)
                {
                    const auto* v = reinterpret_cast<const float*>(p + static_cast<size_t>(i * (numVertices - 1) / std::max<UINT>(1, n - 1)) * stride);
                    cx += v[0], cz += v[2];
                }
                vb->Unlock();
                cx /= static_cast<float>(n), cz /= static_cast<float>(n);
                // Nearest actor on the ground; nobody within kMaxOff yalms: not a character after all.
                constexpr float kMaxOff = 6.0f;
                float best              = kMaxOff * kMaxOff;
                result                  = -2;
                for (int k = 0; k < set.knownCount; ++k)
                {
                    const float dx = set.known[k].x - cx, dz = set.known[k].y - cz;
                    if (const float d2 = dx * dx + dz * dz; d2 < best)
                        best = d2, result = set.known[k].glow;
                }
            }
        }
        vb->Release();
        return result;
    }

    void EmberGlow::Save(void)
    {
        static Saved s;
        g_saved = &s;
        for (size_t i = 0; i < std::size(kRs); ++i)
            device_->GetRenderState(kRs[i], &s.rs[i]);
        for (size_t i = 0; i < std::size(kTs0); ++i)
            device_->GetTextureStageState(0, kTs0[i], &s.ts0[i]);
        for (size_t i = 0; i < std::size(kTs1); ++i)
            device_->GetTextureStageState(1, kTs1[i], &s.ts1[i]);
        device_->GetTransform(D3DTS_PROJECTION, &s.proj);
        saved_ = true;
    }

    void EmberGlow::Restore(void)
    {
        if (!saved_ || g_saved == nullptr)
            return;
        const Saved& s = *g_saved;
        for (size_t i = 0; i < std::size(kRs); ++i)
            device_->SetRenderState(kRs[i], s.rs[i]);
        for (size_t i = 0; i < std::size(kTs0); ++i)
            device_->SetTextureStageState(0, kTs0[i], s.ts0[i]);
        for (size_t i = 0; i < std::size(kTs1); ++i)
            device_->SetTextureStageState(1, kTs1[i], s.ts1[i]);
        device_->SetTransform(D3DTS_PROJECTION, &s.proj);
        saved_ = false;
    }

    void EmberGlow::Recover(void)
    {
        if (device_ != nullptr)
            Restore();
        busy_ = false;
        ++frame_.faults;
    }

    void EmberGlow::Outline(GlowSet& set, const GlowEntry& e, D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT startIndex, UINT primCount)
    {
        D3DVIEWPORT8 vp{};
        if (FAILED(device_->GetViewport(&vp)) || vp.Width < 16 || vp.Height < 16)
            return;
        busy_ = true;
        Save();
        const Saved& s      = *g_saved;
        const float k       = static_cast<float>(vp.Height) / 1080.0f;
        const auto state    = static_cast<glow::State>(e.state);
        // Walk-by outlines use one quality step lower than the target (8 taps at medium), which keeps a crowd cheap.
        const int quality   = state == glow::State::Ambient ? std::max(0, set.quality - 1) : set.quality;
        const glow::Tokens t = glow::TokensFor(state, quality, set.bloom);
        const float widthK  = std::clamp(set.width, 1.0f, 4.0f) / 1.5f;
        const DWORD alphaTest = s.rs[std::size(kRs) - 1];
        const DWORD alphaRef  = s.rs[std::size(kRs) - 2];
        const DWORD alphaFunc = s.rs[std::size(kRs) - 3];
        constexpr DWORD kCutout = 0x30; // FFXI stores opaque texels as about 0x80; cut-outs are near 0
        auto draw = [&] {
            device_->DrawIndexedPrimitive(type, minIndex, numVertices, startIndex, primCount);
            ++frame_.extraDraws;
        };

        // Mark: the mesh's pixels get this actor's value; nothing is drawn.
        device_->SetRenderState(D3DRS_STENCILENABLE, TRUE);
        device_->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
        device_->SetRenderState(D3DRS_STENCILREF, e.ref);
        device_->SetRenderState(D3DRS_STENCILMASK, 0xFF);
        device_->SetRenderState(D3DRS_STENCILWRITEMASK, 0xFF);
        device_->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
        device_->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
        device_->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
        device_->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device_->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ZERO); // colour unchanged: works without COLORWRITEENABLE caps
        device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
        draw();

        // Rings, inner to outer: flat colour where this actor's value is not yet marked, each marking what it drew.
        device_->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_NOTEQUAL);
        device_->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device_->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        device_->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        device_->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
        // The texture's alpha keeps alpha-tested cut-outs (hair, fins). FFXI textures often store opaque as half alpha,
        // so 2x: an opaque texel gives the full ring alpha.
        device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE2X);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        device_->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_TFACTOR);
        device_->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        device_->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
        const uint8_t r = static_cast<uint8_t>(e.rgb >> 16), g = static_cast<uint8_t>(e.rgb >> 8), b = static_cast<uint8_t>(e.rgb);
        float shifted[16];
        for (int ri = 0; ri < t.rings; ++ri)
        {
            const glow::Ring& ring = t.ring[ri];
            const float a          = std::clamp(ring.alpha * e.alpha, 0.0f, 1.0f);
            if (a <= 0.01f)
                continue;
            if (ri == 0)
            {
                // The outline itself: solid, so it stays crisp. No blending (partial texture alpha made it blotchy); the
                // texture's alpha only cuts out hair and fins. A fainter outline is a darker colour, not a see-through one.
                device_->SetRenderState(D3DRS_TEXTUREFACTOR, glow::Argb(static_cast<uint8_t>(r * a), static_cast<uint8_t>(g * a),
                                                                 static_cast<uint8_t>(b * a), 1.0f));
                device_->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
                device_->SetRenderState(D3DRS_ALPHATESTENABLE, TRUE);
                device_->SetRenderState(D3DRS_ALPHAFUNC, D3DCMP_GREATER);
                device_->SetRenderState(D3DRS_ALPHAREF, kCutout);
            }
            else
            {
                // Bloom: fainter wider rings, blended.
                device_->SetRenderState(D3DRS_TEXTUREFACTOR, glow::Argb(r, g, b, a));
                device_->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
                device_->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE2X);
                device_->SetRenderState(D3DRS_ALPHATESTENABLE, alphaTest);
                device_->SetRenderState(D3DRS_ALPHAFUNC, alphaFunc);
                if (alphaTest != FALSE)
                    device_->SetRenderState(D3DRS_ALPHAREF, std::min<DWORD>(255, static_cast<DWORD>(static_cast<float>(alphaRef) * 2.0f * a + 0.5f)));
            }
            const float px = ring.radius * widthK * k;
            for (int i = 0; i < ring.taps; ++i)
            {
                float dx = 0, dy = 0;
                glow::TapOffset(i, ring.taps, px, static_cast<float>(vp.Width), static_cast<float>(vp.Height), dx, dy);
                glow::ShiftProjection(&s.proj._11, dx, dy, shifted);
                D3DMATRIX m{};
                std::memcpy(&m._11, shifted, sizeof shifted);
                device_->SetTransform(D3DTS_PROJECTION, &m);
                draw();
            }
        }
        Restore();
        busy_ = false;
    }
} // namespace farplaneui
