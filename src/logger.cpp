// logger.cpp — BEYOND-EVO async file logger implementation
// Requirements: 1.1, 1.2, 1.3, 1.4, 1.5

#include "logger.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <ctime>
#include <stdexcept>

#include <fmt/format.h>

namespace beyond_evo {

// ── Singleton ────────────────────────────────────────────────────────────────
Logger& Logger::instance() noexcept {
    static Logger s_instance;
    return s_instance;
}

// ── init (DLL directory auto-resolve) ─────────────────────────────────────────
void Logger::init() {
    // Resolve the DLL's own directory via GetModuleFileNameW — Requirement 1.1
    HMODULE hm = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&Logger::instance),
        &hm);
    wchar_t path_buf[MAX_PATH]{};
    GetModuleFileNameW(hm, path_buf, MAX_PATH);
    std::filesystem::path log_path = std::filesystem::path(path_buf).parent_path() / L"beyond-evo.log";
    init(std::move(log_path));
}

// ── init (explicit path) ─────────────────────────────────────────────────────
void Logger::init(std::filesystem::path log_path) {
    if (initialized_.exchange(true)) return; // guard double-init

    // Create or overwrite the log file — Requirement 1.1
    file_ = _wfopen(log_path.c_str(), L"w");
    if (!file_) {
        // Cannot open log — silently continue (Requirement 1.3)
        initialized_.store(false);
        return;
    }

    running_.store(true);
    flush_thread_ = std::thread(&Logger::flush_loop, this);
}

// ── shutdown ─────────────────────────────────────────────────────────────────
void Logger::shutdown() {
    if (!running_.exchange(false)) return;
    cv_.notify_all();
    if (flush_thread_.joinable()) flush_thread_.join();
    if (file_) {
        fflush(file_);
        fclose(file_);
        file_ = nullptr;
    }
    head_.store(0, std::memory_order_release);
    tail_.store(0, std::memory_order_release);
    initialized_.store(false, std::memory_order_release);
}

// ── flush (public, blocking) ─────────────────────────────────────────────────
void Logger::flush() {
    // Spin until the consumer catches up to the current producer head.
    size_t target = head_.load(std::memory_order_acquire);
    cv_.notify_all();
    while (tail_.load(std::memory_order_acquire) < target) {
        std::this_thread::yield();
    }
    if (file_) fflush(file_);
}

// ── enqueue (SPSC lock-free) ─────────────────────────────────────────────────
void Logger::enqueue(LogLevel level, std::string formatted_msg) {
    if (!initialized_.load(std::memory_order_acquire)) return;

    size_t head = head_.load(std::memory_order_relaxed);
    size_t next = (head + 1) & (RING_CAPACITY - 1);

    // If the ring is full, silently drop — Requirement 1.3
    if (next == tail_.load(std::memory_order_acquire)) return;

    ring_[head].level   = level;
    ring_[head].message = std::move(formatted_msg);

    head_.store(next, std::memory_order_release);
    cv_.notify_one();
}

// ── flush_loop (background thread, wakes every 16ms) ─────────────────────────
void Logger::flush_loop() {
    using namespace std::chrono_literals;
    while (running_.load(std::memory_order_acquire)) {
        {
            std::unique_lock<std::mutex> lk(cv_mutex_);
            cv_.wait_for(lk, 16ms);
        }
        // Drain all available entries
        size_t tail = tail_.load(std::memory_order_relaxed);
        size_t head = head_.load(std::memory_order_acquire);
        while (tail != head) {
            try {
                write_entry(ring_[tail]);
            } catch (...) {
                // Silently discard I/O errors — Requirement 1.3
            }
            tail = (tail + 1) & (RING_CAPACITY - 1);
            tail_.store(tail, std::memory_order_release);
            head = head_.load(std::memory_order_acquire);
        }
        if (file_) {
            try { fflush(file_); } catch (...) {}
        }
    }
    // Final drain on shutdown
    size_t tail = tail_.load(std::memory_order_relaxed);
    size_t head = head_.load(std::memory_order_acquire);
    while (tail != head) {
        try { write_entry(ring_[tail]); } catch (...) {}
        tail = (tail + 1) & (RING_CAPACITY - 1);
        tail_.store(tail, std::memory_order_release);
        head = head_.load(std::memory_order_acquire);
    }
    if (file_) { try { fflush(file_); } catch (...) {} }
}

// ── write_entry ───────────────────────────────────────────────────────────────
void Logger::write_entry(const Entry& e) {
    if (!file_) return;
    // Format: "2025-07-14T12:34:56.789Z [INFO ] message\n"
    // Timestamp is embedded in e.message by make_timestamp() called in enqueue path.
    // Actually we build the full line here so the timestamp is accurate at write time.
    // (The timestamp was captured at enqueue time and stored in e.message already.)
    try {
        std::string line = fmt::format("{} [{}] {}\n",
            make_timestamp(),
            level_str(e.level),
            e.message);
        fputs(line.c_str(), file_);
    } catch (...) {
        // Silently discard — Requirement 1.3
    }
}

// ── Helpers ───────────────────────────────────────────────────────────────────
const char* Logger::level_str(LogLevel l) noexcept {
    switch (l) {
        case LogLevel::DEBUG: return "DEBUG";
        case LogLevel::INFO:  return "INFO ";
        case LogLevel::WARN:  return "WARN ";
        case LogLevel::FATAL: return "FATAL";
        default:              return "?????";
    }
}

std::string Logger::make_timestamp() {
    // ISO-8601 with milliseconds — Requirement 1.2
    using clock = std::chrono::system_clock;
    auto now    = clock::now();
    auto ms     = std::chrono::duration_cast<std::chrono::milliseconds>(
                      now.time_since_epoch()) % 1000;
    std::time_t t = clock::to_time_t(now);
    std::tm     tm_buf{};
    gmtime_s(&tm_buf, &t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%FT%T", &tm_buf);
    return fmt::format("{}.{:03d}Z", buf, static_cast<int>(ms.count()));
}

} // namespace beyond_evo
