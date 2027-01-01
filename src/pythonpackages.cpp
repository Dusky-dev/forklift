// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonpackages.hpp"
#include "pythonrules.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrl>

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MAX_LINE   = 64 * 1024;
constexpr qint64 MAX_HEADER = 1024 * 1024;       // some packages have hundreds of dependencies
constexpr qint64 MAX_RECORD = 64 * 1024 * 1024;  // one line per file; PyTorch has 2 MB
constexpr qint64 MAX_NOTE   = 1024 * 1024;       // the small files next to them

/// What the record of one installed package says.
struct Distribution {
    QString key;     ///< the record: a .dist-info or .egg-info
    QString folder;  ///< the site-packages it is in
    QString name;
    QString id;  ///< normalized name
    QString version;
    QString summary;
    QString homepage;
    QString installer;
    QString address;
    QString commit;
    QString revisionAddress;
    bool git       = false;
    bool local     = false;  ///< `address` is a folder
    bool editable  = false;
    bool requested = false;
    bool system    = false;  ///< in a folder of the system
    bool packaged  = false;  ///< pacman installed it
    QStringList commands;
    QStringList lost;  ///< those that are another program's now
    QStringList modules;  ///< what can be imported from it
    QStringList usedBy;   ///< see PythonPackage
    QStringList usedApart;
    qint64 size = 0;
    QList<python::Requirement> requirements;
};

QByteArray readSmall(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.read(MAX_NOTE) : QByteArray();
}

/// The file in a record that describes the package. An old .egg-info may be that file itself.
QString metadataOf(const QString& record) {
    if (record.endsWith(".dist-info"_L1)) {
        return record + "/METADATA"_L1;
    }
    return QFileInfo(record).isDir() ? record + "/PKG-INFO"_L1 : record;
}

/// Reads the lines before the description. False when there is no package in it.
bool readMetadata(Distribution& package) {
    QFile file(metadataOf(package.key));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    QString page;  // a homepage among the links wins over the first of them
    while (!file.atEnd() && file.pos() < MAX_HEADER) {
        const auto line = QString::fromUtf8(file.readLine(MAX_LINE)).trimmed();
        if (line.isEmpty()) {
            break;
        }
        const auto field = line.section(u':', 0, 0).toLower();
        const auto value = line.section(u':', 1).trimmed();
        if (field == "name"_L1) {
            package.name = value;
        } else if (field == "version"_L1) {
            package.version = value;
        } else if (field == "summary"_L1) {
            package.summary = value == "UNKNOWN"_L1 ? QString() : value;
        } else if (field == "home-page"_L1 && value != "UNKNOWN"_L1) {
            package.homepage = value;
        } else if (field == "project-url"_L1) {
            const auto label = value.section(u',', 0, 0).trimmed().toLower();
            const auto link  = value.section(u',', 1).trimmed();
            if (page.isEmpty() || label.startsWith("home"_L1)) {
                page = link;
            }
        } else if (field == "requires-dist"_L1) {
            if (auto requirement = python::parseRequirement(value)) {
                package.requirements << *std::move(requirement);
            }
        }
    }
    if (package.homepage.isEmpty()) {
        package.homepage = page;
    }
    package.id = python::normalized(package.name);
    return !package.id.isEmpty();
}

/// The dependencies in an .egg-info, which are in a file of their own: a section for each
/// optional part, "[part]" or "[part:condition]".
void readEggRequires(Distribution& package) {
    if (!package.requirements.isEmpty()) {
        return;
    }
    QString marker;
    for (const auto& raw : readSmall(package.key + "/requires.txt"_L1).split('\n')) {
        const auto line = QString::fromUtf8(raw).trimmed();
        if (line.startsWith(u'[') && line.endsWith(u']')) {
            const auto part      = line.sliced(1, line.size() - 2);
            const auto extra     = part.section(u':', 0, 0).trimmed();
            const auto condition = part.section(u':', 1).trimmed();
            QStringList both;
            if (!condition.isEmpty()) {
                both << u'(' + condition + u')';
            }
            if (!extra.isEmpty()) {
                both << "extra == \""_L1 + extra + u'"';
            }
            marker = both.join(" and "_L1);
        } else if (!line.isEmpty()) {
            if (auto requirement = python::parseRequirement(line)) {
                if (!marker.isEmpty()) {
                    requirement->marker = marker;
                }
                package.requirements << *std::move(requirement);
            }
        }
    }
}

/// The first field of a line of comma separated values, and the last.
std::pair<QString, QString> fileAndSize(const QString& line) {
    if (!line.startsWith(u'"')) {
        return {line.section(u',', 0, -3), line.section(u',', -1)};
    }
    const auto end = line.lastIndexOf(u"\","_s);
    return end < 1 ? std::pair<QString, QString>() : std::pair{line.sliced(1, end - 1).replace("\"\""_L1, "\""_L1), line.section(u',', -1)};
}

/// What can be imported from a package with these files, whose paths are relative to site-packages.
/// For "google/protobuf/__init__.py", without a "google/__init__.py", that is "google.protobuf".
QStringList modulesIn(const QStringList& files) {
    static const QRegularExpression name(u"^\\w+(?:/\\w+)*$"_s);
    QSet<QString> folders;  // with an __init__
    QStringList modules;
    for (const auto& file : files) {
        if (file.endsWith("/__init__"_L1)) {
            folders << file.chopped(9);
        }
    }
    for (const auto& file : files) {
        auto module = file;
        for (auto end = file.indexOf(u'/'); end >= 0; end = file.indexOf(u'/', end + 1)) {
            if (const auto folder = file.first(end); folders.contains(folder)) {
                module = folder;
                break;
            }
        }
        // some leave their tests there, which would look like those of the user's projects
        if (name.match(module).hasMatch() && module != "tests"_L1 && !module.startsWith("__editable__"_L1)) {
            modules << module.replace(u'/', u'.');
        }
    }
    modules.removeDuplicates();
    return modules;
}

