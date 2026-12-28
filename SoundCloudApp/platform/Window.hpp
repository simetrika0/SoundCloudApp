#pragma once

#include <windows.h>
#include <string>
#include <functional>

namespace platform {

class Window {
public:
    Window(const std::wstring& title, int width, int height);
    ~Window();

    bool Init();
    void Shutdown();

    bool ProcessMessages();
    void Swap();

    HWND GetHwnd() const { return m_Hwnd; }
    HDC GetHdc() const { return m_Hdc; }
    HGLRC GetHglrc() const { return m_Hglrc; }

    int GetWidth() const { return m_Width; }
    int GetHeight() const { return m_Height; }

    bool IsRunning() const { return m_Running; }
    void RequestClose() { m_Running = false; }

    bool IsMaximized() const {
        return m_Hwnd && IsZoomed(m_Hwnd);
    }
    void Minimize();
    void ToggleMaximize();

    using ResizeCallback = std::function<void(int width, int height)>;
    void SetResizeCallback(ResizeCallback cb) { m_ResizeCallback = cb; }

private:
    static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateWin32Window();
    bool InitWglOpenGL();

    std::wstring m_Title;
    int m_Width = 1200;
    int m_Height = 750;
    bool m_Running = false;

    HWND m_Hwnd = nullptr;
    HDC m_Hdc = nullptr;
    HGLRC m_Hglrc = nullptr;
    HINSTANCE m_HInstance = nullptr;

    ResizeCallback m_ResizeCallback;
};

}
