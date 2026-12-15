/**
 * Farplane UI - Ember Glow: an outline around a monster's own 3D model, in the colour its nameplate uses.
 * Outline technique inspired by HeadsUp (github.com/Subligar/headsup); no code used.
 *
 * How: in the DrawIndexedPrimitive hook, before the game draws a mesh, decide whether it is a character model (a
 * declaration vertex shader, an identity WORLD because characters are skinned into world space, and a depth surface
 * bound, which skips the shadow pass) and whose it is: the character the game says it is drawing (modeldraw.hpp), or,
 * when that hook is not in, an actor found on the stack and then checked against where the mesh's vertices are. For an
 * outlined actor: mark the mesh into the stencil buffer (no colour, no depth write), then redraw it in one flat colour
 * a few times, each copy shifted a few pixels around a circle by moving the projection in clip space, where the stencil is not yet marked: only a rim outside the model shows. Each ring marks what it drew, so the
 * next (wider, fainter) ring only fills outside it. Depth testing stays the game's, so walls still hide the outline.
 * Then the game's own draw goes ahead untouched. Every state changed here is saved first and put back.
 *
 * Needs stencil bits in the depth buffer (D15S1, D24S8, D24X4S4). Without them it draws nothing and says so once.
 */
#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "Ashita.h"
#include "module.hpp"

#include <cstdint>

namespace farplaneui
{
    class EmberGlow
    {
    public:
        void Initialize(IDirect3DDevice8* device) { device_ = device; }
        // At Present: last frame's counts go to set.stats, the per-frame stencil clears start over.
        void NewFrame(GlowSet& set);
        // True while drawing an outline: our own draws come back through the hook and must be let through.
        auto Busy(void) const -> bool { return busy_; }
        // The hook, before the game's DrawIndexedPrimitive. Draws the outline when this mesh belongs to the glow set.
        void OnDrawIndexed(GlowSet& set, D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT startIndex, UINT primCount);
        // After a fault inside OnDrawIndexed: put back whatever was saved, and stop.
        void Recover(void);
        struct Saved; // the device states an outline touches; defined in emberglow.cpp

    private:
        void Outline(GlowSet& set, const GlowEntry& e, D3DPRIMITIVETYPE type, UINT minIndex, UINT numVertices, UINT startIndex, UINT primCount);
        void Save(void);
        void Restore(void);
        auto ClearStencilOnce(IDirect3DSurface8* depth) -> bool;
        // Whose model by where its vertices are: the glow entry of the nearest actor, -1 someone not outlined, -2 nobody
        // near, -3 the vertices can't be read (then the stack scan's answer stands).
        auto SpatialOwner(const GlowSet& set, DWORD vs, UINT minIndex, UINT numVertices) -> int;
        DWORD declVs_{0};
        bool declOk_{false};

        IDirect3DDevice8* device_{nullptr};
        bool busy_{false}, saved_{false};
        uintptr_t codeLo_{0}, codeHi_{0}; // FFXiMain.dll's image
        // Depth surfaces whose stencil was cleared this frame.
        IDirect3DSurface8* cleared_[4]{};
        int clearedCount_{0};
        GlowSet::Stats frame_{};
    };
} // namespace farplaneui
