// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

/// What sort of thing a package without an icon of its own is, told from its name and its
/// description. Only used to pick a drawing, so a wrong guess does no harm.
namespace packagekind {

enum class Kind { Unknown,
    CommandLine,
    Driver,
    Font,
    Library,
    Plugin };

Kind of(const QString& name, const QString& description);

/// `name` without the version at its end: "python312" is "python", "gtk4" is "gtk". Empty when
/// there is none, or when what is left is too short to mean anything.
QString withoutVersion(const QString& name);

}  // namespace packagekind