/// The files of a package: what they take up, and which of them are commands in `bin`.
void readRecord(Distribution& package, const QString& bin) {
    QFile file(package.key + "/RECORD"_L1);
    const bool wheel = file.open(QIODevice::ReadOnly);
    if (!wheel) {
        // from before wheels; its paths are relative to the record, and have no sizes
        file.setFileName(package.key + "/installed-files.txt"_L1);
        if (!file.open(QIODevice::ReadOnly)) {
            return;
        }
    }
    QStringList code;
    const auto start = (wheel ? package.folder : package.key) + u'/';
    while (!file.atEnd() && file.pos() < MAX_RECORD) {
        const auto line = QString::fromUtf8(file.readLine(MAX_LINE)).trimmed();
        if (line.isEmpty()) {
            continue;
        }
        const auto [name, size] = wheel ? fileAndSize(line) : std::pair{line, QString()};
        // most are below the folder of the packages, and need no look at the path
        const bool outside = name.startsWith(u'/') || name.startsWith(".."_L1);
        const auto path    = outside ? QDir::cleanPath(name.startsWith(u'/') ? name : start + name) : start + name;
        bool known         = false;
        const auto bytes   = size.toLongLong(&known);
        package.size += known ? bytes : QFileInfo(path).size();
        if ((path.endsWith(".py"_L1) || path.endsWith(".so"_L1)) && path.startsWith(package.folder + u'/')) {
            const auto below = path.sliced(package.folder.size() + 1);
            code << below.first(below.indexOf(u'.', below.lastIndexOf(u'/') + 1));  // "name.cpython-314-….so"
        }
        if (outside && path.startsWith(bin) && path.indexOf(u'/', bin.size()) < 0 && QFileInfo(path).isFile()) {
            // pip writes files; pipx and uv put links to their environments there
            (QFileInfo(path).isSymLink() ? package.lost : package.commands) << path.sliced(bin.size());
        }
    }
    package.commands.removeDuplicates();
    package.commands.sort();
    package.modules = modulesIn(code);
}

/// For packages whose files say nothing, such as those that run from a folder.
void guessModules(Distribution& package) {
    if (!package.modules.isEmpty()) {
        return;
    }
    package.modules = QString::fromUtf8(readSmall(package.key + "/top_level.txt"_L1)).split(u'\n', Qt::SkipEmptyParts);
    if (package.modules.isEmpty()) {
        package.modules << QString(package.id).replace(u'-', u'_');
    }
}

/// Where a package came from, if not from the package index.
void readAddress(Distribution& package) {
    const auto note = QJsonDocument::fromJson(readSmall(package.key + "/direct_url.json"_L1)).object();
    auto url        = note.value("url"_L1).toString();
    if (url.isEmpty()) {
        return;
    }
    if (const auto vcs = note.value("vcs_info"_L1).toObject(); !vcs.isEmpty()) {
        package.git    = true;
        package.commit = vcs.value("commit_id"_L1).toString();
    } else if (const auto folder = note.value("dir_info"_L1); folder.isObject()) {
        package.local    = true;
        package.editable = folder.toObject().value("editable"_L1).toBool();
    }
    if (const QUrl parsed(url); parsed.isLocalFile()) {
        url = parsed.toLocalFile();
    } else {
        url = parsed.toString(QUrl::RemoveUserInfo);  // may hold a password
    }
    package.address = url;
    // others need a key or a password, which nobody could be asked for
    if (package.git && url.startsWith("http"_L1)) {
        const auto revision  = note.value("vcs_info"_L1).toObject().value("requested_revision"_L1).toString();
        const auto below     = note.value("subdirectory"_L1).toString();
        package.revisionAddress = url + (revision.isEmpty() ? QString() : u'@' + revision) + (below.isEmpty() ? QString() : "#subdirectory="_L1 + below);
    }
}

/// Whether pip was asked for the package by name.
bool wasRequested(const Distribution& package) {
    if (QFileInfo::exists(package.key + "/REQUESTED"_L1) || !package.address.isEmpty()) {
        return true;
    }
    // other installers don't say, and then it is safer to believe that it was
    return !package.key.endsWith(".dist-info"_L1) || (package.installer != "pip"_L1 && package.installer != "uv"_L1);
}

/// The records in a site-packages folder.
QStringList recordsIn(const QString& folder) {
    QStringList records;
    for (const auto& entry : QDir(folder).entryInfoList({u"*.dist-info"_s, u"*.egg-info"_s}, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot)) {
        // pip renames what it is about to delete, and leaves that when it is interrupted
        if (!entry.fileName().startsWith(u'~')) {
            records << entry.filePath();
        }
    }
    return records;
}

std::optional<Distribution> readRecordFolder(const QString& record) {
    Distribution package;
    package.key    = record;
    package.folder = QFileInfo(record).path();
    if (!readMetadata(package)) {
        return std::nullopt;
    }
    readEggRequires(package);
    return package;
}

