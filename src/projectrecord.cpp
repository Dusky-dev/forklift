// SPDX-License-Identifier: GPL-3.0-or-later
#include "projectrecord.hpp"
#include "files.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>

using namespace Qt::StringLiterals;
using gitprojects::Record;

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(GitClient)
};

QString recordFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/cachyos-pi"_s;
}

QString recordPath() {
    return recordFolder() + u"/git-projects.json"_s;
}

}  // namespace

namespace projectrecord {

std::optional<Record> read() {
    if (!QFileInfo::exists(recordPath())) {
        return Record();
    }
    const auto text = readCapped(recordPath(), gitprojects::MAX_RECORD_BYTES, pi::file_utils::Links::Follow);
    return text ? gitprojects::parse(*text) : std::nullopt;
}

QString damaged() {
    return Text::tr("The list of projects in %1 is damaged. Repair or delete the file to go on.").arg(recordPath());
}

std::expected<void, QString> change(const std::function<void(Record&)>& change) {
    QDir().mkpath(recordFolder());
    QLockFile lock(recordFolder() + u"/.git-projects.lock"_s);
    if (!lock.tryLock(2000)) {
        return std::unexpected(Text::tr("The list of projects could not be saved."));
    }
    auto record = read();
    if (!record) {
        return std::unexpected(damaged());
    }
    change(*record);
    const auto text = gitprojects::serialize(*record);
    QSaveFile file(recordPath());
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
        return std::unexpected(Text::tr("The list of projects could not be saved."));
    }
    return {};
}

}  // namespace projectrecord
