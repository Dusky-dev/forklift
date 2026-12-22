// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "appimagesource.hpp"

#include <QCryptographicHash>
#include <QFile>
#include <QNetworkAccessManager>
#include <QObject>
#include <QString>

class QNetworkReply;

/// Downloads one file of a release at a time and compares it with what is listed for it.
/// Nothing is left behind unless it arrived whole and is the file that was listed.
class AssetDownload : public QObject {
    Q_OBJECT

 public:
    explicit AssetDownload(QObject* parent = nullptr);
    ~AssetDownload() override;

    /// Downloads `asset` to the new file `path`. `forge` is where it is from, for messages.
    /// Ends in finished() when it returns true; false when the file could not be created.
    bool start(const appimage::Asset& asset, appimage::Forge forge, const QString& path);
    void cancel();

    bool running() const { return m_reply != nullptr; }
    /// In percent; -1 when the size is not known.
    int progress() const { return m_progress; }

 signals:
    void progressChanged();
    /// `path` is the file; empty when there is none. `error` says why, unless it was cancelled.
    /// `sha256` is the checksum of what arrived, whether or not one was listed.
    void finished(const QString& path, const QByteArray& sha256, const QString& error);

 private:
    void onData();
    void onFinished();

    QNetworkAccessManager m_network;
    QNetworkReply* m_reply = nullptr;
    appimage::Asset m_asset;
    QString m_forge;
    QFile m_file;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    qint64 m_received = 0;
    qint64 m_total    = 0;  ///< how much there will be: as listed, else as announced; 0 when neither says
    int m_progress    = 0;
    bool m_broken     = false;  ///< more than that arrived, or it could not be written
    bool m_cancelled  = false;
};