/// The rest of what is shown of a package, whose commands are in the folder `bin`.
void complete(Distribution& package, const QString& bin) {
    package.installer = QString::fromUtf8(readSmall(package.key + "/INSTALLER"_L1)).trimmed();
    readAddress(package);
    readRecord(package, bin + u'/');
    guessModules(package);
    package.requested = wasRequested(package);
}

/// "3.14" and the folder of its packages, for every Python that has one below `prefix`.
QList<std::pair<QString, QString>> siteFolders(const QString& prefix) {
    QList<std::pair<QString, QString>> found;
    static const QRegularExpression version(u"^python(\\d+\\.\\d+t?)$"_s);
    for (const auto& name : QDir(prefix + "/lib"_L1).entryList({u"python*"_s}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        const auto match  = version.match(name);
        const auto folder = prefix + "/lib/"_L1 + name + "/site-packages"_L1;
        if (match.hasMatch() && QFileInfo(folder).isDir()) {
            found.emplaceBack(match.captured(1), folder);
        }
    }
    return found;
}

/// "3.14.2" for the "3.14" below `prefix`, from its header files; without them, what was asked.
QString fullVersionOf(const QString& prefix, const QString& version) {
    static const QRegularExpression line(uR"(#define\s+PY_VERSION\s+"([0-9.]+))"_s);
    const auto full = line.match(QString::fromUtf8(readSmall(prefix + "/include/python"_L1 + version + "/patchlevel.h"_L1))).captured(1);
    return full.isEmpty() ? QString(version).remove(u't') : full;
}

/// The packages one Python finds, the user's before those of the system.
struct Site {
    QString python;
    QString fullVersion;
    bool present = false;  ///< that Python is installed
    QList<Distribution> packages;
};

/// An edge of the graph: package number `to` is needed by number `from`.
struct Edge {
    qsizetype from = 0;
    qsizetype to   = 0;  ///< -1 when it is not installed
    const python::Requirement* why = nullptr;
    bool optional = false;
};

class Graph {
 public:
    explicit Graph(const Site& site) : m_packages(site.packages), m_environment(python::environment(site.fullVersion)), m_extras(site.packages.size()) {
        for (qsizetype i = 0; i < m_packages.size(); ++i) {
            const auto& package = m_packages.at(i);
            auto& copies        = m_byId[package.id];
            auto& place         = package.system ? copies.system : copies.user;
            place               = place < 0 ? i : place;
        }
        connect();
        reach();
    }

    /// Whether anything that was installed for itself, or by pacman, or that the user's code imports leads to it.
    bool isReached(qsizetype package) const { return m_reached.at(package); }

    const QList<Edge>& edges() const { return m_edges; }

    /// The copy of a package of the user that is in the system's folder.
    const Distribution* systemCopy(const Distribution& package) const {
        const auto system = m_byId.value(package.id).system;
        return !package.system && system >= 0 ? &m_packages.at(system) : nullptr;
    }

    /// The optional parts that `package` may have been installed with.
    QStringList extrasOf(const Distribution& package) const {
        auto extras = package.requested ? completeExtras(package) : QStringList();
        // some ask for nothing on this system
        extras.removeIf([&](const QString& extra) {
            return std::ranges::none_of(package.requirements, [&](const python::Requirement& requirement) {
                return python::applies(requirement.marker, m_environment, extra) && !python::applies(requirement.marker, m_environment);
            });
        });
        return extras;
    }

    /// What needs `package` by way of another one.
    QList<qsizetype> further(qsizetype package) const {
        QList<qsizetype> found{package};
        qsizetype direct = 0;
        for (qsizetype at = 0; at < found.size(); ++at) {
            for (const auto& edge : m_edges) {
                if (edge.to == found.at(at) && !edge.optional && !found.contains(edge.from)) {
                    found << edge.from;
                }
            }
            direct = at == 0 ? found.size() : direct;
        }
        return found.sliced(direct);
    }

 private:
    /// The numbers of the packages with one name; -1 for none.
    struct Copies {
        qsizetype user   = -1;
        qsizetype system = -1;
    };

    /// The package that `from` gets when it asks for `id`; -1 when there is none.
    qsizetype find(const Distribution& from, const QString& id) const {
        const auto [user, system] = m_byId.value(id);
        // pacman's packages were made for each other, and still have one another without the user's
        return from.system ? (system >= 0 ? system : user) : (user >= 0 ? user : system);
    }

    /// Whether the optional parts that `package` is wanted with, or none of them, ask for `requirement`.
    bool isWanted(qsizetype package, const python::Requirement& requirement) const {
        const auto& extras = m_extras.at(package);
        return python::applies(requirement.marker, m_environment)
            || std::ranges::any_of(extras, [&](const QString& extra) { return python::applies(requirement.marker, m_environment, extra); });
    }

    void connect() {
        // wanting an optional part can lead to wanting one of another package, so until nothing changes
        for (bool changed = true; changed;) {
            changed = false;
            for (qsizetype i = 0; i < m_packages.size(); ++i) {
                for (const auto& requirement : m_packages.at(i).requirements) {
                    const auto to = find(m_packages.at(i), requirement.key);
                    if (to < 0 || requirement.extras.isEmpty() || !isWanted(i, requirement)) {
                        continue;
                    }
                    for (const auto& extra : requirement.extras) {
                        if (!m_extras.at(to).contains(extra)) {
                            m_extras[to].insert(extra);
                            changed = true;
                        }
                    }
                }
            }
        }
        for (qsizetype i = 0; i < m_packages.size(); ++i) {
            const auto& package = m_packages.at(i);
            // pip does not note which optional parts were asked for by hand
            const auto extras = package.requested && !package.packaged ? completeExtras(package) : QStringList();
            QHash<QString, qsizetype> seen;  // a dependency can be written once per optional part
            for (const auto& requirement : package.requirements) {
                const auto to = find(package, requirement.key);
                if (to == i) {
                    continue;
                }
                const bool wanted = isWanted(i, requirement);
                const bool optional = !wanted && to >= 0
                    && std::ranges::any_of(extras, [&](const QString& extra) { return python::applies(requirement.marker, m_environment, extra); });
                if (!wanted && !optional) {
                    continue;
                }
                if (const auto old = seen.constFind(requirement.key); old != seen.constEnd()) {
                    if (wanted && m_edges.at(*old).optional) {
                        m_edges[*old] = {.from = i, .to = to, .why = &requirement, .optional = false};
                    }
                    continue;
                }
                seen.insert(requirement.key, m_edges.size());
                m_edges << Edge{.from = i, .to = to, .why = &requirement, .optional = optional};
            }
        }
    }

    /// The optional parts that `package` may have been installed with, because all they need is there.
    QStringList completeExtras(const Distribution& package) const {
        static const QRegularExpression pattern(uR"re(\bextra\s*===?\s*["']([^"']+)["']|["']([^"']+)["']\s*===?\s*extra\b)re"_s);
        QStringList extras;
        for (const auto& requirement : package.requirements) {
            for (const auto& match : pattern.globalMatch(requirement.marker)) {
                extras << match.captured(1) + match.captured(2);
            }
        }
        extras.removeDuplicates();
        extras.removeIf([&](const QString& extra) {
            return std::ranges::any_of(package.requirements, [&](const python::Requirement& requirement) {
                return find(package, requirement.key) < 0 && python::applies(requirement.marker, m_environment, extra);
            });
        });
        return extras;
    }

    void reach() {
        m_reached.fill(false, m_packages.size());
        QList<qsizetype> open;
        for (qsizetype i = 0; i < m_packages.size(); ++i) {
            if (m_packages.at(i).packaged || m_packages.at(i).requested || !m_packages.at(i).usedBy.isEmpty()) {
                m_reached[i] = true;
                open << i;
            }
        }
        while (!open.isEmpty()) {
            const auto from = open.takeLast();
            for (const auto& edge : std::as_const(m_edges)) {
                if (edge.from == from && edge.to >= 0 && !m_reached.at(edge.to)) {
                    m_reached[edge.to] = true;
                    open << edge.to;
                }
            }
        }
    }

    const QList<Distribution>& m_packages;
    python::Environment m_environment;
    QList<QSet<QString>> m_extras;  ///< the optional parts each one is wanted with
    QHash<QString, Copies> m_byId;
    QList<Edge> m_edges;
    QList<bool> m_reached;
};

