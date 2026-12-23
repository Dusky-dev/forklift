// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArrayView>
#include <QString>
#include <QStringList>
#include <QStringView>

/// Build recipes (PKGBUILD files) that projects carry. Text handling only: nothing is run here.
namespace recipe {

/// What a recipe says it makes and needs, as `makepkg --printsrcinfo` prints it.
struct Outline {
    QStringList names;    ///< of the packages it makes
    QString version;      ///< "[epoch:]pkgver-pkgrel"
    QStringList claims;   ///< the names, and what the packages provide or replace, without versions
    QStringList depends;  ///< everything needed to build and to install, with versions
    bool fits = false;    ///< it is made for this kind of computer

    bool operator==(const Outline&) const = default;
};

[[nodiscard]] Outline parse(QStringView srcinfo);

/// The recipes in what `git ls-tree -r -z --name-only` printed, as paths, those nearest to the
/// top first and at most `MAX_RECIPES`. Paths that could not be shown on one line are left out.
[[nodiscard]] QStringList find(QByteArrayView tree);
inline constexpr qsizetype MAX_RECIPES = 12;

/// Whether the text is of a recipe that builds the newest source code, not a release: its
/// package is called "something-git".
[[nodiscard]] bool buildsNewest(QStringView pkgbuild);

}  // namespace recipe
