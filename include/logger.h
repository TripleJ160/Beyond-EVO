#pragma once
// logger.h — BEYOND-EVO async file logger
// Requirements: 1.1, 1.2, 1.3, 1.4, 1.5

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>

#include <fmt/format.h>

namespace beyond_evo {

enum class LogLevel : uint8_t {
    DEBUG = 0,
    INFO  = 1,
    WARN  = 2,
    FATAL = 3,
};

class Logger {
public:
    static Logger& instance() noexcept;

    // Opens (or creates/overwrites) beyond-evo.log in the DLL's own directory.
    // Uses GetModuleFileNameW to resolve the DLL path.
    void init();

    // Opens (or creates/overwrites) the log file at log_path.
    // Useful for tests that need a custom log location.
    void init(std::filesystem::path log_path);

    // Enqueue a formatted log entry (non-blocking on the caller thread).
    template <typename... Args>
    void log(LogLevel level, fmt::format_string<Args...> fmt_str, Args&&... args) {
        try {
            std::string msg = fmt::format(fmt_str, std::forward<Args>(args)...);
            enqueue(level, std::move(msg));
        } catch (...) {
            // Silently discard — Requirement 1.3
        }
    }

    // Block until all currently-enqueued entries have been flushed to disk.
    void flush();

    // Flush remaining entries and stop the background thread.
    void shutdown();

private:
    Logger() = default;
    ~Logger() { shutdown(); }
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    // ── Ring buffer ──────────────────────────────────────────────────────────
    static constexpr size_t RING_CAPACITY = 1024; // must be power-of-two

    struct Entry {
        LogLevel    level;
        std::string message; // pre-formatted, includes timestamp
    };

    Entry                ring_[RING_CAPACITY];
    std::atomic<size_t>  head_{0}; // producer writes here
    std::atomic<size_t>  tail_{0}; // consumer reads here

    void enqueue(LogLevel level, std::string formatted_msg);

    // ── Background flush thread ──────────────────────────────────────────────
    std::thread             flush_thread_;
    std::mutex              cv_mutex_;
    std::condition_variable cv_;
    std::atomic<bool>       running_{false};
    std::atomic<bool>       initialized_{false};

    void flush_loop();
    void write_entry(const Entry& e);

    // ── File handle ──────────────────────────────────────────────────────────
    FILE* file_{nullptr};

    static const char* level_str(LogLevel l) noexcept;
    static std::string make_timestamp();
};

} // namespace beyond_evo

// ── Convenience macros ───────────────────────────────────────────────────────
#define LOG_DEBUG(...) ::beyond_evo::Logger::instance().log(::beyond_evo::LogLevel::DEBUG, __VA_ARGS__)
#define LOG_INFO(...)  ::beyond_evo::Logger::instance().log(::beyond_evo::LogLevel::INFO,  __VA_ARGS__)
#define LOG_WARN(...)  ::beyond_evo::Logger::instance().log(::beyond_evo::LogLevel::WARN,  __VA_ARGS__)
#define LOG_FATAL(...) ::beyond_evo::Logger::instance().log(::beyond_evo::LogLevel::FATAL, __VA_ARGS__)
