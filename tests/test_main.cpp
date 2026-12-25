// Minimal self-contained test harness.
#include <cstdio>
#include <filesystem>
#include <initializer_list>
#include <string>
#include <system_error>
#include <vector>

#include "core/launch_options.h"

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(condition)                                                         \
    do {                                                                         \
        ++g_checks;                                                              \
        if (!(condition)) {                                                      \
            ++g_failures;                                                        \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                        \
    } while (0)

bool parse(std::initializer_list<const char*> args, sb::LaunchOptions& out, std::string& error) {
    std::vector<const char*> argv{"signal_below"};
    argv.insert(argv.end(), args.begin(), args.end());
    return sb::parse_launch_options(static_cast<int>(argv.size()), argv.data(), out, error);
}

bool rejects(std::initializer_list<const char*> args) {
    sb::LaunchOptions options;
    std::string error;
    return !parse(args, options, error) && !error.empty();
}

void test_launch_options() {
    sb::LaunchOptions options;
    std::string error;

    CHECK(parse({}, options, error));
    CHECK(options.screenshot_path.empty());
    CHECK(options.exit_after == 0);
    CHECK(!options.help);

    CHECK(parse({"--screenshot", "a.png", "--screenshot-frame", "7", "--exit-after", "9"}, options, error));
    CHECK(options.screenshot_path == "a.png");
    CHECK(options.screenshot_frame == 7);
    CHECK(options.exit_after == 9);

    CHECK(parse({"--help"}, options, error));
    CHECK(options.help);

    CHECK(rejects({"--nope"}));
    CHECK(rejects({"--screenshot"}));
    CHECK(rejects({"--screenshot", "a.jpg"}));
    CHECK(rejects({"--screenshot", ".png"}));
    CHECK(rejects({"--exit-after", "0"}));
    CHECK(rejects({"--exit-after", "-1"}));
    CHECK(rejects({"--exit-after", "3x"}));
    CHECK(rejects({"--exit-after", ""}));
    CHECK(rejects({"--exit-after", "99999999999999999999"}));
    CHECK(rejects({"--screenshot-frame", "3"}));
    CHECK(rejects({"--screenshot", "a.png", "--exit-after", "2"}));
}

void test_frame_schedule() {
    sb::LaunchOptions options;
    CHECK(!sb::should_capture(options, 5));
    CHECK(!sb::should_exit(options, 1000000));

    options.screenshot_path = "a.png";
    options.screenshot_frame = 3;
    options.exit_after = 4;
    CHECK(!sb::should_capture(options, 2));
    CHECK(sb::should_capture(options, 3));
    CHECK(!sb::should_capture(options, 4));
    CHECK(!sb::should_exit(options, 3));
    CHECK(sb::should_exit(options, 4));
}

// Windows user folders may hold non-ASCII names. fopen only finds them if the
// process code page is UTF-8, which cmake/utf8.manifest sets.
void test_utf8_paths() {
    const char* name = "sb_test_\xC3\xBC_\xD8\xB3.tmp";  // u-umlaut and Arabic seen
    std::FILE* file = nullptr;
#ifdef _MSC_VER
    if (fopen_s(&file, name, "wb") != 0) file = nullptr;
#else
    file = std::fopen(name, "wb");
#endif
    CHECK(file != nullptr);
    if (file != nullptr) std::fclose(file);

    const std::filesystem::path path = std::filesystem::u8path(name);
    std::error_code ignored;
    CHECK(std::filesystem::exists(path, ignored));
    std::filesystem::remove(path, ignored);
}

}  // namespace

int main() {
    test_launch_options();
    test_frame_schedule();
    test_utf8_paths();
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
