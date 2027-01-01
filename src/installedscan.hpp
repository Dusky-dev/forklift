// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "filescan.hpp"

#include <QByteArray>
#include <QFutureWatcher>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <atomic>

/// An installed app in which the malware scan recognised something.
struct InstalledFinding {
    Q_GADGET
    QML_VALUE_TYPE(installedFinding)
    Q_PROPERTY(QString kind MEMBER kind FINAL)
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString file MEMBER file FINAL)
    Q_PROPERTY(QStringList hits MEMBER hits FINAL)
    Q_PROPERTY(QString sha256 MEMBER sha256 FINAL)

 public:
    QString kind;  ///< "package", "appimage" or "program"
    QString id;    ///< of the package its name, else the file
    QString name;
    QString file;
    QStringList hits;
    QString sha256;
    qint64 changed = 0;  ///< the file, in seconds since the epoch

    bool operator==(const InstalledFinding&) const = default;

    /// The file is there, and still the one that was scanned.
    [[nodiscard]] bool holds() const;
};

/// Scans the apps that are installed and did not come from the repositories again, as new
/// malware is often only recognised days after somebody installed it. Nothing is removed.
class InstalledScan : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// It is done by itself once a week.
    Q_PROPERTY(bool automatic READ automatic WRITE setAutomatic NOTIFY changed FINAL)
    Q_PROPERTY(bool running READ running NOTIFY changed FINAL)
    /// Without what the user wants to hear no more of.
    Q_PROPERTY(QList<InstalledFinding> findings READ findings NOTIFY changed FINAL)
    /// When the last one ended, in seconds since the epoch; 0 for never.
    Q_PROPERTY(qint64 last READ last NOTIFY changed FINAL)
    /// Why the last one that was asked for came to nothing.
    Q_PROPERTY(QString problem READ problem NOTIFY changed FINAL)

 public:
    /// What to look through.
    struct Wanted {
        QSet<QString> packages;
        struct App {
            QString kind;
            QString name;
            QString file;
        };
        QList<App> apps;

        [[nodiscard]] bool isEmpty() const { return packages.isEmpty() && apps.isEmpty(); }
    };

    explicit InstalledScan(QObject* parent = nullptr);
    ~InstalledScan() override;

    bool automatic() const { return m_automatic; }
    void setAutomatic(bool automatic);
    bool running() const { return m_watcher.isRunning(); }
    QList<InstalledFinding> findings() const;
    qint64 last() const { return m_last; }
    QString problem() const { return m_problem; }
    /// It has been a week.
    bool isDue() const;

    void start(const Wanted& wanted);
    Q_INVOKABLE void stop();
    /// It is a false alarm, or the user knows about it. Holds for this very file.
    Q_INVOKABLE void ignore(const InstalledFinding& finding);
    /// Takes off what was removed or replaced since.
    void prune();

    static QByteArray save(const QList<InstalledFinding>& findings);
    static QList<InstalledFinding> load(const QByteArray& saved);

 signals:
    void changed();

 private:
    struct Result {
        bool scanned = false;
        QList<InstalledFinding> findings;
        QString note;
    };
    [[nodiscard]] static Result scan(const Wanted& wanted, const std::function<bool()>& stopped);

    QFutureWatcher<Result> m_watcher;
    std::atomic<bool> m_stopping = false;
    QList<InstalledFinding> m_findings;
    QStringList m_ignored;  ///< "checksum hit"
    QString m_problem;
    qint64 m_last    = 0;
    bool m_automatic = true;
};
