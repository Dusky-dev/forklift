// SPDX-License-Identifier: GPL-3.0-or-later
#include "alpm_package.hpp"
#include "alpm_files.hpp"
#include "pi/alpm.hpp"
#include "pi/file_utils.hpp"
#include "pi/names.hpp"

#include <cstdlib>

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <set>
#include <span>

#include <sys/stat.h>

namespace {

/// Longer ones are not read by a person either.
constexpr std::size_t kMaxScript = 1024 * 1024;

using Kind = pi::alpm::PackageFile::Exposure::Kind;

struct Place {
    std::string_view directory;
    Kind kind;
};

/// Where a file does something on its own. /lib and /usr/lib are one directory on Arch.
constexpr std::array kPlaces{
    Place{"usr/share/libalpm/hooks/", Kind::Hook},
    Place{"etc/pacman.d/hooks/", Kind::Hook},
    Place{"etc/sudoers", Kind::Privileges},
    Place{"etc/doas", Kind::Privileges},
    Place{"etc/polkit-1/", Kind::Privileges},
    Place{"usr/share/polkit-1/rules.d/", Kind::Privileges},
    Place{"etc/pam.d/", Kind::Privileges},
    Place{"usr/lib/pam.d/", Kind::Privileges},
    Place{"usr/lib/systemd/system", Kind::Service},
    Place{"etc/systemd/system", Kind::Service},
    Place{"usr/lib/udev/rules.d/", Kind::Service},
    Place{"etc/udev/rules.d/", Kind::Service},
    Place{"usr/lib/tmpfiles.d/", Kind::Service},
    Place{"usr/lib/modules-load.d/", Kind::Service},
    Place{"etc/cron", Kind::Service},
    Place{"etc/ld.so", Kind::Login},
    Place{"etc/profile", Kind::Login},
    Place{"etc/environment", Kind::Login},
    Place{"etc/xdg/autostart/", Kind::Login},
    Place{"usr/lib/systemd/user", Kind::Login},
    Place{"etc/systemd/user", Kind::Login},
};

auto exposure(const alpm_file_t& file) -> std::optional<Kind> {
    if (S_ISREG(file.mode) && (file.mode & (S_ISUID | S_ISGID)) != 0) {
        return Kind::SetId;
    }
    const std::string_view path{file.name};
    if (path.ends_with('/')) {
        return std::nullopt;
    }
    const auto place = std::ranges::find_if(kPlaces, [path](const Place& known) { return path.starts_with(known.directory); });
    return place == kPlaces.end() ? std::nullopt : std::optional{place->kind};
}

auto expressions(const alpm_list_t* depends) -> std::vector<std::string> {
    std::vector<std::string> texts;
    pi::alpm::detail::for_each_item<const alpm_depend_t>(depends, [&](const alpm_depend_t* dep) {
        const std::unique_ptr<char, decltype(&std::free)> text{alpm_dep_compute_string(dep), &std::free};
        texts.emplace_back(pi::utils::view_or_empty(text.get()));
    });
    return texts;
}

}  // namespace

namespace pi::alpm::detail {

auto load(alpm_handle_t* handle, const char* path) -> Result<LoadedPackage> {
    alpm_pkg_t* pkg{};
    if (alpm_pkg_load(handle, path, 1, 0, &pkg) != 0) {
        return make_error(ErrorCode::ParseError, alpm_strerror(alpm_errno(handle)));
    }
    LoadedPackage loaded{pkg, &alpm_pkg_free};
    if (!utils::is_package_name(alpm_pkg_get_name(pkg))) {
        return make_error(ErrorCode::ParseError, "The package has no usable name");
    }
    return loaded;
}

}  // namespace pi::alpm::detail

namespace pi::alpm {

auto Handle::inspect(const std::string& path) const -> Result<PackageFile> {
    auto* handle = m_raw.get();
    auto loaded  = detail::load(handle, path.c_str());
    if (!loaded) {
        return std::unexpected{std::move(loaded.error())};
    }
    auto script = detail::read_member(path, ".INSTALL");
    if (!script) {
        return std::unexpected{std::move(script.error())};
    }
    auto* pkg = loaded->get();
    PackageFile result{
        .name           = alpm_pkg_get_name(pkg),
        .version        = std::string{utils::view_or_empty(alpm_pkg_get_version(pkg))},
        .description    = std::string{utils::view_or_empty(alpm_pkg_get_desc(pkg))},
        .url            = std::string{utils::view_or_empty(alpm_pkg_get_url(pkg))},
        .packager       = std::string{utils::view_or_empty(alpm_pkg_get_packager(pkg))},
        .depends        = expressions(alpm_pkg_get_depends(pkg)),
        .conflicts      = expressions(alpm_pkg_get_conflicts(pkg)),
        .install_size   = alpm_pkg_get_isize(pkg),
        .build_date     = alpm_pkg_get_builddate(pkg),
        .file_count     = {},
        .programs       = {},
        .install_script = *std::move(script),
        .exposures      = {},
        .claims         = {},
    };
    if (const auto* files = alpm_pkg_get_files(pkg)) {
        for (const auto& file : std::span{files->files, files->count}) {
            result.file_count += std::string_view{file.name}.ends_with('/') ? 0U : 1U;
            constexpr std::string_view kBin{"usr/bin/"};
            if (const std::string_view name{file.name}; name.starts_with(kBin) && name.size() > kBin.size() && !name.substr(kBin.size()).contains('/')) {
                result.programs.emplace_back('/' + std::string{name});
            }
            if (const auto kind = exposure(file)) {
                result.exposures.emplace_back(*kind, '/' + std::string{file.name});
            }
        }
    }

    std::set<std::string> claims;
    const auto claim = [&](const char* name) {
        if (!sync_repo(name).empty()) {
            claims.emplace(name);
        }
    };
    claim(alpm_pkg_get_name(pkg));
    for (const auto* list : {alpm_pkg_get_provides(pkg), alpm_pkg_get_replaces(pkg)}) {
        detail::for_each_item<const alpm_depend_t>(list, [&](const alpm_depend_t* dep) { claim(dep->name); });
    }
    result.claims.assign(claims.begin(), claims.end());
    return result;
}

auto Handle::owners(std::span<const std::string> paths) const -> std::vector<Owner> {
    std::vector<Owner> owners;
    detail::for_each_item<alpm_pkg_t>(alpm_db_get_pkgcache(alpm_get_localdb(m_raw.get())), [&](alpm_pkg_t* pkg) {
        auto* files = alpm_pkg_get_files(pkg);
        for (const auto& path : paths) {
            if (files != nullptr && alpm_filelist_contains(files, path.c_str() + 1) != nullptr) {
                owners.emplace_back(path, alpm_pkg_get_name(pkg));
            }
        }
    });
    return owners;
}

auto Handle::installed(const std::string& name) const -> std::optional<PackageFile> {
    auto* handle = m_raw.get();
    auto* pkg    = alpm_db_get_pkg(alpm_get_localdb(handle), name.c_str());
    if (pkg == nullptr) {
        return std::nullopt;
    }
    PackageFile result;
    result.name    = name;
    result.version = utils::view_or_empty(alpm_pkg_get_version(pkg));
    if (alpm_pkg_has_scriptlet(pkg) != 0) {
        const auto path = std::format("{}local/{}-{}/install", alpm_option_get_dbpath(handle), result.name, result.version);
        result.install_script = file_utils::read_whole_file(path, kMaxScript, file_utils::Links::Refuse).value_or(std::string{});
    }
    return result;
}

}  // namespace pi::alpm
