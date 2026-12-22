// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pi/error.hpp"
#include "pi/pacman_conf.hpp"
#include "pi/string_utils.hpp"

#include <cstdint>  // for int32_t, int64_t

#include <functional>   // for function_ref, identity
#include <memory>       // for unique_ptr
#include <span>         // for span
#include <string>       // for string
#include <string_view>  // for string_view
#include <utility>      // for move
#include <vector>       // for vector

#include <alpm.h>
#include <alpm_list.h>

namespace pi::alpm::detail {

template <typename T>
void for_each_item(const alpm_list_t* nodes, auto visit) {
    for (auto* node = nodes; node != nullptr; node = node->next) {
        visit(static_cast<T*>(node->data));
    }
}

[[nodiscard]] inline auto text_of(const char* text) noexcept -> std::string_view {
    return utils::view_or_empty(text);
}

[[nodiscard]] inline auto text_of(const alpm_depend_t* dep) noexcept -> std::string_view {
    return utils::view_or_empty(dep->name);
}

}  // namespace pi::alpm::detail

namespace pi::alpm {

/// The repository of a package that no sync database has.
inline constexpr std::string_view kLocal = "local";

/// Converts a borrowed libalpm list directly into the caller's string list.
template <typename T>
struct TextList {
    const alpm_list_t* nodes{};

    template <typename List, typename Project = std::identity>
    [[nodiscard]] auto to(Project project = {}) const -> List {
        List result;
        result.reserve(static_cast<typename List::size_type>(alpm_list_count(nodes)));
        detail::for_each_item<const T>(nodes, [&](const T* item) {
            result.emplace_back(project(detail::text_of(item)));
        });
        return result;
    }
};

struct PackageView {
    std::string_view name;
    /// In the sync databases, or the installed one for foreign packages.
    std::string_view version;
    /// Empty when not installed.
    std::string_view installed_version;
    std::string_view description;
    std::string_view url;
    /// Sync repository, or kLocal.
    std::string_view repo;
    TextList<const char> licenses{nullptr};
    /// Names only, without version constraints.
    TextList<alpm_depend_t> depends{nullptr};
    /// The nodes also carry what each one is for.
    TextList<alpm_depend_t> optdepends{nullptr};
    TextList<const char> groups{nullptr};
    std::int64_t install_size{};
    std::int64_t download_size{};
    /// Build time of the listed version in seconds since the epoch, 0 when unknown.
    std::int64_t build_date{};
    /// Seconds since the epoch, 0 when not installed.
    std::int64_t install_date{};
    bool upgradable{};
    /// Held back by IgnorePkg or IgnoreGroup.
    bool ignored{};
    /// Recorded source of the installed version. Empty when unknown or uninstalled.
    std::string_view installed_repo{};
    /// Installed because another package needed it, not on request.
    bool dependency{};
    /// A dependency that no installed package needs, not even optionally (pacman -Qdt).
    bool orphan{};
};

enum class Operation : std::uint8_t {
    Install,
    Remove,
    Upgrade,
};

struct Plan {
    struct Package {
        std::string name;
        std::string version;
        bool requested{};
        bool installed{};
    };
    struct Optional {
        std::string name;
        std::string description;
    };
    std::vector<Package> add;
    std::vector<Package> remove;
    std::vector<Optional> optionals;
    std::int64_t download_size{};
};

/// Installations and removals wanted together. pacman takes only one kind at a time, so they
/// are two runs, and the plan is what both of them do.
struct ChangePlan : Plan {
    /// Installed packages that make way for a conflicting one, among those in `remove`.
    std::vector<std::string> replaced;
    /// What is left for the removal run: a package that is replaced is gone by then.
    std::vector<std::string> removals;
    /// Installing comes first, as downloads are what fails most, unless only the removal makes it possible.
    bool remove_first{};
};

struct PlanError {
    PlanError(Error reason)
      : error(std::move(reason)) { }

    Error error;
    std::vector<std::string> blocked;
    std::vector<std::string> dependents;
};
using PlanResult = std::expected<Plan, PlanError>;
using ChangePlanResult = std::expected<ChangePlan, PlanError>;

/// What one package offers to others, who needs it and what it installed.
struct Relations {
    /// As written by the package, with versions.
    std::vector<std::string> provides;
    /// Sorted names: installed dependents of an installed package, else dependents in the repositories.
    std::vector<std::string> required_by;
    /// Absolute paths, directories with a trailing slash. Empty when not installed.
    std::vector<std::string> files;
};

/// The files of a repository package, as `pacman -Fy` last downloaded them.
struct FileList {
    /// The repository that has the package has its file lists here.
    bool downloaded{};
    /// The version the lists describe, which can be behind the repository.
    std::string version;
    /// Like Relations::files.
    std::vector<std::string> files;
};

/// Reads the entry of `name` in the `.files` database of the first repository that has it. Unpacks
/// that database up to the entry, so not for the GUI thread.
[[nodiscard]] auto file_list(const pacman_conf::Config& config, const std::string& name) -> FileList;

/// A read-only libalpm handle.
class Handle final {
 public:
    /// Open the databases from the system pacman configuration.
    [[nodiscard]] static auto open() noexcept -> Result<Handle>;

    /// Opens no lock. The error context from libalpm.
    [[nodiscard]] static auto open(const pacman_conf::Config& config) noexcept -> Result<Handle>;

    /// Visit each name once in repository and cache order, with its installed state.
    /// The first repository wins. Foreign packages follow in local cache order.
    void for_each_package(std::function_ref<void(const PackageView&)> visit) const;

    /// Visit the name of every installed package and everything they provide, without versions.
    void for_each_provision(std::function_ref<void(std::string_view)> visit) const;

    /// Dependencies unresolved by installed packages, configured repositories or AssumeInstalled.
    [[nodiscard]] auto unsatisfied(std::span<const std::string> depends) const -> std::vector<std::string>;

    /// The repository that provides `name` to an installation, empty when none has it.
    [[nodiscard]] auto sync_repo(const std::string& name) const -> std::string;

    /// Everything empty for a name the databases do not have.
    [[nodiscard]] auto relations(const std::string& name) const -> Relations;

    /// Prepare without taking the database lock. All results outlive the handle.
    /// For an upgrade, `targets` are the packages it leaves as they are, like `pacman -Syu --ignore`.
    [[nodiscard]] auto plan(Operation op, std::span<const std::string> targets, std::span<const std::string> addons = {}) noexcept -> PlanResult;

    /// Prepares installing `targets` and `addons` together with removing `removals`.
    [[nodiscard]] auto plan_changes(std::span<const std::string> targets, std::span<const std::string> removals,
        std::span<const std::string> addons = {}) noexcept -> ChangePlanResult;

 private:
    using Raw = std::unique_ptr<alpm_handle_t, decltype(&alpm_release)>;
    /// `removals` go along with an installation and are not in the result, unlike what conflicts with it.
    [[nodiscard]] auto prepare(Operation op, std::span<const std::string> targets, std::span<const std::string> addons,
        std::span<const std::string> removals) noexcept -> PlanResult;
    [[nodiscard]] auto is_held(const char* name) const noexcept -> bool;

    Handle(Raw raw, std::vector<std::string> held) noexcept : m_raw(std::move(raw)), m_held(std::move(held)) { }

    Raw m_raw;
    std::vector<std::string> m_held;
};

[[nodiscard]] auto vercmp(const char* lhs, const char* rhs) noexcept -> std::int32_t;

}  // namespace pi::alpm