PythonPackage shown(const Distribution& package, const QString& python) {
    PythonPackage item;
    item.key       = package.key;
    item.name      = package.name;
    item.version   = package.version;
    item.summary   = package.summary;
    item.homepage  = package.homepage;
    item.installer = package.installer;
    item.address   = package.address;
    item.commit    = package.commit;
    item.editable  = package.editable;
    item.requested = package.requested;
    item.revisionAddress = package.revisionAddress;
    item.location  = package.folder;
    item.python    = python;
    item.commands  = package.commands;
    item.lost      = package.lost;
    item.usedBy    = package.usedBy;
    item.usedApart = package.usedApart;
    item.size      = package.size;
    item.system    = package.system;
    item.origin    = package.system    ? u"sudo"_s
        : package.git                  ? u"git"_s
        : package.local                ? u"folder"_s
        : !package.address.isEmpty()   ? u"file"_s
        : package.installer == "pip"_L1 ? u"pip"_s
                                       : u"other"_s;
    return item;
}

/// `kept` tells whether something that is still wanted needs it, and `reached` whether it would at least like it.
QString statusOf(const PythonPackage& item, const Distribution& package, bool kept, bool reached) {
    const bool used = !package.usedBy.isEmpty();
    if (package.requested) {
        return !item.commands.isEmpty() || !item.lost.isEmpty() || !item.neededBy.isEmpty() ? u"wanted"_s : used ? u"used"_s : u"unclear"_s;
    }
    if (!reached) {
        return u"leftover"_s;
    }
    return kept ? u"needed"_s : used ? u"used"_s : u"optional"_s;
}

