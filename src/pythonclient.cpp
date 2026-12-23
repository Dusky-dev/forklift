// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonclient.hpp"
#include "pi/alpm.hpp"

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
        return package.commands.isEmpty() == (kind == "libraries"_L1);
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
