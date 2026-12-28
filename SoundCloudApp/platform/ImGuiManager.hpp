#pragma once

#include "Window.hpp"
#include <imgui.h>

namespace platform {

class ImGuiManager {
public:
    ImGuiManager();
    ~ImGuiManager();

    bool Init(Window& window);
    void Shutdown();

    void BeginFrame();
    void EndFrame();
    void Render();

private:
    void SetupStyle();
    bool m_Initialized = false;
};

}
