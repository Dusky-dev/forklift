// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "aurclient.hpp"
#include "packagelist.hpp"

/// What the user collected to install and remove. Pending actions survive navigation and are reconciled after a database reload.
struct PendingChanges {
    QStringList install;
    QStringList remove;
    QList<AurPackage> aur;

    [[nodiscard]] int count() const {
        return static_cast<int>(install.size() + remove.size() + aur.size());
    }

    /// Adds the packages that are installed, for removal, or those that are not, for installing.
    /// A list of both must not end up doing two things. Returns whether that changed anything.
    bool add(const QStringList& names, bool installed, const PackageList& packages) {
        auto& queue = installed ? remove : install;
        QSet<QString> known(queue.cbegin(), queue.cend());
        const auto before = queue.size();
        for (const auto& name : names) {
            const auto* pkg = packages.find(name);
            if (pkg != nullptr && pkg->installed() == installed && !known.contains(name)) {
                known.insert(name);
                queue << name;
            }
        }
        return queue.size() != before;
    }

    /// An empty catalog also represents a failed load. It says nothing about what changed.
    [[nodiscard]] bool prune(const PackageList& packages) {
        if (packages.size() == 0) {
            return false;
        }
        const auto before = count();
        install.removeIf([&packages](const QString& name) {
            const auto* pkg = packages.find(name);
            return pkg == nullptr || pkg->foreign() || pkg->installed();
        });
        remove.removeIf([&packages](const QString& name) {
            const auto* pkg = packages.find(name);
            return pkg == nullptr || !pkg->installed();
        });
        // The catalog contains all repository packages and installed foreign packages.
        aur.removeIf([&packages](const AurPackage& pkg) { return packages.find(pkg.name) != nullptr; });
        return count() != before;
    }
};
