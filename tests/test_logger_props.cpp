// Feature: beyond-evo, Property 1: Logger format invariant
// Validates: Requirements 1.2
//
// For any severity level and message string, a log entry produced by the Logger
// SHALL contain a valid ISO-8601 timestamp, the severity label, and the original
// message body as a substring.

#include <gtest/gtest.h>
#include <rapidcheck.h>
#include <rapidcheck/gtest.h>

#include "logger.h"

#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>

namespace {

// Read the last non-empty line from a file.
std::string read_last_line(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::in);
    std::string last;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty()) last = line;
    }
    return last;
}

// Map LogLevel enum value to the padded label the Logger produces.
const char* expected_label(beyond_evo::LogLevel lvl) {
    switch (lvl) {
        case beyond_evo::LogLevel::DEBUG: return "DEBUG";
        case beyond_evo::LogLevel::INFO:  return "INFO ";
        case beyond_evo::LogLevel::WARN:  return "WARN ";
        case beyond_evo::LogLevel::FATAL: return "FATAL";
        default:                          return "?????";
    }
}

} // anonymous namespace

class LoggerFormatPropTest : public ::testing::Test {
public:
    static std::filesystem::path log_path_;

    static void SetUpTestSuite() {
        // Create a temp file path for the logger.
        log_path_ = std::filesystem::temp_directory_path() / "beyond_evo_prop_test.log";
        // Remove stale file if present.
        std::error_code ec;
        std::filesystem::remove(log_path_, ec);
        // Init the singleton logger once for the entire suite.
        beyond_evo::Logger::instance().init(log_path_);
    }

    static void TearDownTestSuite() {
        beyond_evo::Logger::instance().shutdown();
        std::error_code ec;
        std::filesystem::remove(log_path_, ec);
    }
};

std::filesystem::path LoggerFormatPropTest::log_path_;


RC_GTEST_FIXTURE_PROP(LoggerFormatPropTest, LoggerFormatInvariant, ()) {
    // Generate a random LogLevel (0–3).
    const auto level_int = *rc::gen::inRange(0, 4);
    const auto level = static_cast<beyond_evo::LogLevel>(level_int);

    // Generate a random ASCII message string, filtering out newlines and
    // carriage returns since log entries are newline-delimited.
    auto msg = *rc::gen::container<std::string>(
        rc::gen::suchThat(rc::gen::inRange<char>(0x20, 0x7F),
                          [](char c) { return c != '\n' && c != '\r'; }));

    // Ensure the message is non-empty so we have something to search for.
    RC_PRE(!msg.empty());

    // Log the message through the real Logger singleton.
    beyond_evo::Logger::instance().log(level, "{}", msg);
    beyond_evo::Logger::instance().flush();

    // Read back the last written line.
    const std::string line = read_last_line(log_path_);
    RC_ASSERT(!line.empty());

    // 1) Verify ISO-8601 timestamp prefix: YYYY-MM-DDTHH:MM:SS.mmmZ
    //    Pattern: 4-digit year, dash, 2-digit month, dash, 2-digit day, T,
    //             2-digit hour, colon, 2-digit minute, colon, 2-digit second,
    //             dot, 3-digit milliseconds, Z
    const std::regex iso8601_re(
        R"(^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z)");
    RC_ASSERT(std::regex_search(line, iso8601_re));

    // 2) Verify the severity label appears in brackets.
    const std::string label_bracket =
        std::string("[") + expected_label(level) + "]";
    RC_ASSERT(line.find(label_bracket) != std::string::npos);

    // 3) Verify the original message is a substring of the line.
    RC_ASSERT(line.find(msg) != std::string::npos);
}
