// The local profiles: what a console starts with, what it keeps, and that a deleted one
// stays deleted.

#include "core/io/posix_file_system.hpp"
#include "core/play/local_profiles.hpp"
#include "framework.hpp"

#include <cstdio>
#include <string>
#include <unistd.h>

using namespace mc;
using namespace mc::play;

namespace {

using Refusal = LocalProfiles::Refusal;

// A file of this test's own, gone with it.
struct TempFile {
    std::string path;
    explicit TempFile(const char* name)
        : path("/tmp/alphacore_" + std::string(name) + "_" + std::to_string(::getpid()))
    {
        std::remove(path.c_str());
    }
    ~TempFile() { std::remove(path.c_str()); }
    void write(const std::string& text) const
    {
        std::FILE* file = std::fopen(path.c_str(), "wb");
        CHECK(file != nullptr);
        std::fwrite(text.data(), 1, text.size(), file);
        std::fclose(file);
    }
};

std::string names(const LocalProfiles& profiles)
{
    std::string out;
    for (const LocalProfile& profile : profiles.list()) {
        out += std::to_string(profile.number) + "=" + profile.name + ";";
    }
    return out;
}

}  // namespace

TEST(a_console_without_profiles_starts_with_four_guests)
{
    io::PosixFileSystem fs;
    TempFile file("profiles_new");
    LocalProfiles profiles;
    CHECK(!profiles.load(fs, file.path));
    CHECK_EQ(names(profiles), std::string("1=Guest 1;2=Guest 2;3=Guest 3;4=Guest 4;"));
}

TEST(deleted_guests_do_not_come_back)
{
    io::PosixFileSystem fs;
    TempFile file("profiles_deleted");
    LocalProfiles profiles;
    profiles.load(fs, file.path);
    CHECK(profiles.remove(2));
    CHECK(!profiles.remove(2));
    CHECK(profiles.rename(3, "Anna") == Refusal::None);
    CHECK(profiles.save(fs, file.path));

    LocalProfiles again;
    CHECK(again.load(fs, file.path));
    CHECK_EQ(names(again), std::string("1=Guest 1;3=Anna;4=Guest 4;"));
    for (const int number : {1, 3, 4}) {
        CHECK(again.remove(number));
    }
    CHECK(again.save(fs, file.path));
    CHECK(profiles.load(fs, file.path));
    CHECK(profiles.list().empty());
}

// A world knows them by the number, so a new one must not find a deleted one's pack.
TEST(a_profiles_number_is_never_used_twice)
{
    io::PosixFileSystem fs;
    TempFile file("profiles_numbers");
    LocalProfiles profiles;
    int number = 0;
    CHECK(profiles.add("Anna", &number) == Refusal::None);
    CHECK_EQ(number, 5);
    CHECK(profiles.remove(5));
    CHECK(profiles.save(fs, file.path));
    LocalProfiles again;
    again.load(fs, file.path);
    CHECK(again.add("Ben", &number) == Refusal::None);
    CHECK_EQ(number, 6);
    CHECK(again.find(5) == nullptr);
    CHECK_EQ(again.find(6)->name, std::string("Ben"));
}

TEST(a_profiles_name_is_one_line_and_nobody_elses)
{
    CHECK_EQ(LocalProfiles::cleanName("  Anna B \n"), std::string("Anna B"));
    CHECK_EQ(LocalProfiles::cleanName("a\nname=b"), std::string("aname=b"));
    CHECK_EQ(LocalProfiles::cleanName("\xC2\xA7" "4red"), std::string("4red"));
    CHECK_EQ(LocalProfiles::cleanName("J\xC3\xBCrgen"), std::string("J\xC3\xBCrgen"));
    CHECK_EQ(LocalProfiles::cleanName("0123456789abcdefgh"), std::string("0123456789abcdef"));
    CHECK_EQ(LocalProfiles::cleanName(" \t "), std::string());

    LocalProfiles profiles;
    CHECK_EQ(profiles.freeName(), std::string("Guest 5"));
    CHECK(profiles.add("") == Refusal::Empty);
    CHECK(profiles.add(" Guest 2 ") == Refusal::Taken);
    CHECK(profiles.rename(1, "Guest 2") == Refusal::Taken);
    CHECK(profiles.rename(1, "Guest 1") == Refusal::None);
    CHECK(profiles.rename(9, "Anna") == Refusal::Unknown);
    CHECK_EQ(names(profiles), std::string("1=Guest 1;2=Guest 2;3=Guest 3;4=Guest 4;"));
    profiles.remove(2);
    CHECK_EQ(profiles.freeName(), std::string("Guest 2"));
    while (!profiles.full()) {
        CHECK(profiles.add(profiles.freeName()) == Refusal::None);
    }
    CHECK_EQ(int(profiles.list().size()), LocalProfiles::kMax);
    CHECK(profiles.add("Anna") == Refusal::Full);
}

// Edited on a PC, or cut short: what can be read of it counts, and nothing is made up.
TEST(a_damaged_profile_file_is_read_as_far_as_it_goes)
{
    io::PosixFileSystem fs;
    TempFile file("profiles_damaged");
    LocalProfiles profiles;
    file.write("");
    CHECK(profiles.load(fs, file.path));
    CHECK(profiles.list().empty());
    file.write("next=2\r\nname=Nobody\r\nprofile=x\r\nname=Bad\r\nprofile=9\r\nname=Anna\r\n"
               "name=Twice\r\nprofile=9\r\nname=Again\r\nprofile=70000\r\nname=Far\r\n"
               "profile=1\r\nname=\r\nprofile=3");
    CHECK(profiles.load(fs, file.path));
    CHECK_EQ(names(profiles), std::string("9=Anna;"));
    int number = 0;
    CHECK(profiles.add("Ben", &number) == Refusal::None);
    CHECK_EQ(number, 10);
}
