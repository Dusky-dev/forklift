// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "filescan.hpp"

#include <QObject>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <functional>
#include <memory>

/// Runs filescan::scan() in the background for one file at a time.
class FileScanner : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the clients")
    Q_PROPERTY(bool running READ running NOTIFY changed FINAL)
    /// The scan ended and could look at the file.
    Q_PROPERTY(bool scanned READ scanned NOTIFY changed FINAL)
    Q_PROPERTY(QStringList hits READ hits NOTIFY changed FINAL)
    /// Why it was not scanned, or not all of it.
    Q_PROPERTY(QString note READ note NOTIFY changed FINAL)
    /// What was given to it, also when it was not scanned.
    Q_PROPERTY(QString file READ file NOTIFY changed FINAL)

 public:
    explicit FileScanner(QObject* parent = nullptr) : QObject(parent) { }
    ~FileScanner() override { reset(); }

    bool running() const { return m_stop != nullptr; }
    bool scanned() const { return m_report.scanned; }
    QStringList hits() const { return m_report.hits; }
    QString note() const { return m_report.note; }
    QString file() const { return m_file; }

    /// Scans `path` and then calls `done`, unless reset() comes first. Calls it at once when
    /// scanning is turned off.
    void start(const QString& path, const std::function<void()>& done = {});
    /// Stops the scan and forgets its result.
    void reset();

 signals:
    void changed();

 private:
    filescan::Report m_report;
    QString m_file;
    std::shared_ptr<std::atomic_bool> m_stop;  ///< of the scan that is running
};
