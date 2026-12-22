// SPDX-License-Identifier: GPL-3.0-or-later
#include "pi/alpm.hpp"
#include "test_alpm_db.hpp"

#include <algorithm>

using namespace std::string_literals;
using pi::alpm::Handle;
using pi::alpm::PackageFile;

namespace {

/// Packs a package file. `files` are paths below its root; each holds its own name.
auto pack(const pi::tests::AlpmDb& db, const std::string& info, const std::vector<std::string>& files = {}, const std::string& script = {}) -> std::string {
    const auto stage = db.root.path() / "stage";
    std::filesystem::remove_all(stage);
    std::filesystem::create_directories(stage);
    const auto target = (db.root.path() / "test.pkg.tar").native();
    REQUIRE(pi::file_utils::write_file((stage / ".PKGINFO").native(), "arch = any\nsize = 4096\n" + info));
    std::vector<std::string> tar{"tar", "-cf", target, "-C", stage.native(), ".PKGINFO"};
    if (!script.empty()) {
        REQUIRE(pi::file_utils::write_file((stage / ".INSTALL").native(), script));
        tar.emplace_back(".INSTALL");
    }
    for (const auto& file : files) {
        std::filesystem::create_directories((stage / file).parent_path());
        REQUIRE(pi::file_utils::write_file((stage / file).native(), file));
        if (file == "usr/bin/root") {
            std::filesystem::permissions(stage / file, std::filesystem::perms::set_uid, std::filesystem::perm_options::add);
        }
        tar.push_back(file);
    }
    REQUIRE(pi::utils::run(tar).ok());
    return target;
}

auto names(const std::vector<pi::alpm::Plan::Package>& packages) {
    std::vector<std::string> result;
    for (const auto& pkg : packages) {
        result.push_back(pkg.name);
    }
    std::ranges::sort(result);
    return result;
}

}  // namespace

TEST_CASE("a package file is described with what acts on its own") {
    pi::tests::AlpmDb db;
    db.repo("core", {{.name = "glibc"}});
    const auto file   = pack(db, "pkgname = app\npkgver = 1.5-1\npkgdesc = An app\nurl = https://example.org\npackager = Someone\nbuilddate = 7\ndepend = glibc>=1\n",
          {"usr/bin/app", "usr/bin/root", "usr/share/libalpm/hooks/a.hook", "etc/sudoers.d/a", "usr/lib/systemd/system/a.service", "etc/profile.d/a.sh"},
          "post_install() { :; }\n");
    const auto handle = Handle::open(db.config);
    REQUIRE(handle);
    const auto found = handle->inspect(file);
    REQUIRE(found);
    CHECK(found->name == "app");
    CHECK(found->version == "1.5-1");
    CHECK(found->description == "An app");
    CHECK(found->url == "https://example.org");
    CHECK(found->packager == "Someone");
    CHECK(found->build_date == 7);
    CHECK(found->install_size == 4096);
    CHECK(found->file_count == 6);
    CHECK(found->depends == std::vector{"glibc>=1"s});
    CHECK(found->install_script == "post_install() { :; }\n");
    CHECK(found->claims.empty());
    using enum PackageFile::Exposure::Kind;
    const auto kind_of = [&](const std::string& path) {
        const auto it = std::ranges::find(found->exposures, path, &PackageFile::Exposure::path);
        REQUIRE(it != found->exposures.end());
        return it->kind;
    };
    CHECK(found->exposures.size() == 5);
    CHECK(kind_of("/usr/bin/root") == SetId);
    CHECK(kind_of("/usr/share/libalpm/hooks/a.hook") == Hook);
    CHECK(kind_of("/etc/sudoers.d/a") == Privileges);
    CHECK(kind_of("/usr/lib/systemd/system/a.service") == Service);
    CHECK(kind_of("/etc/profile.d/a.sh") == Login);
}

TEST_CASE("a package that takes the place of a repository package says so") {
    pi::tests::AlpmDb db;
    db.repo("core", {{.name = "sudo"}, {.name = "bash"}, {.name = "zlib"}});
    const auto claims = [&](const std::string& info) {
        const auto file   = pack(db, "pkgver = 1-1\n" + info);
        const auto handle = Handle::open(db.config);
        REQUIRE(handle);
        const auto found = handle->inspect(file);
        REQUIRE(found);
        return found->claims;
    };
    CHECK(claims("pkgname = sudo\n") == std::vector{"sudo"s});
    CHECK(claims("pkgname = app\nprovides = zlib=9\nreplaces = bash\nprovides = app-lib\n") == std::vector{"bash"s, "zlib"s});
    // to stand aside is not to take the place
    CHECK(claims("pkgname = app\nconflict = bash\n").empty());
}

TEST_CASE("the script of an installed package") {
    pi::tests::AlpmDb db;
    db.local({.name = "app", .version = "1-1"});
    db.local({.name = "plain", .version = "1-1"});
    REQUIRE(pi::file_utils::write_file((db.root.path() / "local/app-1-1/install").native(), "post_remove() { :; }\n"));
    const auto handle = Handle::open(db.config);
    REQUIRE(handle);
    CHECK_FALSE(handle->installed("missing"));
    CHECK(handle->installed("plain")->install_script.empty());
    CHECK(handle->installed("app")->version == "1-1");
    CHECK(handle->installed("app")->install_script == "post_remove() { :; }\n");
}

TEST_CASE("files that are no usable package") {
    pi::tests::AlpmDb db;
    const auto handle = Handle::open(db.config);
    REQUIRE(handle);
    CHECK_FALSE(handle->inspect((db.root.path() / "missing").native()));
    const auto text = (db.root.path() / "text.pkg.tar.zst").native();
    REQUIRE(pi::file_utils::write_file(text, "<html>"));
    CHECK_FALSE(handle->inspect(text));
    CHECK_FALSE(handle->inspect(pack(db, "pkgname = --overwrite\npkgver = 1-1\n")));
}

TEST_CASE("the plan for a package file has its dependencies and removes nothing") {
    pi::tests::AlpmDb db;
    db.repo("core", {{.name = "lib", .depends = "base"}, {.name = "base"}});
    db.local({.name = "app"});
    db.local({.name = "rival"});
    const auto plan = [&](const std::string& info) {
        auto handle = Handle::open(db.config);
        REQUIRE(handle);
        return handle->plan_file(pack(db, info));
    };
    const auto update = plan("pkgname = app\npkgver = 2-1\ndepend = lib\n");
    REQUIRE(update);
    CHECK(names(update->add) == std::vector{"app"s, "base"s, "lib"s});
    const auto app = std::ranges::find(update->add, "app"s, &pi::alpm::Plan::Package::name);
    CHECK(app->requested);
    CHECK(app->installed);
    CHECK(app->version == "2-1");

    // the same version again is a repair, not nothing to do
    CHECK(plan("pkgname = app\npkgver = 1-1\n"));

    const auto conflict = plan("pkgname = new\npkgver = 1-1\nconflict = rival\n");
    REQUIRE_FALSE(conflict);
    CHECK(conflict.error().blocked == std::vector{"rival"s});

    const auto missing = plan("pkgname = new\npkgver = 1-1\ndepend = from-the-aur\n");
    REQUIRE_FALSE(missing);
    CHECK(missing.error().error.context.contains("from-the-aur"));

    CHECK_FALSE(plan("pkgname = new\npkgver = 1-1\narch = riscv64\n"));
}
