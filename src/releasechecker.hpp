// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "appimagesource.hpp"

#include <QHash>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QObject>
#include <QString>

#include <expected>

class QNetworkReply;

/// Asks GitHub, Codeberg and GitLab about the newest releases of projects and keeps what
/// they say. The answers are also kept on disk, so that asking again for one that did not
/// change is cheap, and so that they are there before the first look of a new run.
class ReleaseChecker : public QObject {
    Q_OBJECT

 public:
    struct Question {
        appimage::Source source;
        bool preReleases = false;  ///< the newest release is another one when these count

        /// What the answer is kept under.
        QString key() const;
    };

    /// `folder` is where the answers are kept, below the cache folder of this app.
    /// `lastCheckKey` is the setting with the time of the last look.
    ReleaseChecker(const QString& folder, const QString& lastCheckKey, QObject* parent = nullptr);

    /// Asks one question. The caller owns the reply and gives it to read() when it has finished.
    QNetworkReply* ask(const Question& question, QNetworkRequest::CacheLoadControl load = QNetworkRequest::PreferNetwork);
    /// The release a finished question came to, which is kept, or why there is none.
    std::expected<appimage::Release, QString> read(QNetworkReply* reply, const Question& question);

    /// Asks all `questions`. Without `now`, the answers on disk will do when they are not
    /// older than some hours. Ends in finished() unless there was nothing to ask.
    void check(const QList<Question>& questions, bool now);
    bool checking() const { return m_running > 0; }

    /// The newest release as last heard of; null when it is not known.
    const appimage::Release* release(const Question& question) const;

 signals:
    void checkingChanged();
    /// `error` is why one of the questions failed; empty when none did, or when only the
    /// answers on disk were read.
    void finished(bool now, const QString& error);

 private:
    QNetworkAccessManager m_network;
    QHash<QString, appimage::Release> m_releases;  ///< by Question::key()
    QString m_lastCheckKey;
    QString m_error;
    int m_running = 0;  ///< questions of check() that are on their way
};
