#pragma once

#include <string_view>
#include <Windows.h>

namespace farplaneui::renderhook
{
    inline auto ExecutableImage(void* address, HMODULE owner) -> bool
    {
        MEMORY_BASIC_INFORMATION info{};
        if (owner == nullptr || ::VirtualQuery(address, &info, sizeof(info)) == 0 || info.State != MEM_COMMIT ||
            info.Type != MEM_IMAGE || info.AllocationBase != owner || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0)
            return false;
        const DWORD access = info.Protect & 0xFFu;
        return access == PAGE_EXECUTE || access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY;
    }

    // A hook may remain in a shared vtable, or in another plugin's forwarding chain.
    constexpr auto MustPin(bool hasSlot, bool ownsSlot, bool restored) -> bool
    {
        return hasSlot && (!ownsSlot || !restored);
    }

    class Lifetime
    {
        bool forwardingOnly_{false};
    public:
        void RetainForwarder() { forwardingOnly_ = true; }
        auto CanInstall() const -> bool { return !forwardingOnly_; }
    };
    inline auto IsD3D8(std::string_view path) -> bool
    {
        const auto slash = path.find_last_of("\\/");
        if (slash != std::string_view::npos) path.remove_prefix(slash + 1);
        constexpr std::string_view name = "d3d8.dll";
        if (path.size() != name.size()) return false;
        for (size_t i = 0; i < name.size(); ++i)
        {
            const char c = path[i];
            if ((c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c) != name[i]) return false;
        }
        return true;
    }

    // The COM method signature is the same for native D3D8 and its wrappers.
    // Ownership is established from the live function address, never from an installed file.
    inline auto Supported(std::string_view ownerPath, bool ashitaOwner, bool executableImage) -> bool
    {
        return executableImage && !ownerPath.empty() && (ashitaOwner || IsD3D8(ownerPath));
    }
}
