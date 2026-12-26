// SPDX-License-Identifier: GPL-3.0-or-later
#include "screenshots.hpp"
#include "catalog.hpp"

#include <AppStreamQt/component.h>
#include <AppStreamQt/component-box.h>
#include <AppStreamQt/launchable.h>
#include <AppStreamQt/metadata.h>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QtConcurrentRun>

#include <utility>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MAX_INDEX_BYTES  = 128 * 1024 * 1024;
constexpr qint64 MAX_README_BYTES = 1024 * 1024;
constexpr int REFRESH_DAYS        = 7;
const auto INDEX_URL              = u"https://dl.flathub.org/repo/appstream/x86_64/appstream.xml.gz"_s;

QString withoutDesktop(QString id) {
    if (id.endsWith(".desktop"_L1)) {
        id.chop(8);
    }
    return id.toLower();
}

/// Letters and digits only: "Krita" and "krita" are one name, "VS Code" and "vscode" too.
QString key(const QString& name) {
    QString out;
    for (const auto c : name) {
        if (c.isLetterOrNumber()) {
            out += c.toLower();
        }
    }
    return out;
}

/// "hydra-launcher-bin" is the package of "hydra-launcher".
QString baseName(QString package) {
    static const QRegularExpression suffix(u"-(bin|git|appimage|stable|release|nightly|beta|desktop)$"_s);
    for (qsizetype before = 0; before != package.size();) {
        before = package.size();
        package.remove(suffix);
    }
    return package;
}

/// "org.videolan.VLC" is an id that names one app; "vlc" could be anything.
bool isFullId(const QString& id) {
    return id.count(u'.') >= 2;
}

bool isPicture(const QUrl& url, const appimage::Source& source) {
    if (!url.isValid() || url.scheme() != "https"_L1) {
        return false;
    }
    const auto host = url.host();
    const auto path = url.path();
    switch (source.forge) {
    case appimage::Forge::GitHub:
        // uploads of an issue or a release description have no extension
        return host == "raw.githubusercontent.com"_L1 || host == "user-images.githubusercontent.com"_L1
            || (host == "github.com"_L1 && (path.startsWith("/user-attachments/assets/"_L1) || path.contains("/raw/"_L1) || path.contains("/assets/"_L1)));
    case appimage::Forge::Codeberg: return host == "codeberg.org"_L1;
    case appimage::Forge::GitLab: break;
    }
    return host == "gitlab.com"_L1;
}

/// Badges, logos and the like, told by the address and the text that stands for them.
bool isDecoration(const QString& url, const QString& alt) {
    static const QRegularExpression words(
        u"badge|shields\\.io|logo|wordmark|made.with|(?<![a-z])icon|banner|sponsor|donat|ko-?fi|patreon|liberapay|paypal|flathub|"
        u"get-?it-?on|download-?on|star-?history|contrib|avatar|workflows/|\\.svg($|\\?)"_s,
        QRegularExpression::CaseInsensitiveOption);
    return url.contains(words) || alt.contains(words);
}

/// Where a relative address of the README points to.
QUrl rawBase(const appimage::Source& source) {
    switch (source.forge) {
    case appimage::Forge::GitHub: return QUrl(u"https://raw.githubusercontent.com/%1/HEAD/"_s.arg(source.slug()));
    case appimage::Forge::Codeberg: return QUrl(u"https://codeberg.org/api/v1/repos/%1/raw/"_s.arg(source.slug()));
    case appimage::Forge::GitLab: break;
    }
    return QUrl(u"https://gitlab.com/%1/-/raw/HEAD/"_s.arg(source.slug()));
}

/// The address the picture is loaded from. A link to the page that shows a file in a
/// repository becomes one to the file.
QUrl pictureUrl(const QString& written, const appimage::Source& source) {
    auto url = QUrl(written.trimmed());
    if (url.isRelative()) {
        // "/docs/a.png" is in the repository, not at the root of the host
        auto path = url.toString();
        while (path.startsWith(u'/')) {
            path.remove(0, 1);
        }
        return rawBase(source).resolved(QUrl(path));
    }
    static const QRegularExpression view(u"^/([^/]+/[^/]+)/(?:-/)?(?:blob|src/branch)/(.+)$"_s);
    if (const auto match = view.match(url.path()); match.hasMatch()) {
        if (source.forge == appimage::Forge::GitHub && url.host() == "github.com"_L1) {
            return QUrl(u"https://raw.githubusercontent.com/%1/%2"_s.arg(match.captured(1), match.captured(2)));
        }
        if (source.forge == appimage::Forge::GitLab && url.host() == "gitlab.com"_L1) {
            return QUrl(u"https://gitlab.com/%1/-/raw/%2"_s.arg(match.captured(1), match.captured(2)));
        }
        if (source.forge == appimage::Forge::Codeberg && url.host() == "codeberg.org"_L1) {
            return QUrl(u"https://codeberg.org/%1/raw/branch/%2"_s.arg(match.captured(1), match.captured(2)));
        }
    }
    return url;
}

}  // namespace

