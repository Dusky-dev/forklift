// SPDX-License-Identifier: GPL-3.0-or-later
#include "pi/alpm.hpp"
#include "alpm_compat.hpp"
#include "alpm_depends.hpp"
#include "alpm_files.hpp"
#include "pi/string_utils.hpp"

#include <cstddef>  // for size_t
#include <cstdlib>  // for free

#if defined(PI_HAVE_ALPM_PHYSICAL_ARCHS) && PI_HAVE_ALPM_PHYSICAL_ARCHS
#else
#include <cerrno>   // for errno
#include <cstring>  // for strerror
#include <sys/utsname.h>
#endif

#include <algorithm>   // for lower_bound, sort, stable_sort, unique
#include <filesystem>  // for path, exists
#include <system_error>  // for error_code
#include <functional>  // for function_ref
#include <iterator>    // for back_inserter
#include <ranges>      // for ranges::*
#include <unordered_map>  // for unordered_multimap
#include <unordered_set>  // for unordered_set
#include <vector>      // for vector

namespace {

using pi::pacman_conf::Config;

struct StringOption final {
    std::string_view name;
    std::vector<std::string> Config::* values;
    std::int32_t (*add)(alpm_handle_t*, const char*);
};

struct Candidate final {
    std::string_view name;
    std::size_t order{};
    alpm_pkg_t* pkg{};
    alpm_pkg_t* installed{};
};

constexpr StringOption kStringOptions[]{
    {"IgnorePkg", &Config::ignore_pkg, alpm_option_add_ignorepkg},
    {"IgnoreGroup", &Config::ignore_group, alpm_option_add_ignoregroup},
    {"CacheDir", &Config::cache_dirs, alpm_option_add_cachedir},
};

void append_files(alpm_pkg_t* pkg, std::vector<std::string>& files) {
    const auto* list = alpm_pkg_get_files(pkg);
    files.reserve(list->count);
    for (const auto& file : std::span{list->files, list->count}) {
        files.emplace_back(std::string{"/"} + file.name);
    }
}

auto find_sync(alpm_handle_t* handle, const char* name) noexcept -> alpm_pkg_t* {
    for (auto* node = alpm_get_syncdbs(handle); node != nullptr; node = node->next) {
        if (auto* pkg = alpm_db_get_pkg(static_cast<alpm_db_t*>(node->data), name)) {
            return pkg;
        }
    }
    return nullptr;
}

auto option_error(alpm_handle_t* handle, std::string_view option, std::string_view value) -> std::unexpected<pi::Error> {
    return pi::make_error(pi::ErrorCode::InvalidArgument, FMT_COMPILE("{} '{}': {}"), option, value, alpm_strerror(alpm_errno(handle)));
}

auto add_architecture(alpm_handle_t* handle, const char* arch) -> pi::Result<void> {
    if (alpm_option_add_architecture(handle, arch) != 0) {
        return option_error(handle, "Architecture", arch);
    }
    return {};
}

auto add_physical_architectures(alpm_handle_t* handle) -> pi::Result<void> {
#if defined(PI_HAVE_ALPM_PHYSICAL_ARCHS) && PI_HAVE_ALPM_PHYSICAL_ARCHS
    const auto release = [](alpm_list_t* list) {
        alpm_list_free_inner(list, std::free);
        alpm_list_free(list);
    };

    const std::unique_ptr<alpm_list_t, decltype(release)> arches{alpm_option_get_physical_architectures(handle), release};
    if (!arches) {
        return pi::make_error(pi::ErrorCode::Unknown, "libalpm returned no physical architectures");
    }

    for (auto* node = arches.get(); node; node = node->next) {
        const auto* arch = static_cast<const char*>(node->data);
        if (!arch || !*arch) {
            return pi::make_error(pi::ErrorCode::Unknown, "libalpm returned an empty physical architecture");
        }
        if (auto added = add_architecture(handle, arch); !added) {
            return added;
        }
    }

    return {};
#else
    struct utsname host{};
    if (uname(&host) != 0) {
        return pi::make_error(pi::ErrorCode::Unknown, FMT_COMPILE("uname: {}"), std::strerror(errno));
    }
    return add_architecture(handle, host.machine);
#endif
}

auto configure_architectures(alpm_handle_t* handle, const std::vector<std::string>& arches) -> pi::Result<void> {
    if (arches.empty()) {
        return add_physical_architectures(handle);
    }

    for (const auto& arch : arches) {
        auto added = arch == "auto" ? add_physical_architectures(handle)
                                    : add_architecture(handle, arch.c_str());
        if (!added) {
            return added;
        }
    }

    return {};
}

auto configure_repositories(alpm_handle_t* handle, const Config& config) -> pi::Result<void> {
    if (!config.gpg_dir.empty() && alpm_option_set_gpgdir(handle, config.gpg_dir.c_str()) != 0) {
        return option_error(handle, "GPGDir", config.gpg_dir);
    }

    const auto default_siglevel = config.default_siglevel();
    if (!default_siglevel) {
        return std::unexpected(default_siglevel.error());
    }
    if (alpm_option_set_default_siglevel(handle, *default_siglevel) != 0) {
        return pi::make_error(pi::ErrorCode::InvalidArgument, FMT_COMPILE("default SigLevel: {}"), alpm_strerror(alpm_errno(handle)));
    }

    for (const auto& repo : config.repos) {
        const auto usage = config.usage_for(repo);
        if (!usage) {
            return std::unexpected(usage.error());
        }

        const auto siglevel = config.siglevel_for(repo);
        if (!siglevel) {
            return std::unexpected(siglevel.error());
        }

        auto* db = alpm_register_syncdb(handle, repo.c_str(), *siglevel);
        if (!db) {
            return option_error(handle, "repository", repo);
        }
        if (alpm_db_get_valid(db) != 0) {
            return pi::make_error(pi::ErrorCode::FileIo, FMT_COMPILE("validate repository '{}': {}"), repo, alpm_strerror(alpm_errno(handle)));
        }
        if (alpm_db_set_usage(db, *usage) != 0) {
            return option_error(handle, "Usage for repository", repo);
        }
    }

    return {};
}

bool valid_assumption(const alpm_depend_t* dep) noexcept {
    if (!dep || pi::alpm::detail::text_of(dep).empty()) {
        return false;
    }

    return dep->mod == ALPM_DEP_MOD_ANY
        || (dep->mod == ALPM_DEP_MOD_EQ && !pi::utils::view_or_empty(dep->version).empty());
}

auto view_of(alpm_pkg_t* pkg, std::string_view repo) noexcept -> pi::alpm::PackageView {
    return {
        .name              = pi::utils::view_or_empty(alpm_pkg_get_name(pkg)),
        .version           = pi::utils::view_or_empty(alpm_pkg_get_version(pkg)),
        .installed_version = {},
        .description       = pi::utils::view_or_empty(alpm_pkg_get_desc(pkg)),
        .url               = pi::utils::view_or_empty(alpm_pkg_get_url(pkg)),
        .repo              = repo,
        .licenses          = pi::alpm::TextList<const char>{alpm_pkg_get_licenses(pkg)},
        .depends           = pi::alpm::TextList<alpm_depend_t>{alpm_pkg_get_depends(pkg)},
        .optdepends        = pi::alpm::TextList<alpm_depend_t>{alpm_pkg_get_optdepends(pkg)},
        .groups            = pi::alpm::TextList<const char>{alpm_pkg_get_groups(pkg)},
        .install_size      = alpm_pkg_get_isize(pkg),
        .download_size     = alpm_pkg_get_size(pkg),
        .build_date        = alpm_pkg_get_builddate(pkg),
    };
}

bool satisfies(alpm_pkg_t* pkg, const alpm_depend_t* dep) {
    if (dep->mod == ALPM_DEP_MOD_ANY) {
        return true;
    }
    const std::unique_ptr<char, decltype(&std::free)> spec{alpm_dep_compute_string(dep), &std::free};
    alpm_list_t only{.data = pkg, .prev = &only, .next = nullptr};
    return spec && alpm_find_satisfier(&only, spec.get()) != nullptr;
}

struct Need {
    const alpm_pkg_t* package{};
    alpm_pkg_t* needer{};
    bool optional{};
};

/// Which installed package depends on which, if only optionally.
/// Asking libalpm package by package would walk the whole database for each of them.
auto needs_of(const alpm_list_t* installed) -> std::vector<Need> {
    using pi::alpm::detail::for_each_item;
    std::unordered_multimap<std::string_view, alpm_pkg_t*> providers;
    for_each_item<alpm_pkg_t>(installed, [&](alpm_pkg_t* pkg) {
        providers.emplace(alpm_pkg_get_name(pkg), pkg);
        for_each_item<alpm_depend_t>(alpm_pkg_get_provides(pkg), [&](const alpm_depend_t* provision) {
            providers.emplace(pi::alpm::detail::text_of(provision), pkg);
        });
    });

    std::vector<Need> needs;
    for_each_item<alpm_pkg_t>(installed, [&](alpm_pkg_t* needer) {
        bool optional             = false;
        const auto add_satisfiers = [&](const alpm_depend_t* dep) {
            const auto [first, last] = providers.equal_range(pi::alpm::detail::text_of(dep));
            for (const auto& [name, pkg] : std::ranges::subrange(first, last)) {
                if (satisfies(pkg, dep)) {
                    needs.push_back({.package = pkg, .needer = needer, .optional = optional});
                }
            }
        };
        for_each_item<alpm_depend_t>(alpm_pkg_get_depends(needer), add_satisfiers);
        optional = true;
        for_each_item<alpm_depend_t>(alpm_pkg_get_optdepends(needer), add_satisfiers);
    });
    return needs;
}

/// Sorted by name, the first of each name kept.
auto winners(const alpm_list_t* syncs) -> std::vector<Candidate> {
    std::vector<Candidate> all;
    using pi::alpm::detail::for_each_item;
    for_each_item<alpm_db_t>(syncs, [&](alpm_db_t* db) {
        for_each_item<alpm_pkg_t>(alpm_db_get_pkgcache(db), [&](alpm_pkg_t* pkg) {
            all.push_back({.name = alpm_pkg_get_name(pkg), .order = all.size(), .pkg = pkg});
        });
    });

    std::ranges::stable_sort(all, {}, &Candidate::name);
    const auto [first, last] = std::ranges::unique(all, {}, &Candidate::name);
    all.erase(first, last);
    return all;
}

}  // namespace

