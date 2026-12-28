#pragma once

#include <string>
#include <mutex>
#include <iostream>
#include <sstream>

namespace core {

enum class LogLevel {
    Debug,
    Info,
    Warn,
    Error
};

class Logger {
public:
    static void Init();
    static void Log(LogLevel level, const std::string& message);

    template<typename... Args>
    static void Debug(const std::string& fmt, Args&&... args) {
        Log(LogLevel::Debug, FormatString(fmt, std::forward<Args>(args)...));
    }

    template<typename... Args>
    static void Info(const std::string& fmt, Args&&... args) {
        Log(LogLevel::Info, FormatString(fmt, std::forward<Args>(args)...));
    }

    template<typename... Args>
    static void Warn(const std::string& fmt, Args&&... args) {
        Log(LogLevel::Warn, FormatString(fmt, std::forward<Args>(args)...));
    }

    template<typename... Args>
    static void Error(const std::string& fmt, Args&&... args) {
        Log(LogLevel::Error, FormatString(fmt, std::forward<Args>(args)...));
    }

private:
    static std::mutex s_Mutex;

    static std::string CurrentTime();

    template<typename... Args>
    static std::string FormatString(const std::string& format, Args&&... args) {
        char buf[2048];
        snprintf(buf, sizeof(buf), format.c_str(), std::forward<Args>(args)...);
        return std::string(buf);
    }
};

}
