// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

#include <optional>

/// How Python packages name each other, their versions and what they depend on:
/// PEP 503, 440 and 508. Text only, nothing is run or looked up.
namespace python {

/// "Foo.Bar_baz" and "foo-bar-baz" are the same package.
QString normalized(const QString& name);

/// Whether `version` is allowed by `specifier`, such as ">=1.2,<2". Pre-releases count like any
/// other version, as this is about what is installed already. Empty when either is not understood.
std::optional<bool> satisfies(const QString& version, const QString& specifier);

/// Whether `version` is newer than everything `specifier` allows, and not only another one.
bool isAbove(const QString& version, const QString& specifier);

/// What the conditions of a dependency are compared with: "python_version" and so on.
using Environment = QHash<QString, QString>;

/// That of CPython `version` ("3.14.2", or only "3.14") on this machine.
Environment environment(const QString& version);

/// One dependency of a package.
struct Requirement {
    QString name;        ///< as it was written
    QString key;         ///< normalized
    QStringList extras;  ///< optional parts of that package that are wanted, normalized
    QString specifier;   ///< the versions that will do; empty for any
    QString marker;      ///< when it is a dependency at all; empty for always
};

/// Reads the value of a Requires-Dist line. Empty when it is not understood.
std::optional<Requirement> parseRequirement(const QString& line);

/// Whether `marker` holds when the optional part `extra` is wanted, or none if that is empty.
/// One that is not understood holds: a dependency too many is safer than one too few.
bool applies(const QString& marker, const Environment& environment, const QString& extra = {});

}  // namespace python