namespace screenshots {

QString page(const QString& url) {
    QUrl parsed(url.trimmed());
    if (parsed.host().isEmpty()) {
        return {};
    }
    auto host = parsed.host().toLower();
    if (host.startsWith("www."_L1)) {
        host.remove(0, 4);
    }
    auto path = parsed.path().toLower();
    while (path.endsWith(u'/')) {
        path.chop(1);
    }
    if (path.endsWith(".git"_L1)) {
        path.chop(4);
    }
    return host + path;
}

Index::Index(QList<Entry> entries) : m_entries(std::move(entries)) {
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        const auto& entry = m_entries[i];
        for (const auto& id : QStringList{entry.id} + entry.desktopIds) {
            m_ids.tryEmplace(id, i);
        }
        m_names.insert(key(entry.name), i);
    }
}

QStringList Index::find(const Query& query) const {
    const auto appId = withoutDesktop(query.appId);
    if (isFullId(appId)) {
        if (const auto found = m_ids.constFind(appId); found != m_ids.cend()) {
            return m_entries[*found].urls;
        }
    }
    // Otherwise the name has to agree, and one more thing: many apps are called "Notes".
    const auto home = page(query.url);
    QStringList names{key(query.title), key(baseName(query.package))};
    names.removeDuplicates();
    for (const auto& name : std::as_const(names)) {
        if (name.isEmpty()) {
            continue;
        }
        for (const auto i : m_names.values(name)) {
            const auto& entry = m_entries[i];
            const auto ids    = QStringList{entry.id} + entry.desktopIds;
            const bool sameId = !appId.isEmpty() && std::ranges::any_of(ids, [&appId](const QString& id) {
                return id == appId || id.section(u'.', -1) == appId;
            });
            if (sameId || (!home.isEmpty() && entry.pages.contains(home))) {
                return entry.urls;
            }
        }
    }
    return {};
}

Index readIndex(const QString& file) {
    AppStream::Metadata metadata;
    metadata.setFormatStyle(AppStream::Metadata::FormatStyleCatalog);
    if (metadata.parseFile(file, AppStream::Metadata::FormatKindXml) != AppStream::Metadata::MetadataErrorNoError) {
        qWarning("Flathub's list of apps: %s", qPrintable(metadata.lastError()));
        return {};
    }
    QList<Entry> entries;
    const auto components = metadata.components();
    for (const auto& component : components.toList()) {
        if (component.kind() != AppStream::Component::KindDesktopApp) {
            continue;
        }
        Entry entry{.id = withoutDesktop(component.id()), .name = component.name(), .desktopIds = {}, .pages = {},
            .urls = catalog::screenshotUrls(component)};
        if (entry.urls.isEmpty()) {
            continue;
        }
        for (const auto& id : component.launchable(AppStream::Launchable::KindDesktopId).entries()) {
            entry.desktopIds << withoutDesktop(id);
        }
        for (const auto kind : {AppStream::Component::UrlKindHomepage, AppStream::Component::UrlKindVcsBrowser}) {
            if (const auto address = page(component.url(kind).toString()); !address.isEmpty()) {
                entry.pages << address;
            }
        }
        entries << entry;
    }
    return Index(std::move(entries));
}

