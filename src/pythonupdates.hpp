// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pythonchanges.hpp"

#include <QObject>

/// Asks pip, pipx and uv for newer versions, and git servers for newer commits. The tools
/// know the package index the user set up, and which versions work here.
class PythonUpdates : public QObject {
    Q_OBJECT

 public:
    using QObject::QObject;

    bool running() const { return m_open > 0; }
    /// Starts a check of `packages`. Ignored while one is running.
    void check(const QList<PythonPackage>& packages);
    /// What the last check found.
    const python::Latest& latest() const { return m_latest; }
    /// Who could not answer in the last check: "pip", "pipx", "uv" or "git".
    QStringList failed() const { return m_failed; }
    void clear();

 signals:
    void finished();

 private:
    using Parse = QHash<QString, QString> (*)(const QByteArray&);
    /// Runs a command for `keys`, which hold the key of a package by the name `parse` gives it.
    void ask(const QString& tool, const python::Run& run, const QHash<QString, QString>& keys, Parse parse);
    void askGit(const PythonPackage& package);
    void answered(const QString& tool, bool good);

    python::Latest m_found;
    python::Latest m_latest;
    QStringList m_failing;
    QStringList m_failed;
    int m_open    = 0;
    int m_round   = 0;
};
