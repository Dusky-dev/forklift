// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "appimagesource.hpp"

#include <QHash>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>

class QNetworkReply;

/// Screenshots for apps that come without any: from Flathub's list of apps when it has the
/// same one, else from the README of the app's project.
namespace screenshots {

inline constexpr qsizetype MAX_SHOTS = 8;

/// One app of Flathub's catalog that has screenshots.
struct Entry {
    QString id;  ///< without ".desktop"
    QString name;
    QStringList desktopIds;  ///< without ".desktop"
    QStringList pages;       ///< homepage and source repository, as page() writes them
    QStringList urls;
};

/// What is known about the app that lacks screenshots.
struct Query {
    QString package;
    QString title;
    QString appId;  ///< of its AppStream entry or menu entry, may be empty
    QString url;    ///< its homepage
};

class Index {
 public:
    Index() = default;
    explicit Index(QList<Entry> entries);

    /// The screenshots of the entry that is clearly this app, or nothing.
    [[nodiscard]] QStringList find(const Query& query) const;
    [[nodiscard]] bool isEmpty() const { return m_entries.isEmpty(); }

 private:
    QList<Entry> m_entries;
    QHash<QString, qsizetype> m_ids;        ///< by id and desktop id
    QMultiHash<QString, qsizetype> m_names;  ///< by key() of the name
};

/// Reads a catalog file, compressed or not. Not for the GUI thread.
Index readIndex(const QString& file);

/// A web address in the form in which two of them are compared.
QString page(const QString& url);

/// The pictures of a README that may show the app: no badges, logos or vector drawings, and
/// only ones that the project's forge serves.
QStringList readmeImages(const QString& markdown, const appimage::Source& source);

/// Where the README of a project is, under one of its usual names.
QList<QUrl> readmeUrls(const appimage::Source& source);

/// Looks the screenshots up and remembers them until the app is closed. Flathub's list is
/// downloaded as a whole, so that Flathub does not learn which apps are looked at; it is
/// kept in the cache folder for a week.
class Finder : public QObject {
    Q_OBJECT

 public:
    explicit Finder(QString folder, QObject* parent = nullptr);

    struct Found {
        QStringList urls;
        bool fromFlathub = false;
    };

    /// What is there for `query`; starts looking when nothing was looked for yet. The README
    /// is only read with `readme`.
    Found find(const Query& query, bool readme);

 signals:
    /// Something that find() did not have is there now.
    void arrived();

 private:
    enum class State { Unread,
        Reading,
        Ready,
        Failed };

    void loadIndex();
    void parseIndex();
    void readReadme(const appimage::Source& source, QList<QUrl> urls);
    QNetworkReply* get(const QUrl& url, qint64 limit);

    QString m_folder;
    Index m_index;
    State m_state = State::Unread;
    QHash<QString, QStringList> m_flathub;  ///< by package
    QHash<QString, QStringList> m_readmes;  ///< by project page
    QSet<QString> m_askedReadmes;
    QNetworkAccessManager m_network;
};

}  // namespace screenshots