namespace pi::alpm {

auto Handle::open() noexcept -> Result<Handle> {
    return pacman_conf::read_checked().and_then([](const auto& config) { return open(config); });
}

auto Handle::open(const pacman_conf::Config& config) noexcept -> Result<Handle> {
    alpm_errno_t err{};
    Raw raw(alpm_initialize(config.root_dir.c_str(), config.db_path.c_str(), &err), &alpm_release);
    if (!raw) {
        return make_error(ErrorCode::FileIo, FMT_COMPILE("open {} (root {}): {}"),
            config.db_path, config.root_dir, alpm_strerror(err));
    }

    if (auto result = configure_repositories(raw.get(), config); !result) {
        return std::unexpected(result.error());
    }

    if (auto result = configure_architectures(raw.get(), config.architectures); !result) {
        return std::unexpected(result.error());
    }

    for (const auto& [name, values, add] : kStringOptions) {
        for (const auto& value : config.*values) {
            if (add(raw.get(), value.c_str()) != 0) {
                return option_error(raw.get(), name, value);
            }
        }
    }

    for (const auto& spec : config.assume_installed) {
        const auto dep = detail::parse_dependency(spec);
        if (!valid_assumption(dep.get())) {
            return make_error(ErrorCode::InvalidArgument, FMT_COMPILE("invalid AssumeInstalled '{}'"), spec);
        }

        if (alpm_option_add_assumeinstalled(raw.get(), dep.get()) != 0) {
            return option_error(raw.get(), "AssumeInstalled", spec);
        }
    }

    return Handle{std::move(raw), config.hold_pkg};
}

void Handle::for_each_need(std::function_ref<void(std::string_view, std::string_view, bool)> visit) const {
    for (const auto& need : needs_of(alpm_db_get_pkgcache(alpm_get_localdb(m_raw.get())))) {
        if (need.package != need.needer) {
            // alpm's getters take a mutable package but only read it
            visit(alpm_pkg_get_name(const_cast<alpm_pkg_t*>(need.package)), alpm_pkg_get_name(need.needer), need.optional);
        }
    }
}

void Handle::for_each_package(std::function_ref<void(const PackageView&)> visit) const {
    auto* handle = m_raw.get();
    auto listed  = winners(alpm_get_syncdbs(handle));

    const auto* local       = alpm_db_get_pkgcache(alpm_get_localdb(handle));
    std::unordered_set<const alpm_pkg_t*> needed;
    for (const auto& need : needs_of(local)) {
        needed.insert(need.package);
    }
    const auto describe_use = [&](PackageView& view, alpm_pkg_t* installed) {
        view.dependency = alpm_pkg_get_reason(installed) == ALPM_PKG_REASON_DEPEND;
        view.orphan     = view.dependency && !needed.contains(installed);
    };

    std::vector<alpm_pkg_t*> foreign;
    detail::for_each_item<alpm_pkg_t>(local, [&](alpm_pkg_t* installed) {
        const std::string_view name = alpm_pkg_get_name(installed);
        const auto repo             = std::ranges::lower_bound(listed, name, {}, &Candidate::name);
        if (repo != listed.end() && repo->name == name) {
            repo->installed = installed;
        } else {
            foreign.push_back(installed);
        }
    });

    std::ranges::sort(listed, {}, &Candidate::order);
    for (const auto& entry : listed) {
        auto view = view_of(entry.pkg, alpm_db_get_name(alpm_pkg_get_db(entry.pkg)));
        if (entry.installed != nullptr) {
            view.installed_version = alpm_pkg_get_version(entry.installed);
            view.installed_repo    = detail::installed_repo(entry.installed);
            view.install_date      = alpm_pkg_get_installdate(entry.installed);
            describe_use(view, entry.installed);
            // held back when the installed package or its update is ignored, which
            // matters when a new version joins an ignored group
            view.ignored    = alpm_pkg_should_ignore(handle, entry.installed) != 0 || alpm_pkg_should_ignore(handle, entry.pkg) != 0;
            view.upgradable = !view.ignored && vercmp(alpm_pkg_get_version(entry.installed), alpm_pkg_get_version(entry.pkg)) < 0;
        }
        visit(view);
    }

    for (auto* pkg : foreign) {
        auto view              = view_of(pkg, kLocal);
        view.installed_version = view.version;
        view.installed_repo    = detail::installed_repo(pkg);
        view.install_date      = alpm_pkg_get_installdate(pkg);
        describe_use(view, pkg);
        view.ignored           = alpm_pkg_should_ignore(handle, pkg) != 0;
        visit(view);
    }
}

void Handle::for_each_provision(std::function_ref<void(std::string_view)> visit) const {
    detail::for_each_item<alpm_pkg_t>(alpm_db_get_pkgcache(alpm_get_localdb(m_raw.get())), [&](alpm_pkg_t* pkg) {
        visit(alpm_pkg_get_name(pkg));
        detail::for_each_item<alpm_depend_t>(alpm_pkg_get_provides(pkg), [&](const alpm_depend_t* provision) { visit(detail::text_of(provision)); });
    });
}

void Handle::for_each_installed_file(std::function_ref<void(std::string_view file, std::string_view package)> visit) const {
    detail::for_each_item<alpm_pkg_t>(alpm_db_get_pkgcache(alpm_get_localdb(m_raw.get())), [&](alpm_pkg_t* pkg) {
        const std::string_view name = alpm_pkg_get_name(pkg);
        const auto* list            = alpm_pkg_get_files(pkg);
        for (const auto& file : std::span{list->files, list->count}) {
            visit(file.name, name);
        }
    });
}

auto Handle::providers(std::span<const std::string> depends) const -> std::vector<std::string> {
    auto* handle    = m_raw.get();
    auto* installed = alpm_db_get_pkgcache(alpm_get_localdb(handle));
    std::vector<std::string> names;
    for (const auto& depend : depends) {
        if (alpm_find_satisfier(installed, depend.c_str())) {
            continue;
        }
        if (auto* pkg = alpm_find_dbs_satisfier(handle, alpm_get_syncdbs(handle), depend.c_str())) {
            if (std::string name{alpm_pkg_get_name(pkg)}; !std::ranges::contains(names, name)) {
                names.push_back(std::move(name));
            }
        }
    }
    return names;
}

auto Handle::unsatisfied(std::span<const std::string> depends) const -> std::vector<std::string> {
    auto* handle    = m_raw.get();
    auto* local     = alpm_get_localdb(handle);
    auto* installed = alpm_db_get_pkgcache(local);
    auto* sync      = alpm_get_syncdbs(handle);

    const auto satisfied = [&](const std::string& depend) {
        if (depend.find_first_of("<>=") == std::string::npos && alpm_db_get_pkg(local, depend.c_str())) {
            return true;
        }

        if (alpm_find_satisfier(installed, depend.c_str()) || alpm_find_dbs_satisfier(handle, sync, depend.c_str())) {
            return true;
        }

        if (!alpm_option_get_assumeinstalled(handle)) {
            return false;
        }

        const auto dep = detail::parse_dependency(depend);
        return dep && detail::assumed_installed(handle, *dep);
    };

    std::vector<std::string> missing;
    std::ranges::remove_copy_if(depends, std::back_inserter(missing), satisfied);
    return missing;
}

auto Handle::relations(const std::string& name) const -> Relations {
    auto* handle = m_raw.get();
    auto* pkg    = alpm_db_get_pkg(alpm_get_localdb(handle), name.c_str());
    const bool installed = pkg != nullptr;
    if (pkg == nullptr) {
        pkg = find_sync(handle, name.c_str());
    }
    if (pkg == nullptr) {
        return {};
    }

    Relations result;
    detail::for_each_item<const alpm_depend_t>(alpm_pkg_get_provides(pkg), [&](const alpm_depend_t* dep) {
        const std::unique_ptr<char, decltype(&std::free)> text{alpm_dep_compute_string(dep), &std::free};
        result.provides.emplace_back(utils::view_or_empty(text.get()));
    });

    // the caller owns the list and its names
    const auto names = [](alpm_list_t* dependents) {
        std::vector<std::string> found;
        detail::for_each_item<const char>(dependents, [&](const char* dependent) {
            found.emplace_back(dependent);
        });
        alpm_list_free_inner(dependents, std::free);
        alpm_list_free(dependents);
        std::ranges::sort(found);
        const auto repeated = std::ranges::unique(found);
        found.erase(repeated.begin(), repeated.end());
        return found;
    };
    result.required_by = names(alpm_pkg_compute_requiredby(pkg));
    if (installed) {
        result.optional_for = names(alpm_pkg_compute_optionalfor(pkg));
        // a package does not keep itself, and one that requires it is named once
        std::erase_if(result.optional_for, [&](const std::string& dependent) {
            return dependent == name || std::ranges::binary_search(result.required_by, dependent);
        });
        std::erase(result.required_by, name);
    }

    if (installed) {
        append_files(pkg, result.files);
    }
    return result;
}

auto Handle::sync_repo(const std::string& name) const -> std::string {
    auto* pkg = find_sync(m_raw.get(), name.c_str());
    return pkg == nullptr ? std::string{} : std::string{alpm_db_get_name(alpm_pkg_get_db(pkg))};
}

auto file_list(const pacman_conf::Config& config, const std::string& name) -> FileList {
    std::string repo;
    {
        const auto handle = Handle::open(config);
        if (!handle) {
            return {};
        }
        repo = handle->sync_repo(name);
    }
    std::error_code ec{};
    const auto path = std::filesystem::path{config.db_path} / "sync" / (repo + ".files");
    if (repo.empty() || !std::filesystem::exists(path, ec)) {
        return {};
    }
    return detail::read_file_list(path.native(), name);
}

auto repository_owners(const pacman_conf::Config& config, std::span<const std::string> paths) -> std::vector<Owner> {
    std::vector<Owner> owners;
    for (const auto& repo : config.repos) {
        const auto path = std::filesystem::path{config.db_path} / "sync" / (repo + ".files");
        std::error_code ec{};
        if (!paths.empty() && std::filesystem::exists(path, ec)) {
            owners.append_range(detail::find_owners(path.native(), paths));
        }
    }
    return owners;
}

auto vercmp(const char* lhs, const char* rhs) noexcept -> std::int32_t {
    return alpm_pkg_vercmp(lhs, rhs);
}

}  // namespace pi::alpm
