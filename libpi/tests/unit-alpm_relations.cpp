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

TEST_CASE("an installed package names who only optionally depends on it")
{
    pi::tests::AlpmDb db;
    db.local({.name = "lib", .provides = "foo-virtual"});
    db.local({.name = "viewer", .optdepends = "foo-virtual: previews"});
    db.local({.name = "both", .depends = "lib", .optdepends = "foo-virtual"});

    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    const auto relations = handle->relations("lib");

    CHECK_EQ(relations.required_by, Strings{"both"});
    CHECK_EQ(relations.optional_for, Strings{"viewer"});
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

TEST_CASE("a package that is not installed lists its files from the downloaded file lists")
{
    pi::tests::AlpmDb db;
    db.repo("core", {{.name = "lib", .version = "2-1"}});
    db.repo("extra", {{.name = "lib", .version = "9-1"}});
    db.file_lists("core", {{.name = "lib", .version = "1-1", .files = "usr/\nusr/lib.so"}});
    db.file_lists("extra", {{.name = "lib", .version = "9-1", .files = "usr/shadowed"}});

    const auto list = pi::alpm::file_list(db.config, "lib");

    CHECK(list.downloaded);
    CHECK_EQ(list.version, "1-1");
    CHECK_EQ(list.files, Strings{"/usr/", "/usr/lib.so"});
}

TEST_CASE("without downloaded file lists there is nothing to list")
{
    pi::tests::AlpmDb db;
    db.repo("core", {{.name = "lib"}});

    const auto list = pi::alpm::file_list(db.config, "lib");

    CHECK_FALSE(list.downloaded);
    CHECK(list.files.empty());
}

TEST_CASE("downloaded file lists can lack a new package")
{
    pi::tests::AlpmDb db;
    db.repo("core", {{.name = "fresh"}});
    db.file_lists("core", {{.name = "other"}});

    const auto list = pi::alpm::file_list(db.config, "fresh");

    CHECK(list.downloaded);
    CHECK(list.files.empty());
}

TEST_CASE("file lists of packages with similar names are told apart")
{
    pi::tests::AlpmDb db;
    db.repo("core", {{.name = "lib"}});
    db.file_lists("core", {{.name = "lib-extra", .files = "usr/wrong"}, {.name = "lib", .files = "usr/right"}});

    const auto list = pi::alpm::file_list(db.config, "lib");

    CHECK_EQ(list.files, Strings{"/usr/right"});
}
