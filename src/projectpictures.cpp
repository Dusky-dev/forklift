// SPDX-License-Identifier: GPL-3.0-or-later
#include "projectpictures.hpp"

#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSaveFile>

#include <utility>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MAX_ANSWER_BYTES  = 1024 * 1024;
constexpr qint64 MAX_PICTURE_BYTES = 4 * 1024 * 1024;
constexpr int MAX_SOURCE_EXTENT    = 4096;
constexpr int KEPT_EXTENT          = 256;
constexpr int REFRESH_DAYS         = 30;

}  // namespace

ProjectPictures::ProjectPictures(QString folder, QObject* parent) : QObject(parent), m_folder(std::move(folder)) { }

QString ProjectPictures::path(const appimage::Source& source) const {
    // a slug has slashes on GitLab, and no forge tells upper from lower case
    return m_folder + u'/' + QString::fromLatin1(source.page().toLower().toUtf8().toPercentEncoding()) + u".png"_s;
}

QString ProjectPictures::fileOf(const appimage::Source& source) {
    const auto file = path(source);
    const QFileInfo info(file);
    const bool there = info.isFile();
    if (there && info.lastModified().daysTo(QDateTime::currentDateTime()) < REFRESH_DAYS) {
        return file;
    }
    if (!m_asked.contains(file)) {
        m_asked.insert(file);
        if (source.forge == appimage::Forge::GitHub) {
            fetchPicture(question(source), file);
        } else {
            auto* reply = get(question(source), MAX_ANSWER_BYTES);
            connect(reply, &QNetworkReply::finished, this, [this, reply, file, forge = source.forge] {
                reply->deleteLater();
                if (reply->error() == QNetworkReply::NoError) {
                    if (const auto url = pictureIn(reply->readAll(), forge); url.isValid()) {
                        fetchPicture(url, file);
                    }
                }
            });
        }
    }
    return there ? file : QString();
}

QUrl ProjectPictures::question(const appimage::Source& source) {
    switch (source.forge) {
    case appimage::Forge::GitHub:
        // not the API, whose few questions an hour are needed for the releases
        return QUrl(u"https://github.com/%1.png?size=%2"_s.arg(source.owner).arg(KEPT_EXTENT));
    case appimage::Forge::Codeberg:
        return QUrl(u"https://codeberg.org/api/v1/repos/"_s + source.slug());
    case appimage::Forge::GitLab: break;
    }
    return QUrl(u"https://gitlab.com/api/v4/projects/"_s + source.slug().replace(u'/', "%2F"_L1));
}

QUrl ProjectPictures::pictureIn(const QByteArray& answer, appimage::Forge forge) {
    const auto project = QJsonDocument::fromJson(answer).object();
    const auto owner   = project.value(forge == appimage::Forge::GitLab ? "namespace"_L1 : "owner"_L1).toObject();
    for (const auto& object : {project, owner}) {
        const auto text = object.value("avatar_url"_L1).toString();
        if (text.isEmpty()) {
            continue;
        }
        // GitLab names a group's by its path alone
        const auto base = forge == appimage::Forge::GitLab ? u"https://gitlab.com/"_s : u"https://codeberg.org/"_s;
        if (const auto url = QUrl(base).resolved(QUrl(text)); url.isValid() && url.scheme() == "https"_L1) {
            return url;
        }
    }
    return {};
}

std::optional<QImage> ProjectPictures::decode(const QByteArray& data) {
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setDecideFormatFromContent(true);
    static const QList<QByteArray> BITMAPS{"png", "jpeg", "gif", "webp"};
    const auto size = reader.size();
    if (!BITMAPS.contains(reader.format()) || !size.isValid() || size.width() > MAX_SOURCE_EXTENT || size.height() > MAX_SOURCE_EXTENT) {
        return std::nullopt;
    }
    auto image = reader.read();
    if (image.isNull()) {
        return std::nullopt;
    }
    if (image.width() > KEPT_EXTENT || image.height() > KEPT_EXTENT) {
        image = image.scaled(KEPT_EXTENT, KEPT_EXTENT, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    return image;
}

QNetworkReply* ProjectPictures::get(const QUrl& url, qint64 limit) {
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, u"forklift/" PI_VERSION ""_s);
    request.setTransferTimeout(20000);
    auto* reply = m_network.get(request);
    connect(reply, &QNetworkReply::readyRead, reply, [reply, limit] {
        if (reply->bytesAvailable() > limit) {
            reply->abort();
        }
    });
    return reply;
}

void ProjectPictures::fetchPicture(const QUrl& url, const QString& file) {
    auto* reply = get(url, MAX_PICTURE_BYTES);
    connect(reply, &QNetworkReply::finished, this, [this, reply, file] {
        reply->deleteLater();
        const auto image = reply->error() == QNetworkReply::NoError ? decode(reply->readAll()) : std::nullopt;
        if (!image || !QDir().mkpath(m_folder)) {
            return;
        }
        QSaveFile out(file);
        if (out.open(QIODevice::WriteOnly) && image->save(&out, "PNG") && out.commit()) {
            emit arrived();
        }
    });
}