/// Which packages of a site the user's code imports. `standard` is the folder of Python's own
/// modules, and `launchers` are the commands that pip wrote.
void findUses(Site& site, const python::Code& code, const QString& standard, const QSet<QString>& launchers) {
    struct Module {
        QString name;
        Distribution* package;
    };
    QHash<QString, QList<Module>> modules;  // by the first part of the name
    for (auto& package : site.packages) {
        for (const auto& module : std::as_const(package.modules)) {
            modules[module.section(u'.', 0, 0)] << Module{module, &package};
        }
    }
    // these come first for Python
    modules.removeIf([&](const auto& entry) { return QFileInfo::exists(standard + u'/' + entry.key() + ".py"_L1) || QFileInfo::exists(standard + u'/' + entry.key() + "/__init__.py"_L1); });

    for (const auto& [path, file] : code.files.asKeyValueRange()) {
        if (file.imports.isEmpty() || launchers.contains(path)) {
            continue;
        }
        const auto folder = path.section(u'/', 0, -2);
        auto top          = folder;  // where the package that the file is part of starts
        while (code.files.contains(top + "/__init__.py"_L1)) {
            top = top.section(u'/', 0, -2);
        }
        const auto isLocal = [&](const QString& name) {
            return std::ranges::any_of(QStringList{folder, top}, [&](const QString& at) {
                return code.files.contains(at + u'/' + name + ".py"_L1) || code.files.contains(at + u'/' + name + "/__init__.py"_L1);
            });
        };
        QSet<Distribution*> used;
        for (const auto& import : file.imports) {
            const auto first      = import.section(u'.', 0, 0);
            const auto candidates = modules.constFind(first);
            if (candidates == modules.constEnd() || isLocal(first)) {
                continue;
            }
            // several packages can share the first part, and then the closest one is meant
            qsizetype best = 0;
            QList<Distribution*> closest;
            for (const auto& [name, package] : *candidates) {
                const bool inside = import == name || import.startsWith(name + u'.');
                // the user's copy is used instead of the one in the system's folder
                if (!inside || name.size() < best || (name.size() == best && !closest.isEmpty() && package->system && !closest.constFirst()->system)) {
                    continue;
                }
                if (name.size() > best) {
                    closest.clear();
                    best = name.size();
                }
                closest << package;
            }
            if (closest.isEmpty()) {
                for (const auto& [name, package] : *candidates) {
                    if (name.startsWith(import + u'.')) {
                        closest << package;
                    }
                }
            }
            used.unite(QSet<Distribution*>(closest.cbegin(), closest.cend()));
        }
        const bool apart = code.isApart(path);
        for (auto* package : std::as_const(used)) {
            // the code of the package itself
            if (!package->local || !path.startsWith(package->address + u'/')) {
                (apart ? package->usedApart : package->usedBy) << path;
            }
        }
    }
    for (auto& package : site.packages) {
        package.usedBy.sort();
        package.usedApart.sort();
    }
}

QList<PythonPackage> listSite(const Site& site) {
    QList<PythonPackage> items;
    const Graph graph(site);
    const auto& packages = site.packages;
    for (qsizetype i = 0; i < packages.size(); ++i) {
        const auto& package = packages.at(i);
        if (package.packaged) {
            continue;
        }
        auto item = shown(package, site.python);
        // first what keeps it, then what only would like it, and last what is of no use itself
        std::array<QList<PythonLink>, 3> neededBy;
        for (const auto& edge : graph.edges()) {
            if (edge.from == i) {
                const auto* other = edge.to < 0 ? nullptr : &packages.at(edge.to);
                item.needs << PythonLink{
                    .name     = other != nullptr ? other->name : edge.why->name,
                    .key      = other != nullptr && !other->packaged ? other->key : QString(),
                    .wanted   = edge.why->specifier,
                    .version  = other != nullptr ? other->version : QString(),
                    .packaged = other != nullptr && other->packaged,
                    .optional = edge.optional,
                    .fits     = other != nullptr && python::satisfies(other->version, edge.why->specifier).value_or(true),
                };
            } else if (edge.to == i) {
                const auto& other = packages.at(edge.from);
                neededBy.at(!graph.isReached(edge.from) ? 2 : edge.optional ? 1 : 0) << PythonLink{
                    .name     = other.name,
                    .key      = other.packaged ? QString() : other.key,
                    .wanted   = edge.why->specifier,
                    .version  = other.version,
                    .packaged = other.packaged,
                    .optional = edge.optional,
                    .fits     = python::satisfies(package.version, edge.why->specifier).value_or(true),
                };
            }
        }
        item.extras   = graph.extrasOf(package);
        item.neededBy = neededBy[0] + neededBy[1] + neededBy[2];
        for (const auto other : graph.further(i)) {
            item.alsoAffected << packages.at(other).name;
        }
        item.alsoAffected.removeDuplicates();
        item.alsoAffected.sort(Qt::CaseInsensitive);
        if (const auto* copy = graph.systemCopy(package); copy != nullptr) {
            item.fallback = copy->version;
            item.hidden   = copy->packaged && copy->version != package.version ? copy->version : QString();
        }
        item.status = site.present ? statusOf(item, package, !neededBy[0].isEmpty(), graph.isReached(i)) : u"stranded"_s;
        std::ranges::stable_sort(item.needs, {}, &PythonLink::optional);
        items << item;
    }
    return items;
}

/// The apps in a folder of environments, one in each.
struct Environments {
    QString folder;
    QString tool;  ///< "pipx" or "uv"
    bool system = false;
};

struct Note {
    PythonPackage request;  ///< only what it takes to install it again
    QString id;  ///< normalized name of the package an environment is for
    QStringList commands;
    QStringList lost;  ///< see PythonPackage
    QStringList added;  ///< normalized names of what the user had put in
};

