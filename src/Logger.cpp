#include "rfe/Logger.hpp"
#include <cstdarg>
#include <cstdio>
#include <chrono>
#include <iomanip>
#include <iostream>

namespace rfe {

Logger& Logger::instance() {
    static Logger inst;
    return inst;
}

Logger::~Logger() {
    shutdown();
}

bool Logger::init(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_.is_open()) file_.close();
    initialized_ = false;
    file_.clear();
    file_.open(path, std::ios::out | std::ios::trunc);
    if (!file_.is_open()) {
        std::cerr << "[RFE Logger] Failed to open " << path << "\n";
        return false;
    }
    initialized_ = true;
    file_ << "=== RFE (Rocolly Foxy Engine) Debug Log ===\n";
    file_.flush();
    return true;
}

void Logger::shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_.is_open()) {
        file_ << "=== RFE Log Closed ===\n";
        file_.flush();
        file_.close();
    }
    initialized_ = false;
}

void Logger::log(const char* tag, const char* fmt, ...) {
    const char* safeTag = tag ? tag : "RFE";
    char msgBuf[2048];
    msgBuf[0] = '\0';
    if (fmt) {
        va_list args;
        va_start(args, fmt);
        int written = std::vsnprintf(msgBuf, sizeof(msgBuf), fmt, args);
        va_end(args);
        if (written < 0) {
            std::snprintf(msgBuf, sizeof(msgBuf), "<format error>");
        }
    }

    auto now = std::chrono::system_clock::now();
    auto tt = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    std::tm tmBuf{};
    localtime_r(&tt, &tmBuf);

    char timeBuf[32];
    std::snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d.%03lld",
                  tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec, static_cast<long long>(ms.count()));

    std::lock_guard<std::mutex> lock(mutex_);
    if (initialized_ && file_.is_open()) {
        file_ << "[" << timeBuf << "] [" << safeTag << "] " << msgBuf << "\n";
        file_.flush();
    }
    std::cout << "[" << safeTag << "] " << msgBuf << "\n";
}

} // namespace rfe
