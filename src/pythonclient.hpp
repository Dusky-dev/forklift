// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pythonpackages.hpp"

#include <QFutureWatcher>
#include <QList>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

/// The Python packages that pacman did not install. Only looks, and starts nothing.
class PythonClient : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged FINAL)
    /// Goes up with every change of the list.
    Q_PROPERTY(int revision READ revision NOTIFY changed FINAL)
    Q_PROPERTY(int count READ count NOTIFY changed FINAL)

 public:
    explicit PythonClient(QObject* parent = nullptr);
    ~PythonClient() override;

    bool loading() const { return m_scanning.isRunning(); }
    int revision() const { return m_revision; }
    int count() const { return static_cast<int>(m_packages.size()); }

    /// The packages of one kind: "" for all of them, "apps", "libraries", "leftover", "stranded"
    /// or "hiding"; of those, the ones with `query` in their name, summary or commands.
    Q_INVOKABLE QList<PythonPackage> list(const QString& kind, const QString& query) const;
    Q_INVOKABLE int countOf(const QString& kind) const;
    /// What those take up together.
    Q_INVOKABLE qint64 sizeOf(const QString& kind) const;
    /// `name` is empty if there is none.
    Q_INVOKABLE PythonPackage package(const QString& key) const;

    /// Reads everything again in the background.
    Q_INVOKABLE void refresh();
    void clear();

 signals:
    void loadingChanged();
    void changed();

 private:
    void setPackages(const QList<PythonPackage>& packages);

    QFutureWatcher<QList<PythonPackage>> m_scanning;
    QList<PythonPackage> m_packages;
    int m_revision = 0;
    bool m_again   = false;  ///< asked for while it was running
    bool m_dropped = false;  ///< turned off while it was running
};
