// SPDX-License-Identifier: GPL-3.0-or-later
#include "alpmdb.hpp"
#include "qt_utils.hpp"

#include "pi/alpm.hpp"
#include "pi/pacman_conf.hpp"

#include <string_view>
#include <unordered_map>

#include <QCoreApplication>
#include <QDir>

using namespace Qt::StringLiterals;

auto Package::source() const -> QString {
    if (foreign()) {
        return u"local"_s;
    }
    if (repo == "chaotic-aur"_L1) {
        return u"chaotic-aur"_s;
    }
    return repo.startsWith("cachyos"_L1) ? u"cachyos"_s : u"arch"_s;
}

namespace {

class Texts final {
 public:
    [[nodiscard]] static auto operator()(std::string_view text) -> QString { return qt_utils::to_qstring(text); }

    template <typename T>
    [[nodiscard]] auto operator()(const pi::alpm::TextList<T>& texts) -> QStringList {
        return texts.template to<QStringList>([this](std::string_view text) { return shared(text); });
    }

    // NOTE: hackish way to get around with allocations for UI
    [[nodiscard]] auto shared(std::string_view text) -> QString {
        // the views stay valid while the handle is open, which outlives this
        const auto [it, added] = m_shared.try_emplace(text);
        if (added) {
            it->second = qt_utils::to_qstring(text);
        }
        return it->second;
    }

 private:
    std::unordered_map<std::string_view, QString> m_shared;
};

/// See Databases::appFiles. Every file of the system passes here, so little is converted.
auto appFiles(const pi::alpm::Handle& handle) -> QHash<QString, QStringList> {
    QHash<QString, QStringList> result;
    QStringList files;
    QStringList images;
    std::string current;
    bool described   = false;  // in the menu or by metainfo
    const auto store = [&] {
        if (described) {
            result.insert(qt_utils::to_qstring(current), files + images);
        }
        files.clear();
        images.clear();
        described = false;
    };
    handle.for_each_installed_file([&](std::string_view file, std::string_view package) {
        if (package != current) {
            store();
            current = package;
        }
        constexpr std::string_view SHARE = "usr/share/";
        if (!file.starts_with(SHARE)) {
            return;
        }
        const auto rest     = file.substr(SHARE.size());
        const auto absolute = [&] { return u'/' + qt_utils::to_qstring(file); };
        if ((rest.starts_with("applications/") && rest.ends_with(".desktop"))
            || ((rest.starts_with("metainfo/") || rest.starts_with("appdata/")) && rest.ends_with(".xml"))) {
            files << absolute();
            described = true;
        } else if (described && (rest.starts_with("icons/") || rest.starts_with("pixmaps/")) && !rest.ends_with('/')) {
            // "applications" sorts first, so an icon theme's thousands of images are passed over
            images << absolute();
        }
    });
    store();
    return result;
}

auto toPackage(const pi::alpm::PackageView& pkg, Texts& texts) -> Package {
    Package p;
    p.name             = texts(pkg.name);
    p.version          = texts(pkg.version);
    p.installedVersion = texts(pkg.installed_version);
    p.description      = texts(pkg.description);
    p.repo             = texts.shared(pkg.repo);
    p.url              = texts(pkg.url);
    p.licenses         = texts(pkg.licenses);
    p.depends          = texts(pkg.depends);
    p.groups           = texts(pkg.groups);
    pi::alpm::detail::for_each_item<const alpm_depend_t>(pkg.optdepends.nodes, [&](const alpm_depend_t* dep) {
        const auto name    = texts.shared(pi::utils::view_or_empty(dep->name));
        const auto purpose = pi::utils::view_or_empty(dep->desc);
        p.optionalDepends << (purpose.empty() ? name : name + ": "_L1 + texts(purpose));
    });
    p.installSize      = pkg.install_size;
    p.downloadSize     = pkg.download_size;
    p.buildDate        = pkg.build_date;
    p.installDate      = pkg.install_date;
    p.upgradable       = pkg.upgradable;
    p.ignored          = pkg.ignored;
    p.dependency       = pkg.dependency;
    p.orphan           = pkg.orphan;
    p.title            = p.name;
    p.summary          = p.description;
    return p;
}

auto openError(const pi::Error& error) -> QString {
    return QCoreApplication::translate("alpmdb", "Failed to open the pacman database: %1").arg(qt_utils::to_qstring(error.context));
}

}  // namespace

