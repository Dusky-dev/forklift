// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "appimagesource.hpp"

#include <QColor>
#include <QHash>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <functional>

class QNetworkReply;

/// What a project wrote about one of its releases.
struct ReleaseNote {
    Q_GADGET
    QML_VALUE_TYPE(releaseNote)
    Q_PROPERTY(QString tag MEMBER tag FINAL)
    Q_PROPERTY(QString date MEMBER date FINAL)
    Q_PROPERTY(QString text MEMBER text FINAL)

 public:
    QString tag;
    QString date;  ///< the day, "2026-12-25"; empty when none is listed
    QString text;  ///< as the project wrote it, Markdown
    bool preRelease = false;

    bool operator==(const ReleaseNote&) const = default;
};

/// The notes that were asked for last.
struct ShownNotes {
    Q_GADGET
    QML_VALUE_TYPE(shownNotes)
    Q_PROPERTY(QString page MEMBER page FINAL)
    Q_PROPERTY(QString address MEMBER address FINAL)
    Q_PROPERTY(QList<ReleaseNote> releases MEMBER releases FINAL)
    Q_PROPERTY(bool loading MEMBER loading FINAL)
    Q_PROPERTY(bool more MEMBER more FINAL)
    Q_PROPERTY(QString error MEMBER error FINAL)

 public:
    QString page;     ///< "github.com/owner/repo"
    QString address;  ///< of the page with the releases, for the browser
    QList<ReleaseNote> releases;  ///< the newest first
    bool loading = false;
    bool more    = false;  ///< there may be older ones than these that are not installed either
    QString error;         ///< why they could not be fetched; empty when they could

    bool operator==(const ShownNotes&) const = default;
};

/// The descriptions of projects and the notes of their releases.
///
/// For what is installed from a project a copy is kept on disk, so that it is there without
/// asking again. It is asked anew when a check finds another newest release. For a project
/// that is only looked at or followed, the answers last as long as the app runs.
class ProjectNotes : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    /// The description of each project that is known, by "github.com/owner/repo".
    Q_PROPERTY(QVariantMap descriptions READ descriptions NOTIFY descriptionsChanged FINAL)
    Q_PROPERTY(ShownNotes shown READ shown NOTIFY shownChanged FINAL)

 public:
    /// Something installed from a project.
    struct Installed {
        QString page;  ///< "github.com/owner/repo"
        QString tag;   ///< the newest release as far as known; empty when releases do not matter
    };

    /// The releases of one answer.
    static constexpr int LISTED = 30;

    explicit ProjectNotes(QString folder, QObject* parent = nullptr);

    QVariantMap descriptions() const { return m_descriptions; }
    ShownNotes shown() const { return m_shown; }

    /// Keeps a copy for each of `installed`, and fetches what it lacks.
    void keep(const QList<Installed>& installed);
    /// Fetches the description of a project that is not installed, without keeping it.
    Q_INVOKABLE void look(const QString& page);
    /// Puts the notes of the releases after `installed` up to `newest` into `shown`. With
    /// an empty `installed`, those of `newest` alone. `keep` says that it is installed.
    Q_INVOKABLE void show(const QString& page, const QString& installed, const QString& newest, bool keep);
    /// Notes as rich text for a Text of QML. Nothing in it makes the app load anything.
    Q_INVOKABLE static QString html(const QString& markdown, const QColor& link);

    static QUrl projectUrl(const appimage::Source& source);
    static QUrl releasesUrl(const appimage::Source& source);
    static QString parseDescription(const QByteArray& answer);
    /// The releases of an answer, the newest first. Nothing when it is no list of them.
    static std::optional<QList<ReleaseNote>> parseNotes(const QByteArray& answer, appimage::Forge forge);
    /// Those of `releases` that show() is about.
    static QList<ReleaseNote> newerThan(const QList<ReleaseNote>& releases, const QString& installed, const QString& newest);

 signals:
    void descriptionsChanged();
    void shownChanged();

 private:
    struct Entry {
        bool described = false;  ///< the description was asked for and answered
        QString description;
        QString tag;  ///< the newest release when `releases` was fetched
        QList<ReleaseNote> releases{};
        bool listed = false;  ///< `releases` is an answer
        bool kept   = false;
    };

    Entry& entry(const appimage::Source& source);
    void save(const appimage::Source& source, const Entry& entry) const;
    QString path(const appimage::Source& source) const;
    void describe(const appimage::Source& source);
    void list(const appimage::Source& source, const QString& tag);
    void get(const appimage::Source& source, const QUrl& url, std::function<void(QNetworkReply*)> done);
    void fill();

    QNetworkAccessManager m_network;
    QString m_folder;
    QHash<QString, Entry> m_entries;  ///< by page in lower case
    QSet<QString> m_asking;           ///< addresses a question is on its way to
    QSet<QString> m_tried;            ///< what keep() has asked, so that a failure is not asked again and again
    QVariantMap m_descriptions;
    ShownNotes m_shown;
    QString m_installed;  ///< of what `shown` is about
    QString m_newest;
};
