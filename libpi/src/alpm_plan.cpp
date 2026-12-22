// SPDX-License-Identifier: GPL-3.0-or-later
#include "alpm_depends.hpp"
#include "alpm_package.hpp"
#include "pi/alpm.hpp"
#include "pi/names.hpp"

#include <fnmatch.h>

#include <cstdlib>

#include <algorithm>      // for none_of
#include <memory>         // for unique_ptr
#include <ranges>         // for ranges::*
#include <unordered_set>  // for unordered_set

#include <fmt/compile.h>
#include <fmt/format.h>

namespace {

using pi::alpm::detail::for_each_item;
using Packages = std::unique_ptr<alpm_list_t, decltype(&alpm_list_free)>;

struct Preview {
    alpm_handle_t* handle{nullptr};
    bool started{};
    std::vector<const char*> ignored{};

    ~Preview() {
        for (const auto* name : ignored) {
            alpm_option_remove_ignorepkg(handle, name);
        }
        alpm_option_set_questioncb(handle, nullptr, nullptr);
        if (started && handle) {
            alpm_trans_release(handle);
        }
    }
};

void answer(/* data */ void*, alpm_question_t* question) noexcept {
    // NOTE: that is cb from alpm
    question->any.answer = question->type == ALPM_QUESTION_INSTALL_IGNOREPKG
        || question->type == ALPM_QUESTION_CONFLICT_PKG || question->type == ALPM_QUESTION_REPLACE_PKG;
}

auto expression(alpm_depend_t dep) noexcept {
    dep.desc = nullptr;
    return std::unique_ptr<char, decltype(&std::free)>{alpm_dep_compute_string(&dep), std::free};
}

auto prepare_error(alpm_errno_t code, alpm_list_t* data) noexcept {
    pi::alpm::PlanError failure{{pi::ErrorCode::InvalidArgument, alpm_strerror(code)}};

    auto& message = failure.error.context;
    if (code == ALPM_ERR_UNSATISFIED_DEPS) {
        for_each_item<alpm_depmissing_t>(data, [&](auto* missing) {
            const auto spec = expression(*missing->depend);
            message += fmt::format(FMT_COMPILE("\n{} requires {}"), missing->target, spec ? spec.get() : missing->depend->name);

            if (missing->causingpkg) {
                message += fmt::format(FMT_COMPILE(" ({})"), missing->causingpkg);
                if (!std::ranges::contains(failure.blocked, missing->causingpkg)) {
                    failure.blocked.emplace_back(missing->causingpkg);
                }
                if (!std::ranges::contains(failure.dependents, missing->target)) {
                    failure.dependents.emplace_back(missing->target);
                }
            }
            alpm_depmissing_free(missing);
        });
    } else if (code == ALPM_ERR_CONFLICTING_DEPS) {
        for_each_item<alpm_conflict_t>(data, [&](auto* conflict) {
            message += fmt::format(FMT_COMPILE("\n{} conflicts with {}"), alpm_pkg_get_name(conflict->package1), alpm_pkg_get_name(conflict->package2));
            alpm_conflict_free(conflict);
        });
    } else if (code == ALPM_ERR_PKG_INVALID_ARCH) {
        alpm_list_free_inner(data, std::free);
    }
    alpm_list_free(data);
    return std::unexpected{std::move(failure)};
}

auto optionals(alpm_handle_t* handle, std::span<alpm_pkg_t* const> roots, std::span<const std::string> addons) noexcept {
    using Optional = pi::alpm::Plan::Optional;

    std::vector<Optional> result;
    if (std::ranges::none_of(roots, alpm_pkg_get_optdepends)) {
        return result;
    }

    auto* add    = alpm_trans_get_add(handle);
    auto* remove = alpm_trans_get_remove(handle);
    auto* sync   = alpm_get_syncdbs(handle);
    auto* kept   = alpm_list_copy(add);
    for_each_item<alpm_pkg_t>(alpm_db_get_pkgcache(alpm_get_localdb(handle)), [&](auto* pkg) {
        const auto* name = alpm_pkg_get_name(pkg);
        if (!alpm_pkg_find(add, name) && !alpm_pkg_find(remove, name)) {
            kept = alpm_list_add(kept, pkg);
        }
    });

    const Packages packages{kept, alpm_list_free};

    for (auto* pkg : roots) {
        for_each_item<alpm_depend_t>(alpm_pkg_get_optdepends(pkg), [&](auto* dep) {
            const auto spec = expression(*dep);
            if (!spec || pi::alpm::detail::assumed_installed(handle, *dep)) {
                return;
            }

            auto* provider = alpm_find_satisfier(kept, spec.get());
            if (provider && (std::ranges::contains(roots, provider) || !std::ranges::contains(addons, alpm_pkg_get_name(provider)))) {
                return;
            }
            if (!provider) {
                provider = alpm_find_dbs_satisfier(handle, sync, spec.get());
            }
            // just make sure the order is same as pacman expects
            if (provider) {
                const auto* name = alpm_pkg_get_name(provider);
                if (pi::utils::is_package_name(name) && !alpm_pkg_find(remove, name) && !std::ranges::contains(result, name, &Optional::name)
                    && alpm_find_dbs_satisfier(handle, sync, name) == provider) {
                    const auto* description = dep->desc && *dep->desc ? dep->desc : alpm_pkg_get_desc(provider);
                    result.emplace_back(name, description ? description : "");
                }
            }
        });
    }
    return result;
}

/// What `pacman -Rs` removes: `names` and the dependencies nothing else needs. Whether something
/// still needs `names` is not checked.
auto with_unneeded(alpm_handle_t* handle, std::span<const std::string> names) noexcept -> std::vector<alpm_pkg_t*> {
    Preview preview{handle};
    auto* local = alpm_get_localdb(handle);
    if (alpm_trans_init(handle, ALPM_TRANS_FLAG_NOLOCK | ALPM_TRANS_FLAG_RECURSE | ALPM_TRANS_FLAG_NODEPS) != 0) {
        return {};
    }
    preview.started = true;
    for (const auto& name : names) {
        if (auto* pkg = alpm_db_get_pkg(local, name.c_str()); !pkg || alpm_remove_pkg(handle, pkg) != 0) {
            return {};
        }
    }
    alpm_list_t* data{};
    if (alpm_trans_prepare(handle, &data) != 0) {
        return {};
    }
    // the transaction has copies of its own
    std::vector<alpm_pkg_t*> packages;
    for_each_item<alpm_pkg_t>(alpm_trans_get_remove(handle), [&](auto* pkg) {
        packages.push_back(alpm_db_get_pkg(local, alpm_pkg_get_name(pkg)));
    });
    return packages;
}

auto depends_on(alpm_pkg_t* pkg, alpm_pkg_t* dependency) noexcept -> bool {
    const Packages candidate{alpm_list_add(nullptr, dependency), alpm_list_free};
    bool found{};
    for_each_item<alpm_depend_t>(alpm_pkg_get_depends(pkg), [&](auto* dep) {
        const auto spec = expression(*dep);
        found           = found || (spec && alpm_find_satisfier(candidate.get(), spec.get()));
    });
    return found;
}

}  // namespace

