// SPDX-License-Identifier: GPL-3.0-or-later
#include "releasechecker.hpp"

#include <QDateTime>
#include <QNetworkDiskCache>
#include <QNetworkReply>
#include <QSettings>
#include <QStandardPaths>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MAX_RELEASE_BYTES = 8 * 1024 * 1024;  ///< the description of a release
constexpr qint64 CHECK_INTERVAL    = 6 * 60 * 60;      ///< seconds between two looks for newer releases

}  // namespace

QString ReleaseChecker::Question::key() const {
    const auto value = appimage::sourceValue(source);
    return preReleases ? value + "#pre"_L1 : value;
}

ReleaseChecker::ReleaseChecker(const QString& folder, const QString& lastCheckKey, QObject* parent)
  : QObject(parent), m_lastCheckKey(lastCheckKey) {
    auto* cache = new QNetworkDiskCache(&m_network);
    cache->setCacheDirectory(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u'/' + folder);
    cache->setMaximumCacheSize(32 * 1024 * 1024);
    m_network.setCache(cache);
}

QNetworkReply* ReleaseChecker::ask(const Question& question, QNetworkRequest::CacheLoadControl load) {
    QNetworkRequest request(appimage::releaseUrl(question.source, question.preReleases));
    request.setHeader(QNetworkRequest::UserAgentHeader, u"cachyos-pi/" PI_VERSION ""_s);
    request.setTransferTimeout(20000);
    if (question.source.forge == appimage::Forge::GitHub) {
        request.setRawHeader("Accept", "application/vnd.github+json");
        request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    }
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, load);
    auto* reply = m_network.get(request);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > MAX_RELEASE_BYTES) {
            reply->abort();
        }
    });
    return reply;
}

std::expected<appimage::Release, QString> ReleaseChecker::read(QNetworkReply* reply, const Question& question) {
    const auto& source = question.source;
    const auto forge   = appimage::forgeName(source.forge);
    if (reply->error() != QNetworkReply::NoError) {
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 404) {
            return std::unexpected(tr("There is no public project %1 on %2, or it has not published a release.").arg(source.slug(), forge));
        }
        if (status == 403 || status == 429) {
            return std::unexpected(tr("%1 answers only a limited number of questions in a given time, and that limit is reached. Try again later.").arg(forge));
        }
        return std::unexpected(tr("%1 could not be reached.").arg(forge));
    }
    // an answer from the cache arrives in one piece, past the check while it comes in
    if (reply->bytesAvailable() <= MAX_RELEASE_BYTES) {
        if (auto release = appimage::parseRelease(reply->readAll(), source.forge)) {
            return m_releases.insert(question.key(), *std::move(release)).value();
        }
    }
    return std::unexpected(tr("%1 gave no usable answer about the releases of %2.").arg(forge, source.slug()));
}

void ReleaseChecker::check(const QList<Question>& questions, bool now) {
    if (checking() || questions.isEmpty()) {
        return;
    }
    QHash<QString, Question> distinct;
    for (const auto& question : questions) {
        distinct.insert(question.key(), question);
    }
    // Between two real looks the last answers are read back from disk.
    const auto last  = QSettings().value(m_lastCheckKey).toDateTime();
    const auto age   = last.secsTo(QDateTime::currentDateTimeUtc());
    const bool fresh = now || !last.isValid() || age < 0 || age > CHECK_INTERVAL;
    if (!fresh && std::ranges::all_of(distinct.keys(), [this](const QString& key) { return m_releases.contains(key); })) {
        return;  // nothing the last answers do not tell already
    }
    m_error.clear();
    for (const auto& question : std::as_const(distinct)) {
        auto* reply = ask(question, fresh ? QNetworkRequest::PreferNetwork : QNetworkRequest::AlwaysCache);
        ++m_running;
        connect(reply, &QNetworkReply::finished, this, [this, reply, question, fresh, now] {
            reply->deleteLater();
            if (const auto release = read(reply, question); !release && fresh) {
                m_error = release.error();
            }
            if (--m_running > 0) {
                return;
            }
            if (fresh) {
                // also after a failure: a project that is gone is not asked about on every start
                QSettings().setValue(m_lastCheckKey, QDateTime::currentDateTimeUtc());
            }
            emit finished(now, m_error);
            emit checkingChanged();
        });
    }
    emit checkingChanged();
}

const appimage::Release* ReleaseChecker::release(const Question& question) const {
    const auto found = m_releases.constFind(question.key());
    return found == m_releases.cend() ? nullptr : &*found;
}
