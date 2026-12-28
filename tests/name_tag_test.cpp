// When the `#A456` behind a name is shown. See core/net/name_tag.hpp.

#include "framework.hpp"

#include "core/net/name_tag.hpp"

using namespace mc;

TEST(a_name_loses_only_a_tag_the_server_made)
{
    CHECK(net::untagged("Steve#A456") == "Steve");
    CHECK(net::untagged("Steve") == "Steve");
    CHECK(net::untagged("Steve#a456") == "Steve#a456");
    CHECK(net::untagged("Steve#A45") == "Steve#A45");
    CHECK(net::untagged("Steve#A45G") == "Steve#A45G");
    CHECK(net::untagged("#A456") == "#A456");  // nothing would be left
    CHECK(net::untagged("") == "");
}

TEST(a_tag_is_shown_only_while_a_name_is_shared)
{
    net::NameList names;
    names.add("Grisu");
    names.add("Steve#A456");
    CHECK(names.shown("Steve#A456") == "Steve");
    CHECK(names.shown("Grisu") == "Grisu");

    names.add("Steve#C3D4");
    CHECK(names.shown("Steve#A456") == "Steve#A456");
    CHECK(names.shown("Steve#C3D4") == "Steve#C3D4");

    // Somebody with an account and that name is a second Steve too.
    names.clear();
    names.add("Steve");
    CHECK(names.shown("Steve#A456") == "Steve#A456");
    CHECK(names.shown("Steve") == "Steve");
}
