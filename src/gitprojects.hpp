// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringView>

#include <optional>

/// The projects whose releases the user follows without installing anything from them, and
/// the text they are kept as. Nothing is read, written or fetched here.
namespace gitprojects {

/// No record larger than this is read.
inline constexpr qint64 MAX_RECORD_BYTES = 1024 * 1024;

struct Project {
    QString source;            ///< as appimage::sourceValue() writes it
    bool preReleases = false;  ///< pre-releases are news too
    QString seen;              ///< the last release the user knows about; empty when there was none

    bool operator==(const Project&) const = default;
};

/// Reads the record. Entries that name no project, or one that was named before, are left
/// out. Nothing when the text is no record at all, which is then better not written over.
std::optional<QList<Project>> parse(const QByteArray& text);
QByteArray serialize(const QList<Project>& projects);

/// Whether two sources name one project; none of the forges tells upper from lower case.
bool sameProject(QStringView one, QStringView other);

/// Whether `offered` is news to someone who knows `seen`. A release that is older by its
/// version is not, and neither is the same one under another spelling. A project that uses
/// one name for all its releases ("nightly") never has news.
bool isNews(QStringView seen, QStringView offered);

}  // namespace gitprojects
