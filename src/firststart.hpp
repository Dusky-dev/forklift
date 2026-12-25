// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class QSettings;
class QString;

/// Whether the walkthrough of the settings is still to be shown.
namespace firststart {

/// Only to someone who has not used the app before: there are no settings, and `cacheDirectory`,
/// which every start fills, does not exist. Remembered until `finish`, so that quitting in the
/// middle of the walkthrough brings it back. Call it before anything writes to the cache.
[[nodiscard]] bool pending(QSettings& settings, const QString& cacheDirectory);

/// The walkthrough was finished or skipped.
void finish(QSettings& settings);

}  // namespace firststart
