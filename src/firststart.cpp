// SPDX-License-Identifier: GPL-3.0-or-later
#include "firststart.hpp"

#include <QFileInfo>
#include <QSettings>

using namespace Qt::StringLiterals;

bool firststart::pending(QSettings& settings, const QString& cacheDirectory) {
    const auto key = u"walkthrough/pending"_s;
    if (settings.allKeys().isEmpty()) {
        // written either way: the cache can be emptied later
        settings.setValue(key, !QFileInfo::exists(cacheDirectory));
    }
    return settings.value(key, false).toBool();
}

void firststart::finish(QSettings& settings) {
    // not removed, because settings without any key are those of a new user
    settings.setValue(u"walkthrough/pending"_s, false);
}
