// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "appimagesource.hpp"

#include <QImage>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QUrl>

#include <optional>

class QNetworkReply;

/// The pictures of projects on GitHub, GitLab.com and Codeberg, for what was installed from
/// one and has no icon of its own. GitHub has pictures of owners only. Each is fetched once
/// and kept in the cache folder.
class ProjectPictures : public QObject {
    Q_OBJECT

 public:
    explicit ProjectPictures(QString folder, QObject* parent = nullptr);

    /// The picture of `source`, or an empty string. Fetches it when it is not there yet.
    QString fileOf(const appimage::Source& source);

    /// Where to ask first: for the picture itself on GitHub, for the project elsewhere.
    static QUrl question(const appimage::Source& source);
    /// The address of the picture in the answer about a project: its own, or its owner's.
    static QUrl pictureIn(const QByteArray& answer, appimage::Forge forge);
    /// Reads a downloaded picture. Nothing for one that is not a bitmap, or far too large.
    static std::optional<QImage> decode(const QByteArray& data);

 signals:
    /// A picture that fileOf() did not have is there now.
    void arrived();

 private:
    QNetworkReply* get(const QUrl& url, qint64 limit);
    void fetchPicture(const QUrl& url, const QString& file);
    [[nodiscard]] QString path(const appimage::Source& source) const;

    QString m_folder;
    QSet<QString> m_asked;  ///< files looked for since the start, found or not
    QNetworkAccessManager m_network;
};
