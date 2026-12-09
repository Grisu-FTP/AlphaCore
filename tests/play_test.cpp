// The seams core/play talks to a console through: the log sink, and the
// `OnlinePlatform` a login is built on. What is checked is that every failure a
// player can see is said in the platform's words, that nothing is asked of the
// platform that the step does not need, and that a key made during a login is
// handed back to the platform to make durable.

#include "core/diag/log.hpp"
#include "core/play/online.hpp"
#include "core/util/clock.hpp"
#include "framework.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace mc;

namespace {

std::vector<std::string> gLines;

void collect(const char* line)
{
    gLines.push_back(line);
}

struct TempDir {
    char path[64] = {};

    TempDir()
    {
        std::snprintf(path, sizeof(path), "/tmp/3dalpha_play_XXXXXX");
        if (::mkdtemp(path) == nullptr) {
            path[0] = '\0';
        }
    }

    ~TempDir()
    {
        if (path[0] != '\0') {
            char command[128];
            std::snprintf(command, sizeof(command), "rm -rf '%s'", path);
            if (std::system(command) != 0) {
                std::fprintf(stderr, "warning: could not clean up %s\n", path);
            }
        }
    }

    std::string at(const char* name) const { return std::string(path) + "/" + name; }
};

// A console whose every answer a test can set, and which counts what it was
// asked.
struct FakePlatform final : play::OnlinePlatform {
    bool networkUp = true;
    std::string networkError = "the radio is off";
    u32 address = 0;
    std::string name = "test:fake";
    std::string keyPath;

    int networkStarts = 0;
    int keysCommitted = 0;
    int randomCalls = 0;

    bool startNetwork(std::string* error) override
    {
        ++networkStarts;
        if (!networkUp) {
            *error = networkError;
        }
        return networkUp;
    }
    u32 localAddress() override { return address; }
    std::string identityName() override { return name; }
    std::string identityKeyPath() override { return keyPath; }
    void identityCreated() override { ++keysCommitted; }
    std::string accountName() override { return "Tester"; }
    const char* portTag() override { return "test"; }
    bool randomBytes(u8* out, usize size) override
    {
        ++randomCalls;
        for (usize i = 0; i < size; ++i) {
            out[i] = u8(i * 7 + 1);
        }
        return true;
    }
    const char* noAddressMessage() override { return "no address, in this console's words"; }
    const char* noAccountMessage() override { return "no account, in this console's words"; }
};

}  // namespace

TEST(log_lines_reach_the_sink_formatted)
{
    gLines.clear();
    diag::setLogSink(&collect);
    diag::logPrintf("game: player at %.1f, health %d", 1.5, 20);
    diag::setLogSink(nullptr);
    CHECK_EQ(gLines.size(), usize(1));
    CHECK(gLines[0] == "game: player at 1.5, health 20");
}

TEST(log_lines_without_a_sink_go_nowhere)
{
    gLines.clear();
    diag::setLogSink(nullptr);
    diag::logPrintf("dropped %d", 1);
    CHECK(gLines.empty());
}

TEST(log_lines_longer_than_the_limit_are_cut_not_split)
{
    gLines.clear();
    diag::setLogSink(&collect);
    const std::string longText(diag::kMaxLogLine * 2, 'x');
    diag::logPrintf("%s", longText.c_str());
    diag::setLogSink(nullptr);
    CHECK_EQ(gLines.size(), usize(1));
    CHECK_EQ(gLines[0].size(), diag::kMaxLogLine - 1);
}

TEST(the_clock_does_not_run_backwards)
{
    const i64 first = monotonicMillis();
    const i64 second = monotonicMillis();
    CHECK(second >= first);
}

TEST(online_refuses_an_unreadable_url_before_touching_the_network)
{
    FakePlatform platform;
    play::Online online(platform);
    online.start("", false);
    CHECK(online.stage() == play::Online::Stage::Failed);
    CHECK(online.message() == "That server address cannot be read.");
    CHECK_EQ(platform.networkStarts, 0);
}

TEST(online_says_why_the_network_did_not_start_in_the_platforms_words)
{
    FakePlatform platform;
    platform.networkUp = false;
    play::Online online(platform);
    online.start("ac.example.invalid:4000", false);
    CHECK(online.stage() == play::Online::Stage::Failed);
    CHECK(online.message() == "the radio is off");
    CHECK_EQ(platform.networkStarts, 1);
}

TEST(online_without_an_account_says_so_in_the_platforms_words)
{
    FakePlatform platform;
    platform.name.clear();
    play::Online online(platform);
    online.start("ac.example.invalid:4000", false);
    CHECK(online.stage() == play::Online::Stage::Failed);
    CHECK(online.message() == "no account, in this console's words");
    CHECK_EQ(platform.randomCalls, 0);
}

// The key is made with the platform's entropy and handed back to be committed,
// once; then, with no address ever arriving, the login gives up in the
// platform's words rather than waiting for ever.
TEST(online_makes_a_key_hands_it_back_and_gives_up_without_an_address)
{
    TempDir dir;
    CHECK(dir.path[0] != '\0');
    FakePlatform platform;
    platform.keyPath = dir.at("identity.key");
    play::Online online(platform);
    online.start("ac.example.invalid:4000", false);
    CHECK(online.stage() == play::Online::Stage::WaitingForAddress);
    CHECK(online.keyIsNew());
    CHECK(online.identity() == "test:fake");
    CHECK(platform.randomCalls > 0);
    CHECK_EQ(platform.keysCommitted, 1);

    online.pump(monotonicMillis32() + 60000);
    CHECK(online.stage() == play::Online::Stage::Failed);
    CHECK(online.message() == "no address, in this console's words");

    // The same key the second time, so nothing new to commit.
    play::Online again(platform);
    again.start("ac.example.invalid:4000", false);
    CHECK(!again.keyIsNew());
    CHECK_EQ(platform.keysCommitted, 1);
}
