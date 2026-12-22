// SPDX-License-Identifier: GPL-3.0-or-later
#include "pi/alpm.hpp"
#include "test_alpm_db.hpp"

#include <string>
#include <vector>

using Strings = std::vector<std::string>;

TEST_CASE("relations of an installed package come from the installed packages")
{
    pi::tests::AlpmDb db;
    db.local({.name = "lib", .provides = "libfoo.so=1-64\nfoo-virtual", .files = "usr/\nusr/lib/\nusr/lib/libfoo.so"});
    db.local({.name = "zeta", .depends = "libfoo.so=1-64"});
    db.local({.name = "alpha", .depends = "lib"});
    db.local({.name = "unrelated", .depends = "glibc"});
    db.repo("core", {{.name = "lib", .provides = "other"}, {.name = "not-installed", .depends = "lib"}});

    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    const auto relations = handle->relations("lib");

    CHECK_EQ(relations.provides, Strings{"libfoo.so=1-64", "foo-virtual"});
    CHECK_EQ(relations.required_by, Strings{"alpha", "zeta"});
    CHECK_EQ(relations.files, Strings{"/usr/", "/usr/lib/", "/usr/lib/libfoo.so"});
}

TEST_CASE("relations of a package that is not installed come from the repositories")
{
    pi::tests::AlpmDb db;
    db.repo("core", {{.name = "lib", .provides = "foo-virtual"}, {.name = "tool", .depends = "foo-virtual"}});
    db.repo("extra", {{.name = "lib", .provides = "shadowed"}, {.name = "app", .depends = "lib"}});

    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    const auto relations = handle->relations("lib");

    CHECK_EQ(relations.provides, Strings{"foo-virtual"});
    CHECK_EQ(relations.required_by, Strings{"app", "tool"});
    CHECK(relations.files.empty());
}

TEST_CASE("an unknown package has no relations")
{
    const pi::tests::AlpmDb db;
    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    const auto relations = handle->relations("nothing");

    CHECK(relations.provides.empty());
    CHECK(relations.required_by.empty());
    CHECK(relations.files.empty());
}
