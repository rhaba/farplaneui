// Half of test_imgui_layout: the layout list as the Ashita SDK's imgui.h sees it.
// Compiled with /IAshita\plugins\sdk and nothing from Tsunagi. See test_imgui_layout.cpp.
#include "imgui.h" // the Ashita SDK copy

#include <cstddef>

struct LayoutRow
{
    const char* name;
    unsigned long long value;
};

extern const LayoutRow kSdkLayout[] = {
#define SIZE(type) {"sizeof " #type, sizeof(type)},
#define FIELD(type, member) {"offsetof " #type "::" #member, offsetof(type, member)},
#define VALUE(expr) {#expr, static_cast<unsigned long long>(expr)},
#include "test_imgui_layout.inc"
#undef SIZE
#undef FIELD
#undef VALUE
};
extern const unsigned kSdkLayoutCount = sizeof(kSdkLayout) / sizeof(kSdkLayout[0]);