namespace alpmdb {

std::int32_t vercmp(const QString& a, const QString& b) {
    return pi::alpm::vercmp(a.toUtf8().constData(), b.toUtf8().constData());
}

auto unsatisfied(const QStringList& depends) -> QStringList {
    const auto handle = pi::alpm::Handle::open();
    return handle ? qt_utils::to_qstring_list(handle->unsatisfied(qt_utils::to_std_strings(depends))) : depends;
}

auto needs(const QStringList& depends) -> std::expected<Needs, QString> {
    const auto handle = pi::alpm::Handle::open();
    if (!handle) {
        return std::unexpected(openError(handle.error()));
    }
    const auto wanted = qt_utils::to_std_strings(depends);
    return Needs{
        .install = qt_utils::to_qstring_list(handle->providers(wanted)),
        .missing = qt_utils::to_qstring_list(handle->unsatisfied(wanted)),
    };
}

auto relations(const QString& name) -> Relations {
    const auto handle = pi::alpm::Handle::open();
    if (!handle) {
        return {};
    }
    const auto found = handle->relations(qt_utils::to_std(name));
    return {
        .provides    = qt_utils::to_qstring_list(found.provides),
        .requiredBy  = qt_utils::to_qstring_list(found.required_by),
        .optionalFor = qt_utils::to_qstring_list(found.optional_for),
        .files       = qt_utils::to_qstring_list(found.files),
    };
}

auto fileList(const QString& name) -> FileList {
    const auto config = pi::pacman_conf::read_checked();
    if (!config) {
        return {};
    }
    const auto found = pi::alpm::file_list(*config, qt_utils::to_std(name));
    return {
        .downloaded = found.downloaded,
        .version    = qt_utils::to_qstring(found.version),
        .files      = qt_utils::to_qstring_list(found.files),
    };
}

auto inspect(const QString& path) -> std::expected<PackageFile, QString> {
    const auto handle = pi::alpm::Handle::open();
    if (!handle) {
        return std::unexpected(openError(handle.error()));
    }
    const auto found = handle->inspect(qt_utils::to_std(path));
    if (!found) {
        return std::unexpected(QCoreApplication::translate("alpmdb", "This file cannot be used as a package: %1").arg(qt_utils::to_qstring(found.error().context)));
    }
    PackageFile result{
        .name             = qt_utils::to_qstring(found->name),
        .version          = qt_utils::to_qstring(found->version),
        .description      = qt_utils::to_qstring(found->description),
        .url              = qt_utils::to_qstring(found->url),
        .packager         = qt_utils::to_qstring(found->packager),
        .depends          = qt_utils::to_qstring_list(found->depends),
        .installSize      = found->install_size,
        .buildDate        = found->build_date,
        .script           = qt_utils::to_qstring(found->install_script),
        .installedVersion = {},
        .installedScript  = {},
        .exposures        = {},
        .claims           = qt_utils::to_qstring_list(found->claims),
        .programs         = qt_utils::to_qstring_list(found->programs),
        .taken            = {},
        .offered          = {},
    };
    auto places = found->programs;
    for (const auto& program : found->programs) {
        places.push_back("/usr/local/bin" + program.substr(program.rfind('/')));
    }
    for (const auto& owner : handle->owners(places)) {
        result.taken << PackageFile::Owner{qt_utils::to_qstring(owner.path), qt_utils::to_qstring(owner.package)};
    }
    for (const auto& exposure : found->exposures) {
        result.exposures << PackageFile::Exposure{exposure.kind, qt_utils::to_qstring(exposure.path)};
    }
    if (const auto installed = handle->installed(found->name)) {
        result.installedVersion = qt_utils::to_qstring(installed->version);
        result.installedScript  = qt_utils::to_qstring(installed->install_script);
    } else if (const auto config = pi::pacman_conf::read_checked()) {
        for (const auto& owner : pi::alpm::repository_owners(*config, found->programs)) {
            result.offered << PackageFile::Owner{qt_utils::to_qstring(owner.path), qt_utils::to_qstring(owner.package)};
        }
        // the lists of files may never have been downloaded, but the name says much too
        for (const auto& program : found->programs) {
            const auto name = program.substr(program.rfind('/') + 1);
            if (!handle->sync_repo(name).empty() && std::ranges::none_of(result.offered, [&](const auto& owner) { return owner.path == qt_utils::to_qstring(program); })) {
                result.offered << PackageFile::Owner{qt_utils::to_qstring(program), qt_utils::to_qstring(name)};
            }
        }
    }
    return result;
}

auto load() -> std::expected<Databases, QString> {
    const auto config = pi::pacman_conf::read_checked();
    if (!config) {
        return std::unexpected(openError(config.error()));
    }
    const auto handle = pi::alpm::Handle::open(*config);
    if (!handle) {
        return std::unexpected(openError(handle.error()));
    }

    Databases result{
        .packages = {},
        .provided = {},
        .needs    = {},
        .removals = {},
        .dbPath   = qt_utils::to_qstring(config->db_path),
        .repos    = qt_utils::to_qstring_list(config->repos),
        .appFiles = {},
    };

    Texts texts;
    handle->for_each_package([&](const pi::alpm::PackageView& pkg) {
        result.packages.append(toPackage(pkg, texts));
    });
    result.packages.squeeze();
    for (const auto& pkg : std::as_const(result.packages)) {
        if (pkg.dependency) {
            result.needs.insert(pkg.name, {});
        }
    }
    handle->for_each_need([&](std::string_view package, std::string_view needer, bool optional) {
        if (const auto found = result.needs.find(texts.shared(package)); found != result.needs.end()) {
            found->append({texts.shared(needer), optional});
        }
    });
    handle->for_each_provision([&](std::string_view name) { result.provided.insert(texts.shared(name)); });
    result.appFiles = appFiles(*handle);
    if (!result.needs.isEmpty()) {
        result.removals = NeededBy::removalsIn(QDir(qt_utils::to_qstring(config->root_dir)).filePath(u"var/log/pacman.log"_s));
        for (const auto& pkg : std::as_const(result.packages)) {
            if (pkg.installed()) {
                result.removals.remove(pkg.name);
            }
        }
    }
    return result;
}

}  // namespace alpmdb
