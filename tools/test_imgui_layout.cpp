/**
 * Offline test: do the ImGui data layouts FarplaneUI is compiled against (the Ashita SDK's
 * imgui.h) equal the ones in Tsunagi's vendored Dear ImGui?
 *
 * They must, because FarplaneUI hands ImVec2, ImGuiIO&, ImGuiStyle&, ImFont* and friends straight
 * across to whichever ImGui is drawing. A mismatch here would be memory corruption in game.
 *
 * The same list (test_imgui_layout.inc) is compiled twice, once per header, in separate files
 * because both headers define the same type names.
 *
 * Build and run from the repo root (x86 developer prompt), with Tsunagi checked out beside it:
 *   cl /nologo /c /std:c++latest /EHsc /W3 /Itools /IAshita\plugins\sdk tools\test_imgui_layout_sdk.cpp /Foout\test\layout_sdk.obj
 *   cl /nologo /c /std:c++latest /EHsc /W3 /Itools /I..\tsunagi\third_party\imgui /I..\tsunagi\src\render ^
 *      /DIMGUI_USER_CONFIG=\"imconfig_tsunagi.h\" tools\test_imgui_layout.cpp /Foout\test\layout_main.obj
 *   link /nologo out\test\layout_sdk.obj out\test\layout_main.obj /OUT:out\test\test_imgui_layout.exe && out\test\test_imgui_layout.exe
 */
#include "imgui.h" // Tsunagi's vendored copy

#include <cstddef>
#include <cstdio>
#include <cstring>

struct LayoutRow
{
    const char* name;
    unsigned long long value;
};

extern const LayoutRow kSdkLayout[];
extern const unsigned kSdkLayoutCount;

static const LayoutRow kOurLayout[] = {
#define SIZE(type) {"sizeof " #type, sizeof(type)},
#define FIELD(type, member) {"offsetof " #type "::" #member, offsetof(type, member)},
#define VALUE(expr) {#expr, static_cast<unsigned long long>(expr)},
#include "test_imgui_layout.inc"
#undef SIZE
#undef FIELD
#undef VALUE
};

int main()
{
    const unsigned ours = sizeof(kOurLayout) / sizeof(kOurLayout[0]);
    int failed          = 0;
    if (ours != kSdkLayoutCount)
    {
        std::printf("FAIL row counts differ: sdk %u, vendored %u\n", kSdkLayoutCount, ours);
        return 1;
    }
    for (unsigned i = 0; i < ours; ++i)
    {
        if (std::strcmp(kOurLayout[i].name, kSdkLayout[i].name) != 0 || kOurLayout[i].value != kSdkLayout[i].value)
        {
            std::printf("FAIL %-44s sdk %llu, vendored %llu\n", kSdkLayout[i].name, kSdkLayout[i].value, kOurLayout[i].value);
            ++failed;
        }
    }
    std::printf("vendored Dear ImGui %s (%d)\n", IMGUI_VERSION, IMGUI_VERSION_NUM);
    std::printf(failed == 0 ? "test_imgui_layout: %u layout facts identical\n" : "test_imgui_layout: %d of %u differ\n", failed == 0 ? ours : failed, ours);
    return failed == 0 ? 0 : 1;
}
