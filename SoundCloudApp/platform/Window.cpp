#include "Window.hpp"
#include "../core/Logger.hpp"
#include "../resource.h"
#include <gl/GL.h>

extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace platform {

Window::Window(const std::wstring& title, int width, int height)
    : m_Title(title), m_Width(width), m_Height(height), m_HInstance(GetModuleHandleW(nullptr)) {}

Window::~Window() {
    Shutdown();
}

bool Window::Init() {

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    if (!CreateWin32Window()) {
        core::Logger::Error("Failed to create Win32 window.");
        return false;
    }

    if (!InitWglOpenGL()) {
        core::Logger::Error("Failed to initialize WGL OpenGL 2.1 context.");
        return false;
    }

    m_Running = true;
    ShowWindow(m_Hwnd, SW_SHOW);
    UpdateWindow(m_Hwnd);

    core::Logger::Info("Win32 Window and WGL OpenGL2 context successfully initialized.");
    return true;
}

void Window::Shutdown() {
    if (m_Hglrc) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(m_Hglrc);
        m_Hglrc = nullptr;
    }
    if (m_Hdc && m_Hwnd) {
        ReleaseDC(m_Hwnd, m_Hdc);
        m_Hdc = nullptr;
    }
    if (m_Hwnd) {
        DestroyWindow(m_Hwnd);
        m_Hwnd = nullptr;
    }
    if (m_HInstance) {
        UnregisterClassW(L"SoundCloudPlayerWindowClass", m_HInstance);
    }
    m_Running = false;
}

bool Window::CreateWin32Window() {
    WNDCLASSEXW wc = { sizeof(WNDCLASSEXW), CS_CLASSDC, WndProc, 0L, 0L, m_HInstance, nullptr, nullptr, nullptr, nullptr, L"SoundCloudPlayerWindowClass", nullptr };
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon   = static_cast<HICON>(LoadImageW(m_HInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED));
    wc.hIconSm = static_cast<HICON>(LoadImageW(m_HInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    if (!RegisterClassExW(&wc)) {
        return false;
    }

    int screenWidth = GetSystemMetrics(SM_CXSCREEN);
    int screenHeight = GetSystemMetrics(SM_CYSCREEN);
    int posX = (screenWidth - m_Width) / 2;
    int posY = (screenHeight - m_Height) / 2;

    m_Hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        m_Title.c_str(),
        WS_POPUP | WS_THICKFRAME,
        posX, posY,
        m_Width, m_Height,
        nullptr, nullptr, wc.hInstance, this
    );

    return (m_Hwnd != nullptr);
}

bool Window::InitWglOpenGL() {
    m_Hdc = GetDC(m_Hwnd);
    if (!m_Hdc) return false;

    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(PIXELFORMATDESCRIPTOR);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;

    int pixelFormat = ChoosePixelFormat(m_Hdc, &pfd);
    if (!pixelFormat) return false;

    if (!SetPixelFormat(m_Hdc, pixelFormat, &pfd)) return false;

    m_Hglrc = wglCreateContext(m_Hdc);
    if (!m_Hglrc) return false;

    if (!wglMakeCurrent(m_Hdc, m_Hglrc)) return false;

    return true;
}

bool Window::ProcessMessages() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            m_Running = false;
            return false;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return m_Running;
}

void Window::Swap() {
    if (m_Hdc) {
        SwapBuffers(m_Hdc);
    }
}

LRESULT CALLBACK Window::WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
        return true;
    }

    Window* window = nullptr;
    if (msg == WM_NCCREATE) {
        CREATESTRUCTW* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<Window*>(cs->lpCreateParams);
        SetWindowLongPtrW(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    } else {
        window = reinterpret_cast<Window*>(GetWindowLongPtrW(hWnd, GWLP_USERDATA));
    }

    switch (msg) {

    case WM_NCCALCSIZE:
        if (wParam == TRUE) {

            NCCALCSIZE_PARAMS* p = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);

            if (window && window->IsMaximized()) {

                int border = GetSystemMetrics(SM_CXFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
                p->rgrc[0].left   += border;
                p->rgrc[0].top    += border;
                p->rgrc[0].right  -= border;
                p->rgrc[0].bottom -= border;
            }
            return 0;
        }
        break;
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED && window) {
            window->m_Width = LOWORD(lParam);
            window->m_Height = HIWORD(lParam);
            if (window->m_ResizeCallback) {
                window->m_ResizeCallback(window->m_Width, window->m_Height);
            }
        }
        return 0;
    case WM_CLOSE:
        if (window) {
            window->RequestClose();
        }
        DestroyWindow(hWnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

void Window::Minimize() {
    ShowWindow(m_Hwnd, SW_MINIMIZE);
}

void Window::ToggleMaximize() {
    WINDOWPLACEMENT wp = {};
    wp.length = sizeof(WINDOWPLACEMENT);
    GetWindowPlacement(m_Hwnd, &wp);
    ShowWindow(m_Hwnd, (wp.showCmd == SW_MAXIMIZE) ? SW_RESTORE : SW_MAXIMIZE);
}

}
