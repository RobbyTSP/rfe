#pragma once
#include <string>
#include <fstream>
#include <mutex>

namespace rfe {

class Logger {
public:
    static Logger& instance();

    bool init(const std::string& path = "debug.log");
    void shutdown();

#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 3, 4)))
#endif
    void log(const char* tag, const char* fmt, ...);

private:
    Logger() = default;
    ~Logger();

    std::ofstream file_;
    std::mutex mutex_;
    bool initialized_ = false;
};

} // namespace rfe

#define RFE_LOG(tag, ...) ::rfe::Logger::instance().log(tag, __VA_ARGS__)
