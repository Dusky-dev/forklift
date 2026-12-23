// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonclient.hpp"
#include "pi/alpm.hpp"
#include "qt_utils.hpp"

#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

/// Which of `files` packages own. All of them when the packages can't be read: pacman's would
/// look like the user's otherwise, and be offered as leftovers.
QSet<QString> ownedOf(const QSet<QString>& files) {
    const auto handle = pi::alpm::Handle::open();
    if (!handle) {
        return files;
    }
    QSet<QString> owned;
    bool any = false;
    handle->for_each_installed_file([&](std::string_view file) {
        any = true;
        // the other files need not be converted
        if (file.ends_with("/METADATA") || file.ends_with("/PKG-INFO") || file.ends_with(".egg-info")) {
            if (const auto path = u'/' + QString::fromUtf8(file.data(), static_cast<qsizetype>(file.size())); files.contains(path)) {
                owned << path;
            }
        }
    });
    return any ? owned : files;
}

bool isOfKind(const PythonPackage& package, const QString& kind) {
    if (kind.isEmpty()) {
        return true;
    }
    if (kind == "apps"_L1 || kind == "libraries"_L1) {
        return (package.commands.isEmpty() && package.lost.isEmpty()) == (kind == "libraries"_L1);
    }
    return kind == "hiding"_L1 ? !package.hidden.isEmpty() : package.status == kind;
}

}  // namespace

PythonClient::PythonClient(QObject* parent) : QObject(parent) {
    connect(&m_scanning, &QFutureWatcher<QList<PythonPackage>>::finished, this, [this] {
        if (std::exchange(m_again, false)) {
            refresh();
            return;
        }
        if (!std::exchange(m_dropped, false)) {
            setPackages(m_scanning.result());
        }
        emit loadingChanged();
    });
}

PythonClient::~PythonClient() {
    m_scanning.disconnect(this);
    m_scanning.waitForFinished();
}

void PythonClient::setPackages(const QList<PythonPackage>& packages) {
    if (packages != m_packages) {
        m_packages = packages;
        ++m_revision;
        emit changed();
    }
}

void PythonClient::refresh() {
    m_dropped = false;
    if (m_scanning.isRunning()) {
        m_again = true;
        return;
    }
    m_scanning.setFuture(QtConcurrent::run([] { return python::scan(python::places(), ownedOf); }));
    emit loadingChanged();
}

void PythonClient::clear() {
    m_again   = false;
    m_dropped = m_scanning.isRunning();
    setPackages({});
}

QList<PythonPackage> PythonClient::list(const QString& kind, const QString& query) const {
    const auto wanted = query.trimmed();
    QList<PythonPackage> found;
    std::ranges::copy_if(m_packages, std::back_inserter(found), [&](const PythonPackage& package) {
        const auto has = [&wanted](const QString& text) { return text.contains(wanted, Qt::CaseInsensitive); };
        return isOfKind(package, kind) && (wanted.isEmpty() || has(package.name) || has(package.summary) || std::ranges::any_of(package.commands, has));
    });
    return found;
}

int PythonClient::countOf(const QString& kind) const {
    return static_cast<int>(std::ranges::count_if(m_packages, [&kind](const PythonPackage& package) { return isOfKind(package, kind); }));
}

qint64 PythonClient::sizeOf(const QString& kind) const {
    qint64 size = 0;
    for (const auto& package : m_packages) {
        size += isOfKind(package, kind) ? package.size : 0;
    }
    return size;
}

PythonPackage PythonClient::package(const QString& key) const {
    const auto found = std::ranges::find(m_packages, key, &PythonPackage::key);
    return found != m_packages.end() ? *found : PythonPackage();
}

bool PythonClient::canRemove(const QString& key) const {
    const auto found = package(key);
    return !found.name.isEmpty() && python::obstacle(found, m_packages) == python::Obstacle::None;
}

QString PythonClient::obstacle(const QString& key) const {
    const auto found = package(key);
    if (found.name.isEmpty()) {
        return {};
    }
    PythonPackage other;
    switch (python::obstacle(found, m_packages, &other)) {
    case python::Obstacle::Command:
        if (other.name.isEmpty()) {
            return tr("It can't be removed now, because another program has put its own command in place of one of its commands (%1), and that would be deleted as well.").arg(found.lost.join(", "_L1));
        }
        return tr("It can't be removed yet: %1 %2 from %3 has a command of the same name, which would be deleted as well. Remove that one first. If you want to keep it, install it again afterwards.")
            .arg(other.name, other.version, other.origin == "pipx"_L1 || other.origin == "uv"_L1 ? other.origin : tr("pip for Python %1").arg(other.python));
    case python::Obstacle::Name: return tr("It can't be removed from here, because its record is damaged.");
    case python::Obstacle::Root:
    case python::Obstacle::None: break;
    }
    return {};
}

QString PythonClient::consequences(const QStringList& keys) const {
    constexpr qsizetype SHOWN = 12;
    const auto listed = [](const QStringList& names) {
        return names.size() > SHOWN ? tr("%1 and %2 more").arg(names.first(SHOWN).join(", "_L1)).arg(names.size() - SHOWN) : names.join(", "_L1);
    };
    const auto result = removal(keys);
    QStringList broken;
    for (const auto& link : result.breaks) {
        broken << (link.packaged ? tr("%1 (from pacman)").arg(link.name) : link.name);
    }
    broken << result.alsoBreaks;

    QStringList lines;
    lines << (broken.isEmpty() ? tr("No other installed package needs what is removed. Scripts of your own still might.")
                               : tr("These stay installed but stop working, or lose a part: %1.").arg(listed(broken)));
    if (!result.commands.isEmpty()) {
        lines << tr("These commands disappear: %1.").arg(listed(result.commands));
    }
    if (!result.leftovers.isEmpty()) {
        lines << tr("Nothing needs these afterwards, and they are kept as leftovers: %1.").arg(listed(result.leftoverNames));
    }
    QStringList folders;
    QStringList replaced;
    for (const auto& package : m_packages) {
        if (keys.contains(package.key)) {
            if (package.origin == "folder"_L1) {
                folders << package.address;
            }
            if (!package.fallback.isEmpty()) {
                replaced << tr("%1 %2").arg(package.name, package.fallback);
            }
        }
    }
    if (!replaced.isEmpty()) {
        lines << tr("The copies in the system's folder are used from then on: %1.").arg(listed(replaced));
    }
    if (!folders.isEmpty()) {
        lines << tr("The folders they were installed from are kept: %1.").arg(listed(folders));
    }
    lines << tr("This frees up %1. Settings and data of the packages are kept.").arg(qt_utils::format_size(result.size));
    return lines.join("\n\n"_L1);
}