/// What uv was asked for, from its receipt: requirements = [ { name = "httpie", extras = ["socks"] }, … ],
/// the first for the app itself. `request` stays empty when there is something it can't be asked for again with.
/// Returns the normalized names of the others.
QStringList readRequest(PythonPackage& package, const QString& receipt) {
    static const QRegularExpression list(uR"re(\brequirements\s*=\s*\[((?:\s*\{(?:[^{}"]|"[^"]*")*\}\s*,?)*)\s*\])re"_s);
    static const QRegularExpression entry(uR"re(\{((?:[^{}"]|"[^"]*")*)\})re"_s);
    static const QRegularExpression field(uR"re(([\w-]+)\s*=\s*("([^"]*)"|\[([^\]]*)\]|[^\s,]+))re"_s);
    static const QRegularExpression python(uR"re((?:^|\n)python\s*=\s*"([^"]+)")re"_s);
    static const QRegularExpression rules(u"(?:^|\\n)[a-z-]*(?:constraints|overrides|excludes)[a-z-]*\\s*=\\s*\\[\\s*[^\\s\\]]"_s);
    static const QRegularExpression revision(u"[?&](?:rev|tag|branch)=([^&]+)"_s);
    static const QRegularExpression folder(u"[?&]subdirectory=([^&]+)"_s);
    static const QRegularExpression options(u"(?:^|\\n)\\[tool\\.options\\b"_s);
    bool known    = !rules.match(receipt).hasMatch();
    package.tuned = options.match(receipt).hasMatch();
    QStringList all;
    QStringList names;
    QString pin;
    for (const auto& match : entry.globalMatch(list.match(receipt).captured(1))) {
        QHash<QString, QString> fields;
        for (const auto& part : field.globalMatch(match.captured(1))) {
            fields.insert(part.captured(1), part.captured(3) + part.captured(4));
        }
        auto text = fields.take(u"name"_s);
        names << python::normalized(text);
        if (const auto extras = fields.take(u"extras"_s).remove(u'"').remove(u' '); !extras.isEmpty()) {
            text += u'[' + extras + u']';
        }
        if (const auto git = fields.take(u"git"_s); !git.isEmpty()) {
            const auto wanted = revision.match(git).captured(1);
            const auto below  = folder.match(git).captured(1);
            text += " @ git+"_L1 + git.section(u'?', 0, 0) + (wanted.isEmpty() ? QString() : u'@' + wanted) + (below.isEmpty() ? QString() : "#subdirectory="_L1 + below);
        }
        const auto versions = fields.take(u"specifier"_s);
        if (all.isEmpty()) {
            pin = versions;
        } else {
            text += versions;
        }
        known = known && fields.isEmpty();  // a folder is not, for example
        all << text;
    }
    if (!known) {
        return names.mid(1);
    }
    package.request      = all.value(0);
    package.pin          = pin;
    package.with         = all.mid(1);
    package.wantedPython = python.match(receipt).captured(1);
    return names.mid(1);
}

/// What the tool noted about an environment.
Note noteOf(const QString& environment, bool pipx) {
    auto name = QFileInfo(environment).fileName();
    QStringList commands;
    QStringList lost;
    QStringList added;
    PythonPackage request;
    if (pipx) {
        const auto note = QJsonDocument::fromJson(readSmall(environment + "/pipx_metadata.json"_L1)).object();
        const auto main = note.value("main_package"_L1).toObject();
        const auto add  = [&commands](const QJsonObject& package) {
            for (const auto& app : package.value("apps"_L1).toArray()) {
                commands << app.toString() + package.value("suffix"_L1).toString();
            }
            if (package.value("include_dependencies"_L1).toBool()) {
                for (const auto& app : package.value("apps_of_dependencies"_L1).toArray()) {
                    commands << app.toString();
                }
            }
        };
        add(main);
        for (const auto& injected : note.value("injected_packages"_L1).toObject()) {
            const auto wanted = injected.toObject().value("package_or_url"_L1).toString();
            const auto called = injected.toObject().value("package"_L1).toString();
            added << python::normalized(called);
            request.with << (wanted.isEmpty() ? called : wanted);
            if (injected.toObject().value("include_apps"_L1).toBool()) {
                add(injected.toObject());
            }
        }
        if (const auto written = main.value("package"_L1).toString(); !written.isEmpty()) {
            name = written;
        }
    } else {
        // entrypoints = [ { name = "http", install-path = "…" }, … ]
        const auto note = QString::fromUtf8(readSmall(environment + "/uv-receipt.toml"_L1));
        added           = readRequest(request, note);
        static const QRegularExpression entry(uR"re(\{[^{}]*?\bname\s*=\s*"([^"]+)"[^{}]*?\binstall-path\s*=\s*"([^"]+)")re"_s);
        for (const auto& match : entry.globalMatch(note)) {
            // uv puts a link there, but anything else may have taken its place
            const QFileInfo launcher(match.captured(2));
            const auto target = launcher.canonicalFilePath();
            const bool own    = !launcher.exists() || (launcher.isSymLink() && target.startsWith(QFileInfo(environment).canonicalFilePath() + u'/'));
            (own ? commands : lost) << match.captured(1);
        }
        static const QRegularExpression source(uR"re(\binstall-path\s*=\s*"[^"]+"[^{}]*?\bfrom\s*=\s*"([^"]+)")re"_s);
        for (const auto& match : source.globalMatch(note)) {
            if (const auto from = python::normalized(match.captured(1)); added.contains(from) && !request.commandsFrom.contains(from)) {
                request.commandsFrom << from;
            }
        }
    }
    commands.removeDuplicates();
    commands.sort();
    return {.request = request, .id = python::normalized(name), .commands = commands, .lost = lost, .added = added};
}

