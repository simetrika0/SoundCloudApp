#include "ImGuiManager.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_opengl2.h>
#include <imgui_freetype.h>
#include <gl/GL.h>
#include "../core/Logger.hpp"

namespace platform {

ImGuiManager::ImGuiManager() = default;

ImGuiManager::~ImGuiManager() {
    Shutdown();
}

bool ImGuiManager::Init(Window& window) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    SetupStyle();

#if IMGUI_VERSION_NUM < 19200
    io.Fonts->FontBuilderIO = ImGuiFreeType::GetBuilderForFreeType();
    io.Fonts->FontBuilderFlags = ImGuiFreeTypeBuilderFlags_LightHinting;
#else
    io.Fonts->FontLoaderFlags = ImGuiFreeTypeBuilderFlags_LightHinting;
#endif

    static const ImWchar kGlyphRanges[] = {
        0x0020, 0x00FF,
        0x0100, 0x017F,
        0x2000, 0x206F,
        0x25A0, 0x25FF,
        0,
    };

    ImFont* uiFont = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeui.ttf", 18.5f, nullptr, kGlyphRanges);
    if (uiFont) {
        io.FontDefault = uiFont;
        io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\segoeuib.ttf", 24.0f, nullptr, kGlyphRanges);
        core::Logger::Info("Loaded Segoe UI (18.5px / 24px Bold) with FreeType.");
    } else {
        core::Logger::Warn("Failed to load Segoe UI; falling back to default ImGui font.");
        io.Fonts->AddFontDefault();
    }

    if (!ImGui_ImplWin32_Init(window.GetHwnd())) {
        core::Logger::Error("Failed to initialize ImGui Win32 backend.");
        return false;
    }

    if (!ImGui_ImplOpenGL2_Init()) {
        core::Logger::Error("Failed to initialize ImGui OpenGL2 backend.");
        return false;
    }

    m_Initialized = true;
    core::Logger::Info("Dear ImGui initialized with Win32 and OpenGL2 backends.");
    return true;
}

void ImGuiManager::Shutdown() {
    if (m_Initialized) {
        ImGui_ImplOpenGL2_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        m_Initialized = false;
    }
}

void ImGuiManager::BeginFrame() {
    ImGui_ImplOpenGL2_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
}

void ImGuiManager::EndFrame() {
    ImGui::EndFrame();
}

