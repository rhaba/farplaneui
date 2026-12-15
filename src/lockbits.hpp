#pragma once
// Locks a texture's top level for writing and returns its bits (lr gives the pitch), or nullptr: a lock that succeeds
// without bits is unlocked again and reported as failed. Callers write through the returned pointer.
#include "Ashita.h"

#include <cstdint>

namespace farplaneui
{
    inline auto LockBits(IDirect3DTexture8* tex, D3DLOCKED_RECT& lr) -> uint8_t*
    {
        if (FAILED(tex->LockRect(0, &lr, nullptr, 0)))
            return nullptr;
        if (lr.pBits != nullptr)
            return static_cast<uint8_t*>(lr.pBits);
        tex->UnlockRect(0);
        return nullptr;
    }
} // namespace farplaneui
