#define NOMINMAX

#include "gui_style.h"
#include "imgui/imgui.h"

#include <algorithm>
#include <string>
#include <windows.h>
#include <ShlObj.h>

#pragma comment(lib, "Shell32.lib")

namespace kx::Gui {
namespace {

/// Converts 8-bit red, green and blue channels to an opaque ImGui color.
ImVec4 rgb(int red, int green, int blue) {
    return ImVec4(red / 255.f, green / 255.f, blue / 255.f, 1.f);
}

}

void loadFont(float fontSize) {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->AddFontDefault();

    char fontsPath[MAX_PATH]{};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_FONTS, nullptr, 0, fontsPath))) {
        const std::string directory = fontsPath;
        const std::string fontPath = directory + "\\bahnschrift.ttf";
        if (GetFileAttributesA(fontPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
            if (ImFont* font = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), fontSize))
                io.FontDefault = font;
        }

        // Map names and resource labels include glyphs outside ImGui's common subset.
        for (const char* file : { "\\msyh.ttc", "\\simhei.ttf", "\\simsun.ttc" }) {
            const std::string path = directory + file;
            if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES)
                continue;
            ImFontConfig fallback;
            fallback.MergeMode = true;
            if (io.Fonts->AddFontFromFileTTF(path.c_str(), fontSize, &fallback,
                                            io.Fonts->GetGlyphRangesChineseFull()))
                break;
        }
    }
}

void applyStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    ImVec4* colors = style.Colors;

    const ImVec4 background = rgb(31, 31, 32);
    const ImVec4 surface = rgb(41, 41, 43);
    const ImVec4 control = rgb(57, 57, 59);
    const ImVec4 hover = rgb(70, 69, 70);
    const ImVec4 border = rgb(91, 90, 92);
    const ImVec4 text = rgb(242, 239, 234);
    const ImVec4 mutedText = rgb(177, 174, 170);
    const ImVec4 amber = rgb(230, 173, 60);
    const ImVec4 selectedTab = rgb(143, 96, 24);

    style.WindowPadding = ImVec2(12.f, 10.f);
    style.FramePadding = ImVec2(8.f, 5.f);
    style.ItemSpacing = ImVec2(8.f, 7.f);
    style.ItemInnerSpacing = ImVec2(6.f, 4.f);
    style.ScrollbarSize = 12.f;
    style.GrabMinSize = 10.f;
    style.WindowBorderSize = 1.f;
    style.FrameBorderSize = 1.f;
    style.WindowRounding = 4.f;
    style.ChildRounding = 2.f;
    style.FrameRounding = 3.f;
    style.ScrollbarRounding = 9.f;
    style.GrabRounding = 3.f;
    style.TabRounding = 4.f;

    colors[ImGuiCol_Text] = text;
    colors[ImGuiCol_TextDisabled] = mutedText;
    colors[ImGuiCol_WindowBg] = background;
    colors[ImGuiCol_ChildBg] = background;
    colors[ImGuiCol_PopupBg] = surface;
    colors[ImGuiCol_Border] = border;
    colors[ImGuiCol_BorderShadow] = ImVec4(0.f, 0.f, 0.f, 0.f);
    colors[ImGuiCol_FrameBg] = control;
    colors[ImGuiCol_FrameBgHovered] = hover;
    colors[ImGuiCol_FrameBgActive] = border;
    colors[ImGuiCol_TitleBg] = background;
    colors[ImGuiCol_TitleBgActive] = surface;
    colors[ImGuiCol_TitleBgCollapsed] = surface;
    colors[ImGuiCol_MenuBarBg] = surface;
    colors[ImGuiCol_ScrollbarBg] = background;
    colors[ImGuiCol_ScrollbarGrab] = border;
    colors[ImGuiCol_ScrollbarGrabHovered] = mutedText;
    colors[ImGuiCol_ScrollbarGrabActive] = text;
    colors[ImGuiCol_CheckMark] = amber;
    colors[ImGuiCol_SliderGrab] = amber;
    colors[ImGuiCol_SliderGrabActive] = rgb(246, 192, 84);
    colors[ImGuiCol_Button] = control;
    colors[ImGuiCol_ButtonHovered] = hover;
    colors[ImGuiCol_ButtonActive] = border;
    colors[ImGuiCol_Header] = control;
    colors[ImGuiCol_HeaderHovered] = hover;
    colors[ImGuiCol_HeaderActive] = border;
    colors[ImGuiCol_Separator] = border;
    colors[ImGuiCol_SeparatorHovered] = mutedText;
    colors[ImGuiCol_SeparatorActive] = amber;
    colors[ImGuiCol_ResizeGrip] = ImVec4(border.x, border.y, border.z, 0.5f);
    colors[ImGuiCol_ResizeGripHovered] = mutedText;
    colors[ImGuiCol_ResizeGripActive] = amber;
    colors[ImGuiCol_Tab] = control;
    colors[ImGuiCol_TabHovered] = hover;
    colors[ImGuiCol_TabActive] = selectedTab;
    colors[ImGuiCol_TabUnfocused] = surface;
    colors[ImGuiCol_TabUnfocusedActive] = selectedTab;
    colors[ImGuiCol_TableHeaderBg] = control;
    colors[ImGuiCol_TableBorderStrong] = border;
    colors[ImGuiCol_TableBorderLight] = control;
    colors[ImGuiCol_TableRowBgAlt] = surface;
    colors[ImGuiCol_TextSelectedBg] = ImVec4(amber.x, amber.y, amber.z, 0.35f);
    colors[ImGuiCol_NavHighlight] = amber;
    colors[ImGuiCol_ModalWindowDimBg] = ImVec4(background.x, background.y, background.z, 0.75f);
}

float unloadFooterHeight() {
    return ImGui::GetFrameHeight() + 2.f * ImGui::GetStyle().ItemSpacing.y + 1.f;
}

bool drawUnloadFooter() {
    ImGui::Separator();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    constexpr float width = 104.f;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, available.x - width));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(0.f, available.y - ImGui::GetFrameHeight()));

    ImGui::PushStyleColor(ImGuiCol_Border, rgb(183, 86, 81));
    ImGui::PushStyleColor(ImGuiCol_Button, rgb(53, 39, 40));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, rgb(81, 49, 50));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, rgb(110, 58, 60));
    const bool clicked = ImGui::Button("卸载插件", ImVec2(width, 0.f));
    ImGui::PopStyleColor(4);
    return clicked;
}

} // namespace kx::Gui
