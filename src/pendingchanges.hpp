// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "aurclient.hpp"
#include "packagelist.hpp"

#include <QtQml/qqmlregistration.h>

/// A Flatpak app to install, or one installed copy of it to remove.
struct PendingFlatpak {
    Q_GADGET
    QML_VALUE_TYPE(pendingFlatpak)
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString key MEMBER key FINAL)
    Q_PROPERTY(QString title MEMBER title FINAL)
    Q_PROPERTY(bool removal READ removal FINAL)

 public:
    QString id;
    QString key;  ///< the installed copy to remove; empty to install the app
    QString title;

    [[nodiscard]] bool removal() const { return !key.isEmpty(); }
    [[nodiscard]] bool is(const QString& appId, const QString& copy) const {
        return copy.isEmpty() ? !removal() && id == appId : key == copy;
    }
};

/// A Python package to change, or an app to install.
struct PendingPython {
    Q_GADGET
    QML_VALUE_TYPE(pendingPython)
    Q_PROPERTY(QString key MEMBER key FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString summary MEMBER summary FINAL)
    Q_PROPERTY(QString origin MEMBER origin FINAL)
    Q_PROPERTY(QString action MEMBER action FINAL)
    Q_PROPERTY(QString environment MEMBER environment FINAL)
    Q_PROPERTY(QString app MEMBER app FINAL)

 public:
    QString key;  ///< of the PythonPackage; of a new app its name after a colon, and for a part of an environment both
    QString name;
    QString summary;
    QString origin;
    QString action;  ///< "remove", "move" (from pip to uv), "repair" (install it for the current Python), "install", "add" (to an environment), "take" (out of one) or "update" (in one of a project)
    QString environment;  ///< the PythonPackage whose environment is to change
    QString app;          ///< the name of that one
    QString version{};    ///< the newest one when a package to install was looked up

    static QString keyIn(const QString& environment, const QString& id) { return environment + QLatin1Char(':') + id; }
};

/// What the user collected to install and remove. Pending actions survive navigation and are reconciled after a database reload.
struct PendingChanges {
    QStringList install;
    QStringList remove;
    QList<AurPackage> aur;
    QList<PendingFlatpak> flatpak;
    QList<PendingPython> python;

    [[nodiscard]] int count() const {
        return static_cast<int>(install.size() + remove.size() + aur.size() + flatpak.size() + python.size());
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