namespace pi::alpm {

auto Handle::is_held(const char* name) const noexcept -> bool {
    return std::ranges::any_of(m_held, [name](const auto& pattern) { return fnmatch(pattern.c_str(), name, 0) == 0; });
}

auto Handle::plan(Operation op, std::span<const std::string> targets, std::span<const std::string> addons) noexcept -> PlanResult {
    return prepare(op, targets, addons, {});
}

auto Handle::plan_changes(std::span<const std::string> targets, std::span<const std::string> removals,
    std::span<const std::string> addons) noexcept -> ChangePlanResult {
    if (removals.empty() || std::ranges::any_of(removals, [&](const auto& name) { return std::ranges::contains(targets, name); })) {
        return make_error(ErrorCode::InvalidArgument, "Invalid transaction targets");
    }
    const auto is_removal = [&](const std::string& name) { return std::ranges::contains(removals, name); };

    // Both at once says whether the result holds together, each run alone which one can go first.
    auto both = prepare(Operation::Install, targets, addons, removals);
    if (!both) {
        return std::unexpected{std::move(both.error())};
    }
    ChangePlan plan{{std::move(*both)}, {}, {}, false};
    if (const auto alone = prepare(Operation::Install, targets, addons, {}); alone) {
        for (const auto& pkg : alone->remove) {
            plan.replaced.push_back(pkg.name);
        }
    } else if (plan.remove.empty() && prepare(Operation::Remove, removals, {}, {})) {
        plan.remove_first = true;
    } else {
        return std::unexpected{alone.error()};
    }
    for (const auto& name : removals) {
        if (!std::ranges::contains(plan.replaced, name)) {
            plan.removals.push_back(name);
        }
    }

    // prepare() left out the removals, and pacman -Rs takes their unneeded dependencies along
    auto* handle = m_raw.get();
    auto* local  = alpm_get_localdb(handle);
    auto* sync   = alpm_get_syncdbs(handle);
    auto going   = with_unneeded(handle, removals);
    if (going.empty()) {
        return make_error(ErrorCode::Unknown, alpm_strerror(alpm_errno(handle)));
    }
    std::vector<alpm_pkg_t*> staying;
    for (const auto& pkg : plan.add) {
        if (auto* added = alpm_find_dbs_satisfier(handle, sync, pkg.name.c_str())) {
            staying.push_back(added);
        }
    }
    // an unneeded dependency that a new package needs is not unneeded any more, nor is what it needs itself
    for (std::size_t i = 0; i < staying.size(); ++i) {
        std::erase_if(going, [&](auto* pkg) {
            if (is_removal(alpm_pkg_get_name(pkg)) || !depends_on(staying[i], pkg)) {
                return false;
            }
            staying.push_back(pkg);
            return true;
        });
    }
    for (auto* pkg : going) {
        const std::string name{alpm_pkg_get_name(pkg)};
        if (is_held(name.c_str())) {
            return make_error(ErrorCode::PermissionDenied, fmt::format(FMT_COMPILE("HoldPkg: {}"), name));
        }
        if (alpm_db_get_pkg(local, name.c_str()) && !std::ranges::contains(plan.remove, name, &Plan::Package::name)
            && !std::ranges::contains(plan.add, name, &Plan::Package::name)) {
            plan.remove.emplace_back(name, alpm_pkg_get_version(pkg), is_removal(name), true);
        }
    }
    return plan;
}

auto Handle::prepare(Operation op, std::span<const std::string> targets, std::span<const std::string> addons,
    std::span<const std::string> removals, const char* file) noexcept -> PlanResult {
    if ((op != Operation::Upgrade && targets.empty() != (file != nullptr)) || (op != Operation::Install && !addons.empty())
        || !std::ranges::all_of(targets, utils::is_package_name) || !std::ranges::all_of(addons, utils::is_package_name)
        || !std::ranges::all_of(removals, utils::is_package_name)) {
        return make_error(ErrorCode::InvalidArgument, "Invalid transaction targets");
    }

    auto* handle     = m_raw.get();
    const auto error = [&] { return make_error(ErrorCode::Unknown, alpm_strerror(alpm_errno(handle))); };
    // noconfirm accepts ignored targets during both group and individual lookup.
    if (alpm_option_set_questioncb(handle, answer, nullptr) != 0) {
        return error();
    }

    Preview preview{handle};
    auto* local = alpm_get_localdb(handle);
    auto* sync  = alpm_get_syncdbs(handle);
    std::unordered_set<std::string_view> requested;
    std::vector<alpm_pkg_t*> packages;
    const auto include = [&](alpm_pkg_t* pkg) {
        if (requested.insert(alpm_pkg_get_name(pkg)).second) {
            packages.push_back(pkg);
        }
    };

    if (op == Operation::Upgrade) {
        for (const auto& name : targets) {
            // what pacman.conf ignores as well has to stay ignored on this handle
            if (alpm_list_find_str(alpm_option_get_ignorepkgs(handle), name.c_str())) {
                continue;
            }
            if (alpm_option_add_ignorepkg(handle, name.c_str()) != 0) {
                return error();
            }
            preview.ignored.push_back(name.c_str());
        }
        targets = {};
    }

    // resolve groups before filters out current targets
    for (const auto& name : targets) {
        const auto* key = name.c_str();
        auto* pkg       = op == Operation::Remove ? alpm_db_get_pkg(local, key)
                                                  : alpm_find_dbs_satisfier(handle, sync, key);
        if (pkg) {
            include(pkg);
        } else if (op == Operation::Remove && alpm_db_get_group(local, key)) {
            detail::for_each_item<alpm_pkg_t>(alpm_db_get_group(local, key)->packages, include);
        } else if (const Packages group{op == Operation::Install ? alpm_find_group_pkgs(sync, key) : nullptr, alpm_list_free}; group) {
            detail::for_each_item<alpm_pkg_t>(group.get(), include);
        } else {
            return make_error(ErrorCode::NotFound, fmt::format(FMT_COMPILE("{}: {}"), name, alpm_strerror(ALPM_ERR_PKG_NOT_FOUND)));
        }
    }
    const auto roots = packages.size();
    for (const auto& name : addons) {
        auto* pkg = alpm_find_dbs_satisfier(handle, sync, name.c_str());
        if (!pkg) {
            return make_error(ErrorCode::NotFound, fmt::format(FMT_COMPILE("{}: {}"), name, alpm_strerror(ALPM_ERR_PKG_NOT_FOUND)));
        }
        include(pkg);
    }

    std::int32_t flags = ALPM_TRANS_FLAG_NOLOCK;
    if (op == Operation::Remove) {
        flags |= ALPM_TRANS_FLAG_RECURSE;
    } else if (op == Operation::Install && file == nullptr) {
        flags |= ALPM_TRANS_FLAG_NEEDED;
    }
    if (alpm_trans_init(handle, flags) != 0) {
        return error();
    }

    preview.started = true;
    if (op == Operation::Upgrade && alpm_sync_sysupgrade(handle, 0) != 0) {
        return error();
    }
    for (auto* pkg : packages) {
        if ((op == Operation::Remove ? alpm_remove_pkg(handle, pkg) : alpm_add_pkg(handle, pkg)) != 0) {
            return error();
        }
    }
    for (const auto& name : removals) {
        auto* pkg = alpm_db_get_pkg(local, name.c_str());
        if (!pkg) {
            return make_error(ErrorCode::NotFound, fmt::format(FMT_COMPILE("{}: {}"), name, alpm_strerror(ALPM_ERR_PKG_NOT_FOUND)));
        }
        if (alpm_remove_pkg(handle, pkg) != 0) {
            return error();
        }
    }

    if (file != nullptr) {
        auto loaded = detail::load(handle, file);
        if (!loaded) {
            return std::unexpected{PlanError{std::move(loaded.error())}};
        }
        // the transaction frees it, once it has taken it
        if (alpm_add_pkg(handle, loaded->get()) != 0) {
            return error();
        }
        requested.insert(alpm_pkg_get_name(loaded->release()));
    }

    alpm_list_t* data{};
    if (alpm_trans_prepare(handle, &data) != 0) {
        return prepare_error(alpm_errno(handle), data);
    }

    Plan plan;
    for (auto* node = alpm_trans_get_remove(handle); node; node = node->next) {
        auto* pkg        = static_cast<alpm_pkg_t*>(node->data);
        const auto* name = alpm_pkg_get_name(pkg);
        if (op == Operation::Install && requested.contains(name)) {
            return make_error(ErrorCode::InvalidArgument, fmt::format(FMT_COMPILE("Conflicting target: {}"), name));
        }
        if (std::ranges::contains(removals, std::string_view{name})) {
            continue;
        }
        if (is_held(name)) {
            return make_error(ErrorCode::PermissionDenied, fmt::format(FMT_COMPILE("HoldPkg: {}"), name));
        }
        // removals
        plan.remove.emplace_back(name, alpm_pkg_get_version(pkg), requested.contains(name), true);
    }

    // installations
    auto* add = alpm_trans_get_add(handle);
    detail::for_each_item<alpm_pkg_t>(add, [&](auto* pkg) {
        const auto* name = alpm_pkg_get_name(pkg);
        plan.add.emplace_back(name, alpm_pkg_get_version(pkg), requested.contains(name), alpm_db_get_pkg(local, name) != nullptr);
        plan.download_size += alpm_pkg_download_size(pkg);
    });

    // optionals
    if (op == Operation::Install && file == nullptr) {
        for (const auto name : requested) {
            if (!alpm_pkg_find(add, name.data()) && !alpm_db_get_pkg(local, name.data())) {
                return make_error(ErrorCode::InvalidArgument, fmt::format(FMT_COMPILE("Conflicting target: {}"), name));
            }
        }
        plan.optionals = optionals(handle, std::span{packages}.first(roots), addons);
    }
    return plan;
}

auto Handle::plan_file(const std::string& path) noexcept -> PlanResult {
    auto result = prepare(Operation::Install, {}, {}, {}, path.c_str());
    if (result && !result->remove.empty()) {
        PlanError failure{{ErrorCode::Unsupported, "The package conflicts with installed ones"}};
        for (auto& pkg : result->remove) {
            failure.blocked.push_back(std::move(pkg.name));
        }
        return std::unexpected{std::move(failure)};
    }
    return result;
}

}  // namespace pi::alpm