void ImGuiManager::Render() {
    ImGui::Render();
    ImGuiIO& io = ImGui::GetIO();
    glViewport(0, 0, (GLsizei)io.DisplaySize.x, (GLsizei)io.DisplaySize.y);
    glClearColor(0.10f, 0.10f, 0.12f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
}

void ImGuiManager::SetupStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    ImVec4* colors = style.Colors;

    colors[ImGuiCol_Text]                  = ImVec4(0.95f, 0.95f, 0.95f, 1.00f);
    colors[ImGuiCol_TextDisabled]          = ImVec4(0.50f, 0.50f, 0.50f, 1.00f);
    colors[ImGuiCol_WindowBg]              = ImVec4(0.12f, 0.12f, 0.14f, 1.00f);
    colors[ImGuiCol_ChildBg]               = ImVec4(0.14f, 0.14f, 0.17f, 1.00f);
    colors[ImGuiCol_PopupBg]               = ImVec4(0.15f, 0.15f, 0.18f, 0.98f);
    colors[ImGuiCol_Border]                = ImVec4(0.24f, 0.24f, 0.28f, 1.00f);
    colors[ImGuiCol_BorderShadow]          = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    colors[ImGuiCol_FrameBg]               = ImVec4(0.18f, 0.18f, 0.22f, 1.00f);
    colors[ImGuiCol_FrameBgHovered]        = ImVec4(0.25f, 0.25f, 0.30f, 1.00f);
    colors[ImGuiCol_FrameBgActive]         = ImVec4(0.30f, 0.30f, 0.36f, 1.00f);
    colors[ImGuiCol_TitleBg]               = ImVec4(0.10f, 0.10f, 0.12f, 1.00f);
    colors[ImGuiCol_TitleBgActive]         = ImVec4(0.15f, 0.15f, 0.18f, 1.00f);
    colors[ImGuiCol_TitleBgCollapsed]      = ImVec4(0.10f, 0.10f, 0.12f, 1.00f);
    colors[ImGuiCol_MenuBarBg]             = ImVec4(0.14f, 0.14f, 0.17f, 1.00f);
    colors[ImGuiCol_ScrollbarBg]           = ImVec4(0.10f, 0.10f, 0.12f, 0.60f);
    colors[ImGuiCol_ScrollbarGrab]         = ImVec4(0.30f, 0.30f, 0.35f, 1.00f);
    colors[ImGuiCol_ScrollbarGrabHovered]  = ImVec4(0.40f, 0.40f, 0.45f, 1.00f);
    colors[ImGuiCol_ScrollbarGrabActive]   = ImVec4(0.50f, 0.50f, 0.55f, 1.00f);
    colors[ImGuiCol_CheckMark]             = ImVec4(1.00f, 0.40f, 0.00f, 1.00f);
    colors[ImGuiCol_SliderGrab]            = ImVec4(1.00f, 0.35f, 0.00f, 1.00f);
    colors[ImGuiCol_SliderGrabActive]      = ImVec4(1.00f, 0.45f, 0.10f, 1.00f);
    colors[ImGuiCol_Button]                = ImVec4(0.95f, 0.33f, 0.00f, 0.90f);
    colors[ImGuiCol_ButtonHovered]         = ImVec4(1.00f, 0.42f, 0.10f, 1.00f);
    colors[ImGuiCol_ButtonActive]          = ImVec4(0.85f, 0.28f, 0.00f, 1.00f);
    colors[ImGuiCol_Header]                = ImVec4(0.22f, 0.22f, 0.27f, 1.00f);
    colors[ImGuiCol_HeaderHovered]         = ImVec4(0.30f, 0.30f, 0.36f, 1.00f);
    colors[ImGuiCol_HeaderActive]          = ImVec4(0.35f, 0.35f, 0.42f, 1.00f);
    colors[ImGuiCol_Separator]             = ImVec4(0.25f, 0.25f, 0.30f, 1.00f);
    colors[ImGuiCol_SeparatorHovered]      = ImVec4(1.00f, 0.35f, 0.00f, 0.78f);
    colors[ImGuiCol_SeparatorActive]       = ImVec4(1.00f, 0.35f, 0.00f, 1.00f);
    colors[ImGuiCol_ResizeGrip]            = ImVec4(0.26f, 0.59f, 0.98f, 0.25f);
    colors[ImGuiCol_ResizeGripHovered]     = ImVec4(0.26f, 0.59f, 0.98f, 0.67f);
    colors[ImGuiCol_ResizeGripActive]      = ImVec4(0.26f, 0.59f, 0.98f, 0.95f);
    colors[ImGuiCol_Tab]                   = ImVec4(0.18f, 0.18f, 0.22f, 0.86f);
    colors[ImGuiCol_TabHovered]            = ImVec4(0.28f, 0.28f, 0.35f, 0.80f);
    colors[ImGuiCol_TabSelected]           = ImVec4(0.24f, 0.24f, 0.30f, 1.00f);

    style.WindowRounding    = 0.0f;
    style.ChildRounding     = 0.0f;
    style.FrameRounding     = 0.0f;
    style.PopupRounding     = 0.0f;
    style.ScrollbarRounding = 0.0f;
    style.GrabRounding      = 0.0f;
    style.TabRounding       = 0.0f;
    style.WindowPadding     = ImVec2(12.0f, 12.0f);
    style.FramePadding      = ImVec2(8.0f, 5.0f);
    style.ItemSpacing       = ImVec2(8.0f, 8.0f);
    style.ScrollbarSize     = 14.0f;
}

}