/// What is in `site`, the environment of the app `id`, into which the user had those put that are
/// marked as requested. What is missing in there goes to `unmet`.
QList<PythonPart> partsOf(const Site& site, const QString& id, QList<PythonLink>& unmet) {
    const Graph graph(site);
    QList<PythonPart> parts;
    for (qsizetype i = 0; i < site.packages.size(); ++i) {
        const auto& package = site.packages.at(i);
        PythonPart part{.id = package.id, .name = package.name, .version = package.version, .summary = package.summary, .role = {}, .neededBy = {}, .limits = {}, .size = package.size, .indexed = package.address.isEmpty()};
        part.role = package.id == id ? u"app"_s : package.requested ? u"added"_s : graph.isReached(i) ? u"needed"_s : u"stray"_s;
        for (const auto& edge : graph.edges()) {
            if (edge.to == i) {
                const auto& other = site.packages.at(edge.from);
                part.neededBy << other.name;
                part.limits << PythonLink{.name = other.name, .key = {}, .wanted = edge.why->specifier, .version = {}, .fits = python::satisfies(package.version, edge.why->specifier).value_or(true)};
            }
        }
        parts << part;
    }
    for (const auto& edge : graph.edges()) {
        const auto* other = edge.to < 0 ? nullptr : &site.packages.at(edge.to);
        const bool fits   = other != nullptr && python::satisfies(other->version, edge.why->specifier).value_or(true);
        if (!fits && !edge.optional && graph.isReached(edge.from)) {
            unmet << PythonLink{.name = other != nullptr ? other->name : edge.why->name, .key = {}, .wanted = edge.why->specifier, .version = other != nullptr ? other->version : QString(), .fits = false};
        }
    }
    std::ranges::stable_sort(parts, [](const PythonPart& a, const PythonPart& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return parts;
}

QList<PythonPackage> listEnvironments(const Environments& environments) {
    QList<PythonPackage> items;
    for (const auto& entry : QDir(environments.folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const auto environment = entry.filePath();
        const auto sites       = siteFolders(environment);
        if (sites.isEmpty()) {
            continue;
        }
        const auto [request, id, commands, lost, added] = noteOf(environment, environments.tool == "pipx"_L1);
        // the environment has a link to the Python it was made with
        const auto current           = python::versionAt(environment + "/bin/python"_L1);
        const auto working           = std::ranges::find(sites, current, &std::pair<QString, QString>::first);
        const auto& [python, folder] = working != sites.end() ? *working : sites.constLast();
        std::optional<Distribution> main;
        Site site{.python = python, .fullVersion = QString(python).remove(u't'), .present = true, .packages = {}};
        qint64 size = 0;
        for (const auto& record : recordsIn(folder)) {
            if (auto package = readRecordFolder(record)) {
                complete(*package, environment + "/bin"_L1);
                size += package->size;
                if (package->id == id) {
                    main = *package;
                }
                site.packages << *std::move(package);
            }
        }
        if (!main) {
            continue;
        }
        auto item     = shown(*main, python);
        item.key      = environment;
        item.location = environment;
        item.origin   = environments.tool;
        item.system   = environments.system;
        item.size     = size;  // with everything it brought along
        item.commands = commands.isEmpty() && lost.isEmpty() ? main->commands : commands;
        item.lost     = lost;
        item.request  = request.request;
        item.pin      = request.pin;
        item.with     = request.with;
        item.wantedPython = request.wantedPython;
        item.commandsFrom = request.commandsFrom;
        item.tuned    = request.tuned;
        for (auto& package : site.packages) {
            package.requested = package.id == id || added.contains(package.id);
        }
        item.inside   = partsOf(site, id, item.needs);
        item.status   = current == python ? u"wanted"_s : u"stranded"_s;
        items << item;
    }
    return items;
}

}  // namespace

namespace python {

QString versionAt(const QString& path) {
    static const QRegularExpression version(u"^python(\\d+\\.\\d+t?)$"_s);
    return version.match(QFileInfo(QFileInfo(path).canonicalFilePath()).fileName()).captured(1);
}

Contents contentsOf(const QString& environment, const std::optional<QStringList>& asked, const QString& project, bool full) {
    Contents contents;
    const auto sites = siteFolders(environment);
    if (sites.isEmpty()) {
        return contents;
    }
    const auto current           = versionAt(environment + "/bin/python"_L1);
    const auto working           = std::ranges::find(sites, current, &std::pair<QString, QString>::first);
    const auto& [python, folder] = working != sites.end() ? *working : sites.constLast();
    const auto records           = recordsIn(folder);
    contents.folder              = folder;
    contents.python              = python;
    contents.working             = working != sites.end();
    contents.count               = static_cast<int>(records.size());
    if (!full) {
        return contents;
    }
    Site site{.python = python, .fullVersion = QString(python).remove(u't'), .present = true, .packages = {}};
    static const QSet<QString> TOOLS{u"pip"_s, u"setuptools"_s, u"wheel"_s};
    QString own;
    for (const auto& record : records) {
        if (auto package = readRecordFolder(record)) {
            complete(*package, environment + "/bin"_L1);
            if (package->local && !project.isEmpty() && QFileInfo(package->address).canonicalFilePath() == QFileInfo(project).canonicalFilePath()) {
                own = package->id;
            }
            package->requested = package->id == own || (asked ? asked->contains(package->id) : package->requested && !TOOLS.contains(package->id));
            site.packages << *std::move(package);
        }
    }
    contents.inside = partsOf(site, own, contents.unmet);
    for (auto& part : contents.inside) {
        if (part.role == "stray"_L1 && TOOLS.contains(part.id)) {
            part.role = u"app"_s;
        }
    }
    return contents;
}

QSet<QString> commandFiles(const QStringList& prefixes) {
    QSet<QString> files;
    for (const auto& prefix : prefixes) {
        const auto bin = QFileInfo(prefix + "/bin"_L1).canonicalFilePath();
        if (bin.isEmpty()) {
            continue;
        }
        for (const auto& [version, folder] : siteFolders(prefix)) {
            for (const auto& record : recordsIn(folder)) {
                QFile file(record + "/RECORD"_L1);
                const bool wheel = file.open(QIODevice::ReadOnly);
                if (!wheel) {
                    file.setFileName(record + "/installed-files.txt"_L1);
                    if (!file.open(QIODevice::ReadOnly)) {
                        continue;
                    }
                }
                const auto start = (wheel ? folder : record) + u'/';
                while (!file.atEnd() && file.pos() < MAX_RECORD) {
                    const auto line = QString::fromUtf8(file.readLine(MAX_LINE)).trimmed();
                    const auto [name, size] = wheel ? fileAndSize(line) : std::pair{line, QString()};
                    // a bin folder is never below the folder of the packages
                    if (!name.startsWith(u'/') && !name.startsWith(".."_L1)) {
                        continue;
                    }
                    const QFileInfo info(QDir::cleanPath(name.startsWith(u'/') ? name : start + name));
                    bool known       = false;
                    const auto bytes = size.toLongLong(&known);
                    if (info.isSymLink() || !info.isFile() || (known && bytes != info.size())) {
                        continue;
                    }
                    if (const auto path = info.canonicalFilePath(); QFileInfo(path).path() == bin) {
                        files << path;
                    }
                }
            }
        }
    }
    return files;
}

Places places() {
    const auto home  = QDir::homePath();
    const auto data  = qEnvironmentVariable("XDG_DATA_HOME", home + "/.local/share"_L1);
    const auto given = [](const char* name, const QString& below) {
        const auto value = qEnvironmentVariable(name);
        return value.isEmpty() ? QStringList() : QStringList{value + below};
    };
    // pipx used ~/.local/pipx before 1.3 and stays with it where it exists
    auto pipx = given("PIPX_HOME", u"/venvs"_s) + QStringList{data + "/pipx/venvs"_L1, home + "/.local/pipx/venvs"_L1};
    auto uv   = given("UV_TOOL_DIR", QString()) + QStringList{data + "/uv/tools"_L1};
    pipx.removeDuplicates();
    uv.removeDuplicates();
    return {.user = home + "/.local"_L1, .system = u"/usr"_s, .pipx = pipx, .systemPipx = {u"/opt/pipx/venvs"_s}, .uv = uv};
}

QList<PythonPackage> scan(const Places& places, const OwnedOf& ownedOf, const Code& code) {
    QList<Site> sites;
    const auto siteOf = [&](const QString& version) -> Site& {
        const auto known = std::ranges::find(sites, version, &Site::python);
        if (known != sites.end()) {
            return *known;
        }
        sites << Site{.python = version, .fullVersion = fullVersionOf(places.system, version), .present = python::versionAt(places.system + "/bin/python"_L1 + version) == version, .packages = {}};
        return sites.last();
    };
    for (const auto& [version, folder] : siteFolders(places.user)) {
        auto& site = siteOf(version);
        for (const auto& record : recordsIn(folder)) {
            if (auto package = readRecordFolder(record)) {
                complete(*package, places.user + "/bin"_L1);
                site.packages << *std::move(package);
            }
        }
    }
    QStringList records;
    QSet<QString> files;
    const auto systemSites = siteFolders(places.system);
    for (const auto& [version, folder] : systemSites) {
        for (const auto& record : recordsIn(folder)) {
            records << record;
            files << metadataOf(record);
        }
    }
    const auto owned = files.isEmpty() ? QSet<QString>() : ownedOf(files);
    for (const auto& [version, folder] : systemSites) {
        auto& site = siteOf(version);
        for (const auto& record : std::as_const(records)) {
            if (!record.startsWith(folder + u'/')) {
                continue;
            }
            auto package = readRecordFolder(record);
            if (!package) {
                continue;
            }
            package->system   = true;
            package->packaged = owned.contains(metadataOf(record));
            if (!package->packaged) {
                complete(*package, places.system + "/bin"_L1);
            }
            site.packages << *std::move(package);
        }
    }

    QList<PythonPackage> items;
    for (auto& site : sites) {
        if (!code.files.isEmpty()) {
            QSet<QString> launchers;
            for (const auto& package : std::as_const(site.packages)) {
                for (const auto& command : package.commands) {
                    launchers << (package.system ? places.system : places.user) + "/bin/"_L1 + command;
                }
            }
            findUses(site, code, places.system + "/lib/python"_L1 + (site.present ? site.python : versionAt(places.system + "/bin/python3"_L1)), launchers);
        }
        items << listSite(site);
    }
    QList<Environments> environments;
    for (const auto& folder : places.pipx) {
        environments << Environments{.folder = folder, .tool = u"pipx"_s};
    }
    for (const auto& folder : places.systemPipx) {
        environments << Environments{.folder = folder, .tool = u"pipx"_s, .system = true};
    }
    for (const auto& folder : places.uv) {
        environments << Environments{.folder = folder, .tool = u"uv"_s};
    }
    for (const auto& folder : std::as_const(environments)) {
        items << listEnvironments(folder);
    }
    std::ranges::stable_sort(items, [](const PythonPackage& a, const PythonPackage& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    return items;
}

}  // namespace python
