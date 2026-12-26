// SPDX-License-Identifier: GPL-3.0-or-later
#include "projectnotes.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSaveFile>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MAX_ANSWER_BYTES  = 8 * 1024 * 1024;
constexpr int MAX_NOTE_LENGTH      = 20000;
constexpr int MAX_DESCRIPTION      = 500;

std::optional<appimage::Source> sourceOf(const QString& page) {
    return page.isEmpty() ? std::nullopt : appimage::parseSource(u"https://"_s + page);
}

}  // namespace

ProjectNotes::ProjectNotes(QString folder, QObject* parent) : QObject(parent), m_folder(std::move(folder)) { }

QUrl ProjectNotes::projectUrl(const appimage::Source& source) {
    switch (source.forge) {
    case appimage::Forge::GitHub:
        return QUrl(u"https://api.github.com/repos/"_s + source.slug());
    case appimage::Forge::Codeberg:
        return QUrl(u"https://codeberg.org/api/v1/repos/"_s + source.slug());
    case appimage::Forge::GitLab: break;
    }
    return QUrl(u"https://gitlab.com/api/v4/projects/"_s + source.slug().replace(u'/', "%2F"_L1));
}

QUrl ProjectNotes::releasesUrl(const appimage::Source& source) {
    const auto base = projectUrl(source).toString(QUrl::FullyEncoded);
    return QUrl(base + u"/releases?%1=%2"_s.arg(source.forge == appimage::Forge::Codeberg ? u"limit"_s : u"per_page"_s).arg(LISTED), QUrl::StrictMode);
}

QString ProjectNotes::parseDescription(const QByteArray& answer) {
    return QJsonDocument::fromJson(answer).object().value("description"_L1).toString().simplified().left(MAX_DESCRIPTION);
}

std::optional<QList<ReleaseNote>> ProjectNotes::parseNotes(const QByteArray& answer, appimage::Forge forge) {
    const auto document = QJsonDocument::fromJson(answer);
    if (!document.isArray()) {
        return std::nullopt;
    }
    const bool gitlab = forge == appimage::Forge::GitLab;
    QList<ReleaseNote> releases;
    const auto array = document.array();
    for (const auto& value : array) {
        const auto object = value.toObject();
        ReleaseNote note{
            .tag        = object.value("tag_name"_L1).toString().simplified().left(64),
            .date       = object.value(gitlab ? "released_at"_L1 : "published_at"_L1).toString().left(10),
            .text       = object.value(gitlab ? "description"_L1 : "body"_L1).toString().left(MAX_NOTE_LENGTH).trimmed(),
            .preRelease = object.value("prerelease"_L1).toBool(),
        };
        if (!note.tag.isEmpty() && !object.value("draft"_L1).toBool() && !object.value("upcoming_release"_L1).toBool()) {
            releases << std::move(note);
        }
    }
    return releases;
}

QList<ReleaseNote> ProjectNotes::newerThan(const QList<ReleaseNote>& releases, const QString& installed, const QString& newest) {
    // the list may have later ones than the one that is offered, pre-releases for instance
    auto first = std::ranges::find_if(releases, [&newest](const ReleaseNote& note) { return appimage::sameRelease(note.tag, newest); });
    // someone on a pre-release, or going to one, wants to read about those in between too
    const bool preReleases = (first != releases.end() && first->preRelease)
        || std::ranges::any_of(releases, [&installed](const ReleaseNote& note) { return note.preRelease && appimage::sameRelease(note.tag, installed); });
    if (first == releases.end()) {
        first = releases.begin();
    }
    QList<ReleaseNote> newer;
    bool found = false;
    for (auto it = first; it != releases.end(); ++it) {
        if (appimage::sameRelease(it->tag, installed)) {
            found = true;
            break;
        }
        // an update of an older line that came out later is not one of these
        if ((it->preRelease && !preReleases) || appimage::olderRelease(it->tag, installed)) {
            continue;
        }
        newer << *it;
    }
    // without the installed one among them, and no version to go by, only the newest is certain
    const bool ordered = !installed.isEmpty() && !newer.isEmpty() && appimage::olderRelease(installed, newer.constFirst().tag);
    if (!found && !ordered && newer.size() > 1) {
        newer.resize(1);
    }
    return newer;
}