QStringList readmeImages(const QString& markdown, const appimage::Source& source) {
    // ![alt](address "title") and <img src="address" alt="…" width="…">, in the order they come
    static const QRegularExpression image(
        u"!\\[(?<alt>[^\\]]*)\\]\\(\\s*<?(?<md>[^)\\s>]+)|<img\\b(?<tag>[^>]*)>"_s, QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression attribute(u"\\b(src|alt|width|height)\\s*=\\s*(?:\"([^\"]*)\"|'([^']*)'|([^\\s>]+))"_s,
        QRegularExpression::CaseInsensitiveOption);
    // pictures that are only shown in code are no pictures
    static const QRegularExpression code(u"```.*?```|<!--.*?-->"_s, QRegularExpression::DotMatchesEverythingOption);
    auto text = markdown;
    text.remove(code);
    // those under such a heading are of who pays for or helps with the project
    static const QRegularExpression thanks(u"^#{1,6}[^\\n]*(sponsor|backers|donat|contributors|thanks|star history)[^\\n]*\\n.*?(?=^#{1,6}\\s|\\z)"_s,
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption | QRegularExpression::DotMatchesEverythingOption);
    text.remove(thanks);

    QStringList urls;
    for (auto matches = image.globalMatch(text); matches.hasNext() && urls.size() < MAX_SHOTS;) {
        const auto match = matches.next();
        auto address     = match.captured(u"md"_s);
        auto alt         = match.captured(u"alt"_s);
        bool small       = false;
        if (address.isEmpty()) {
            const auto tag = match.captured(u"tag"_s);
            for (auto attributes = attribute.globalMatch(tag); attributes.hasNext();) {
                const auto found = attributes.next();
                const auto name  = found.captured(1).toLower();
                const auto value = found.captured(2) + found.captured(3) + found.captured(4);
                if (name == "src"_L1) {
                    address = value;
                } else if (name == "alt"_L1) {
                    alt = value;
                } else {
                    bool number    = false;
                    const auto size = value.toInt(&number);
                    small           = small || (number && size < 200);
                }
            }
        }
        if (address.isEmpty() || small || isDecoration(address, alt)) {
            continue;
        }
        const auto url = pictureUrl(address, source);
        if (isPicture(url, source) && !urls.contains(url.toString())) {
            urls << url.toString();
        }
    }
    return urls;
}

QList<QUrl> readmeUrls(const appimage::Source& source) {
    QList<QUrl> urls;
    for (const auto& name : {u"README.md"_s, u"readme.md"_s, u"Readme.md"_s}) {
        urls << rawBase(source).resolved(QUrl(name));
    }
    return urls;
}

Finder::Finder(QString folder, QObject* parent) : QObject(parent), m_folder(std::move(folder)) { }

Finder::Found Finder::find(const Query& query, bool readme) {
    if (m_state == State::Unread) {
        loadIndex();
    }
    if (m_state == State::Ready) {
        auto found = m_flathub.constFind(query.package);
        if (found == m_flathub.cend()) {
            found = m_flathub.insert(query.package, m_index.find(query));
        }
        if (!found->isEmpty()) {
            return {.urls = *found, .fromFlathub = true};
        }
    }
    // the README only when Flathub has had its say
    if (!readme || m_state == State::Reading) {
        return {};
    }
    const auto source = appimage::parseSource(query.url);
    // "owner/repo" alone is no web page
    if (!source || !query.url.startsWith("http"_L1)) {
        return {};
    }
    const auto project = source->page().toLower();
    if (!m_askedReadmes.contains(project)) {
        m_askedReadmes.insert(project);
        readReadme(*source, readmeUrls(*source));
    }
    return {.urls = m_readmes.value(project), .fromFlathub = false};
}

void Finder::loadIndex() {
    const auto file = m_folder + u"/flathub.xml.gz"_s;
    const QFileInfo info(file);
    if (info.isFile() && info.lastModified().daysTo(QDateTime::currentDateTime()) < REFRESH_DAYS) {
        parseIndex();
        return;
    }
    m_state     = State::Reading;
    auto* reply = get(QUrl(INDEX_URL), MAX_INDEX_BYTES);
    connect(reply, &QNetworkReply::finished, this, [this, reply, file] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError && QDir().mkpath(m_folder)) {
            QSaveFile out(file);
            if (out.open(QIODevice::WriteOnly)) {
                out.write(reply->readAll());
                out.commit();
            }
        }
        // an old list is better than none
        if (QFileInfo::exists(file)) {
            parseIndex();
        } else {
            m_state = State::Failed;
            emit arrived();
        }
    });
}

void Finder::parseIndex() {
    m_state      = State::Reading;
    auto* parsed = new QFutureWatcher<Index>(this);
    connect(parsed, &QFutureWatcher<Index>::finished, this, [this, parsed] {
        parsed->deleteLater();
        m_index = parsed->result();
        m_state = m_index.isEmpty() ? State::Failed : State::Ready;
        emit arrived();
    });
    parsed->setFuture(QtConcurrent::run(readIndex, m_folder + u"/flathub.xml.gz"_s));
}

void Finder::readReadme(const appimage::Source& source, QList<QUrl> urls) {
    if (urls.isEmpty()) {
        return;
    }
    auto* reply = get(urls.takeFirst(), MAX_README_BYTES);
    connect(reply, &QNetworkReply::finished, this, [this, reply, source, urls] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::ContentNotFoundError) {
            readReadme(source, urls);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            return;
        }
        const auto images = readmeImages(QString::fromUtf8(reply->readAll()), source);
        if (!images.isEmpty()) {
            m_readmes.insert(source.page().toLower(), images);
            emit arrived();
        }
    });
}

QNetworkReply* Finder::get(const QUrl& url, qint64 limit) {
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, u"forklift/" PI_VERSION ""_s);
    request.setTransferTimeout(60000);
    auto* reply = m_network.get(request);
    connect(reply, &QNetworkReply::readyRead, reply, [reply, limit] {
        if (reply->bytesAvailable() > limit) {
            reply->abort();
        }
    });
    return reply;
}

}  // namespace screenshots
