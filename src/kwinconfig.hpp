// SPDX-License-Identifier: GPL-3.0-or-later
//
// Adapted from QVKdeLook and QVZoomBar of qView-eog (https://github.com/Dusky-dev/qView-eog).
#pragma once

#include "decorationhost.hpp"

#include <QStringList>

class QPalette;

namespace kwinconfig {

[[nodiscard]] bool isPlasma();

/// The user's KDE config files of this name, the most important first. Plasma keeps what a
/// global theme sets in one of its own, and a setting equal to it is missing from ~/.config.
[[nodiscard]] QStringList files(const QString& name);

/// The window decoration in these kwinrc files, with KWin's defaults for what they leave out.
/// Only the buttons to minimise, maximise and close are kept.
[[nodiscard]] DecorationConfig decoration(const QStringList& kwinrc);

/// The colours KWin gives title bars, from these kdeglobals files or else the palette.
[[nodiscard]] DecorationColors colors(const QStringList& kdeglobals, const QPalette& fallback);

/// `text`, or black or white where it would be hard to read on `background`.
[[nodiscard]] QColor readable(const QColor& text, const QColor& background);

}  // namespace kwinconfig
