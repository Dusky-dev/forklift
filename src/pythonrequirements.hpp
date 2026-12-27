// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

/// A line of a file like requirements.txt, and what the environment has of it.
struct PythonListed {
    Q_GADGET
    QML_VALUE_TYPE(pythonListed)
    Q_PROPERTY(QString id MEMBER id FINAL)
    Q_PROPERTY(QString name MEMBER name FINAL)
    Q_PROPERTY(QString wanted MEMBER wanted FINAL)
    Q_PROPERTY(QString file MEMBER file FINAL)
    Q_PROPERTY(QString version MEMBER version FINAL)
    Q_PROPERTY(bool fits MEMBER fits FINAL)

 public:
    QString id;       ///< normalized name
    QString name;     ///< as it is written there
    QString wanted;   ///< the versions it takes, such as ">=2,<3"; empty for any
    QString file;     ///< below the folder of the project, such as "requirements.txt"
    QString version;  ///< the installed one; empty when it is missing
    bool limitOnly = false;  ///< from a constraints file, which asks for a version but not for the package
    bool fits      = true;   ///< it is there, in a version that is asked for

    bool operator==(const PythonListed&) const = default;
};

namespace python {

/// What `files` in the folder `project` ask for, and the files these name with -r and -c.
/// Leaves out what is not meant for this computer or for Python `version`, links and folders.
/// Only reads files; `version` and `fits` of the entries are not filled in.
QList<PythonListed> requirementsIn(const QString& project, const QStringList& files, const QString& version);

}  // namespace python