QString ProjectNotes::html(const QString& markdown, const QColor& link) {
    QTextDocument document;
    document.setMarkdown(markdown, QTextDocument::MarkdownFeatures{QTextDocument::MarkdownNoHTML} | QTextDocument::MarkdownDialectGitHub);
    // A picture would be loaded from wherever the project says, so none stays. Links only
    // lead to the web and have the colour of the app.
    QList<std::pair<int, int>> pictures;
    QList<std::pair<std::pair<int, int>, QTextCharFormat>> links;
    for (auto block = document.begin(); block.isValid(); block = block.next()) {
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            auto format         = fragment.charFormat();
            const std::pair range{fragment.position(), fragment.length()};
            if (format.isImageFormat()) {
                pictures << range;
            } else if (format.isAnchor()) {
                if (format.anchorHref().startsWith("https://"_L1) || format.anchorHref().startsWith("http://"_L1)) {
                    format.setForeground(link);
                } else {
                    format.setAnchor(false);
                    format.setAnchorHref({});
                    format.setFontUnderline(false);
                    format.clearForeground();
                }
                links << std::pair{range, format};
            }
        }
    }
    for (const auto& [range, format] : std::as_const(links)) {
        QTextCursor cursor(&document);
        cursor.setPosition(range.first);
        cursor.setPosition(range.first + range.second, QTextCursor::KeepAnchor);
        cursor.setCharFormat(format);
    }
    // from the end, so that the places before stay where they are
    for (auto it = pictures.crbegin(); it != pictures.crend(); ++it) {
        QTextCursor cursor(&document);
        cursor.setPosition(it->first);
        cursor.setPosition(it->first + it->second, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
    }
    return document.toHtml();
}

QString ProjectNotes::path(const appimage::Source& source) const {
    return m_folder + u'/' + QString::fromLatin1(source.page().toLower().toUtf8().toPercentEncoding()) + u".json"_s;
}

ProjectNotes::Entry& ProjectNotes::entry(const appimage::Source& source) {
    const auto key = source.page().toLower();
    if (const auto known = m_entries.find(key); known != m_entries.end()) {
        return *known;
    }
    Entry entry;
    QFile file(path(source));
    if (file.open(QIODevice::ReadOnly) && file.size() <= MAX_ANSWER_BYTES) {
        const auto object = QJsonDocument::fromJson(file.readAll()).object();
        entry.kept        = !object.isEmpty();
        entry.described   = object.contains("description"_L1);
        entry.description = object.value("description"_L1).toString();
        entry.listed      = object.contains("releases"_L1);
        entry.tag         = object.value("tag"_L1).toString();
        const auto array  = object.value("releases"_L1).toArray();
        for (const auto& value : array) {
            const auto note = value.toObject();
            entry.releases << ReleaseNote{
                .tag        = note.value("tag"_L1).toString(),
                .date       = note.value("date"_L1).toString(),
                .text       = note.value("text"_L1).toString(),
                .preRelease = note.value("pre"_L1).toBool(),
            };
        }
    }
    if (entry.described && !entry.description.isEmpty()) {
        m_descriptions.insert(source.page(), entry.description);
        emit descriptionsChanged();
    }
    return *m_entries.insert(key, std::move(entry));
}

void ProjectNotes::save(const appimage::Source& source, const Entry& entry) const {
    if (!entry.kept || !QDir().mkpath(m_folder)) {
        return;
    }
    QJsonObject object;
    if (entry.described) {
        object.insert("description"_L1, entry.description);
    }
    if (entry.listed) {
        QJsonArray releases;
        for (const auto& note : entry.releases) {
            releases << QJsonObject{{"tag"_L1, note.tag}, {"date"_L1, note.date}, {"text"_L1, note.text}, {"pre"_L1, note.preRelease}};
        }
        object.insert("tag"_L1, entry.tag);
        object.insert("releases"_L1, releases);
    }
    QSaveFile file(path(source));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void ProjectNotes::get(const appimage::Source& source, const QUrl& url, std::function<void(QNetworkReply*)> done) {
    if (m_asking.contains(url.toString())) {
        return;
    }
    m_asking.insert(url.toString());
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, u"forklift/" PI_VERSION ""_s);
    request.setTransferTimeout(20000);
    if (source.forge == appimage::Forge::GitHub) {
        request.setRawHeader("Accept", "application/vnd.github+json");
        request.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    }
    auto* reply = m_network.get(request);
    connect(reply, &QNetworkReply::readyRead, reply, [reply] {
        if (reply->bytesAvailable() > MAX_ANSWER_BYTES) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, done = std::move(done)] {
        reply->deleteLater();
        m_asking.remove(url.toString());
        done(reply);
    });
}

