#include "Logger.hpp"
#include <windows.h>
#include <chrono>
#include <iomanip>

namespace core {

std::mutex Logger::s_Mutex;

void Logger::Init() {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    if (hOut != INVALID_HANDLE_VALUE) {
        DWORD dwMode = 0;
        if (GetConsoleMode(hOut, &dwMode)) {
            dwMode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
            SetConsoleMode(hOut, dwMode);
        }
    }
    Info("Logger initialized. Console ready.");
}

std::string Logger::CurrentTime() {
    auto now = std::chrono::system_clock::now();
    auto in_time_t = std::chrono::system_clock::to_time_t(now);
    std::stringstream ss;
    struct tm timeinfo;
    localtime_s(&timeinfo, &in_time_t);
    ss << std::put_time(&timeinfo, "%H:%M:%S");
    return ss.str();
}

void Logger::Log(LogLevel level, const std::string& message) {
    std::lock_guard<std::mutex> lock(s_Mutex);
    std::string timeStr = CurrentTime();
    HANDLE hConsole = GetStdHandle(STD_OUTPUT_HANDLE);

    switch (level) {
    case LogLevel::Debug:
        SetConsoleTextAttribute(hConsole, FOREGROUND_INTENSITY);
        std::cout << "[" << timeStr << "] [DEBUG] " << message << "\n";
        break;
    case LogLevel::Info:
        SetConsoleTextAttribute(hConsole, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
        std::cout << "[" << timeStr << "] [INFO]  " << message << "\n";
        break;
    case LogLevel::Warn:
        SetConsoleTextAttribute(hConsole, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY);
        std::cout << "[" << timeStr << "] [WARN]  " << message << "\n";
        break;
    case LogLevel::Error:
        SetConsoleTextAttribute(hConsole, FOREGROUND_RED | FOREGROUND_INTENSITY);
        std::cerr << "[" << timeStr << "] [ERROR] " << message << "\n";
        break;
    }
    SetConsoleTextAttribute(hConsole, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
}

}
