// SPDX-License-Identifier: GPL-3.0-or-later
#include "strays.hpp"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

#include <sys/stat.h>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MAX_BYTES = 256 * 1024;

/// Whether `text` names the file `path`, and not just one whose name begins the same.
bool names(const QByteArray& text, const QByteArray& path) {
    const auto inName = [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-' || c == '.' || c == '/'; };
    for (auto at = text.indexOf(path); at >= 0; at = text.indexOf(path, at + 1)) {
        const auto end = at + path.size();
        // "/opt/usr/bin/tool" is another file, and the end of a sentence is not part of a name
        const bool starts = at == 0 || !inName(text.at(at - 1));
        const bool ends   = end == text.size() || !inName(text.at(end)) || (text.at(end) == '.' && (end + 1 == text.size() || !inName(text.at(end + 1))));
        if (starts && ends) {
            return true;
        }
    }
    return false;
}

}  // namespace

namespace strays {

QList<Place> places() {
    const auto home = QDir::homePath();
    return {
        {u"/etc/pacman.d/hooks"_s}, {u"/usr/share/libalpm/hooks"_s}, {u"/usr/share/libalpm/scripts"_s},
        {u"/etc/systemd"_s, true}, {u"/usr/lib/systemd/system"_s, true}, {u"/usr/lib/systemd/user"_s, true}, {u"/usr/local/lib/systemd"_s, true},
        {home + u"/.config/systemd/user"_s, true},
        {u"/etc/udev/rules.d"_s}, {u"/usr/lib/udev/rules.d"_s}, {u"/etc/cron.d"_s}, {u"/etc/cron.daily"_s}, {u"/etc/cron.hourly"_s}, {u"/etc/cron.weekly"_s},
        {u"/etc/dracut.conf.d"_s}, {u"/etc/mkinitcpio.d"_s}, {u"/etc/kernel/install.d"_s}, {u"/etc/profile.d"_s},
        {u"/etc/xdg/autostart"_s}, {home + u"/.config/autostart"_s},
        {u"/usr/share/applications"_s}, {u"/usr/local/share/applications"_s}, {home + u"/.local/share/applications"_s},
    };
}

Facts inspect(const QString& path, const QList<Place>& places, const QStringList& linkFolders) {
    Facts facts;
    const QFileInfo info(path);
    if (info.isSymLink()) {
        facts.target = info.symLinkTarget();
    } else if (struct stat raw{}; ::lstat(QFile::encodeName(path).constData(), &raw) == 0) {
        facts.rootRights = (raw.st_mode & S_ISUID) != 0 && raw.st_uid == 0;
    }
    const auto wanted = QFile::encodeName(path);
    for (const auto& place : places) {
        QDirIterator files(place.folder, QDir::Files | QDir::Hidden, place.deep ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
        while (files.hasNext()) {
            const auto file = files.nextFileInfo();
            // systemd enables a unit with a link to it: once is enough
            if (file.size() > MAX_BYTES || (file.isSymLink() && place.deep)) {
                continue;
            }
            QFile text(file.filePath());
            if (text.open(QIODevice::ReadOnly) && names(text.readAll(), wanted)) {
                facts.usedBy << file.filePath();
            }
        }
    }
    for (const auto& folder : linkFolders) {
        for (const auto& link : QDir(folder).entryInfoList(QDir::Files | QDir::System)) {
            if (link.isSymLink() && link.filePath() != path && link.symLinkTarget() == path) {
                facts.usedBy << link.filePath();
            }
        }
    }
    facts.usedBy.removeDuplicates();
    return facts;
}

}  // namespace strays