void ProjectNotes::describe(const appimage::Source& source) {
    get(source, projectUrl(source), [this, source](QNetworkReply* reply) {
        if (reply->error() != QNetworkReply::NoError) {
            return;  // a description is only nice to have
        }
        auto& known       = entry(source);
        known.described   = true;
        known.description = parseDescription(reply->readAll());
        save(source, known);
        if (m_descriptions.value(source.page()).toString() != known.description) {
            m_descriptions.insert(source.page(), known.description);
            emit descriptionsChanged();
        }
    });
}

void ProjectNotes::list(const appimage::Source& source, const QString& tag) {
    get(source, releasesUrl(source), [this, source, tag](QNetworkReply* reply) {
        const auto answer = reply->error() == QNetworkReply::NoError ? parseNotes(reply->readAll(), source.forge) : std::nullopt;
        auto& known       = entry(source);
        if (answer) {
            known.releases = *answer;
            known.listed   = true;
            known.tag      = tag;
            save(source, known);
        }
        if (m_shown.page.compare(source.page(), Qt::CaseInsensitive) != 0) {
            return;
        }
        if (!answer) {
            const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto forge  = appimage::forgeName(source.forge);
            m_shown.error     = status == 403 || status == 429
                ? tr("%1 answers only a limited number of questions in a given time, and that limit is reached. Try again later.").arg(forge)
                : tr("%1 could not be reached.").arg(forge);
        }
        fill();
    });
}

void ProjectNotes::keep(const QList<Installed>& installed) {
    for (const auto& app : installed) {
        const auto source = sourceOf(app.page);
        if (!source) {
            continue;
        }
        auto& known = entry(*source);
        // one that was only looked at until now is installed now
        if (!std::exchange(known.kept, true)) {
            save(*source, known);
        }
        const bool stale    = !app.tag.isEmpty() && (!known.listed || known.tag != app.tag);
        const auto question = source->page().toLower() + u'\n' + app.tag;
        if ((!known.described || stale) && !m_tried.contains(question)) {
            m_tried.insert(question);
            // a new release is also when the description may have changed
            describe(*source);
            if (stale) {
                list(*source, app.tag);
            }
        }
    }
}

void ProjectNotes::look(const QString& page) {
    if (const auto source = sourceOf(page); source && !entry(*source).described) {
        describe(*source);
    }
}

void ProjectNotes::show(const QString& page, const QString& installed, const QString& newest, bool keep) {
    const auto source = sourceOf(page);
    if (!source) {
        return;
    }
    auto& known = entry(*source);
    known.kept  = known.kept || keep;
    m_installed = installed;
    m_newest    = newest;
    m_shown     = {.page = source->page(), .address = appimage::releasesPage(*source).toString(), .releases = {}, .error = {}};
    if (known.listed && known.tag == newest) {
        fill();
        return;
    }
    m_shown.loading = true;
    emit shownChanged();
    list(*source, newest);
}

void ProjectNotes::fill() {
    const auto source = sourceOf(m_shown.page);
    if (!source) {
        return;
    }
    const auto& known = entry(*source);
    m_shown.loading   = false;
    // after a failure, what was there before is better than nothing
    m_shown.releases = newerThan(known.releases, m_installed, m_newest);
    m_shown.more     = known.releases.size() >= LISTED && !m_shown.releases.isEmpty() && m_shown.releases.constLast().tag == known.releases.constLast().tag;
    emit shownChanged();
}
