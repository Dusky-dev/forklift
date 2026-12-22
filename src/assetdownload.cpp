// SPDX-License-Identifier: GPL-3.0-or-later
#include "assetdownload.hpp"

#include <QFileInfo>
#include <QNetworkReply>
#include <QNetworkRequest>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

AssetDownload::AssetDownload(QObject* parent) : QObject(parent) {}

AssetDownload::~AssetDownload() {
    if (m_reply != nullptr) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_file.remove();
    }
}

bool AssetDownload::start(const appimage::Asset& asset, appimage::Forge forge, const QString& path) {
    m_file.setFileName(path);
    if (running() || !m_file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        return false;
    }
    m_file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    m_asset     = asset;
    m_forge     = appimage::forgeName(forge);
    m_received  = 0;
    m_total     = asset.size;
    m_broken    = false;
    m_cancelled = false;
    m_progress  = 0;
    m_hash.reset();

    QNetworkRequest request(asset.url);
    request.setHeader(QNetworkRequest::UserAgentHeader, u"cachyos-pi/" PI_VERSION ""_s);
    request.setTransferTimeout(20000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    m_reply = m_network.get(request);
    connect(m_reply, &QNetworkReply::readyRead, this, &AssetDownload::onData);
    connect(m_reply, &QNetworkReply::finished, this, &AssetDownload::onFinished);
    emit progressChanged();
    return true;
}

void AssetDownload::cancel() {
    if (m_reply != nullptr) {
        m_cancelled = true;
        m_reply->abort();
    }
}

void AssetDownload::onData() {
    const auto chunk = m_reply->readAll();
    m_received += chunk.size();
    if (m_total == 0) {
        m_total = m_reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    }
    const auto limit = m_asset.size > 0 ? m_asset.size : appimage::MAX_DOWNLOAD_BYTES;
    if (m_received > limit || m_file.write(chunk) != chunk.size()) {
        m_broken = true;
        m_reply->abort();  // ends in onFinished()
        return;
    }
    m_hash.addData(chunk);
    const auto percent = m_total > 0 ? static_cast<int>(std::min<qint64>(100, m_received * 100 / m_total)) : -1;
    if (percent != m_progress) {
        m_progress = percent;
        emit progressChanged();
    }
}

void AssetDownload::onFinished() {
    auto* reply = std::exchange(m_reply, nullptr);
    reply->deleteLater();
    const bool complete = reply->error() == QNetworkReply::NoError && !m_broken && m_file.flush();
    const auto sha256   = m_hash.result();
    m_file.close();
    QString error;
    if (m_cancelled) {
        // the user knows
    } else if (!complete) {
        error = tr("%1 could not be downloaded. Check the connection and the free space in %2.").arg(m_asset.name, QFileInfo(m_file).absolutePath());
    } else if ((m_total > 0 && m_received != m_total) || (!m_asset.sha256.isEmpty() && sha256 != m_asset.sha256)) {
        error = tr("The file that arrived is not the one %1 lists as %2, so it was not added.").arg(m_forge, m_asset.name);
    }
    if (m_cancelled || !error.isEmpty()) {
        m_file.remove();
        emit finished({}, {}, error);
        return;
    }
    emit finished(m_file.fileName(), sha256, {});
}
