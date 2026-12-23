// SPDX-License-Identifier: GPL-3.0-or-later
#include "appimagesource.hpp"
#include "appimagedesktop.hpp"
#include "binaries.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QVersionNumber>

#include <algorithm>
#include <array>

using namespace Qt::StringLiterals;

namespace {

using appimage::Forge;

struct ForgeInfo {
    Forge forge;
    QLatin1StringView name;
    QLatin1StringView prefix;  ///< of a stored source
    QLatin1StringView host;
};

constexpr std::array FORGES{
    ForgeInfo{Forge::GitHub, "GitHub"_L1, "github:"_L1, "github.com"_L1},
    ForgeInfo{Forge::Codeberg, "Codeberg"_L1, "codeberg:"_L1, "codeberg.org"_L1},
    ForgeInfo{Forge::GitLab, "GitLab"_L1, "gitlab:"_L1, "gitlab.com"_L1},
};

const ForgeInfo& info(Forge forge) {
    return *std::ranges::find(FORGES, forge, &ForgeInfo::forge);
}

bool validOwner(Forge forge, const QString& owner) {
    static const QRegularExpression github(u"^[A-Za-z0-9][A-Za-z0-9-]{0,38}$"_s);
    static const QRegularExpression codeberg(u"^[A-Za-z0-9_][A-Za-z0-9._-]{0,39}$"_s);
    static const QRegularExpression gitlab(u"^[A-Za-z0-9_][A-Za-z0-9._-]{0,254}(?:/[A-Za-z0-9_][A-Za-z0-9._-]{0,254}){0,19}$"_s);
    const auto& pattern = forge == Forge::GitHub ? github : forge == Forge::Codeberg ? codeberg : gitlab;
    return pattern.match(owner).hasMatch();
}

bool validRepo(const QString& repo) {
    static const QRegularExpression pattern(u"^[A-Za-z0-9._-]{1,100}$"_s);
    return pattern.match(repo).hasMatch() && repo != "."_L1 && repo != ".."_L1;
}

/// The file of a built Arch package; not one with nothing but the debug symbols of another.
bool isPackage(const QString& fileName) {
    static const QRegularExpression pattern(u"^[A-Za-z0-9@_+][A-Za-z0-9@._+-]*-(?:any|x86_64(?:_v[2-4])?)\\.pkg\\.tar(?:\\.(?:zst|xz|gz|bz2|lz4))?$"_s);
    static const QRegularExpression debug(u"-debug-[^-]+-[^-]+-[^-]+$"_s);
    return pattern.match(fileName).hasMatch() && !debug.match(fileName).hasMatch();
}

/// Built for a processor this system does not have.
bool foreign(const QString& fileName) {
    static const QRegularExpression other(
        u"aarch64|arm64|armhf|armel|armv[5-8]|i[3-6]86|ia32|riscv|ppc64|s390x|loongarch|mips"
        // "arm" and "x86" as words of their own: not "charm", not "x86_64"
        "|(?<![a-z])arm(?![a-z])|x86(?![_-]?64)"_s,
        QRegularExpression::CaseInsensitiveOption);
    return other.match(fileName).hasMatch();
}

bool valid(const appimage::Source& source) {
    return validOwner(source.forge, source.owner) && validRepo(source.repo);
}

/// True for the address of a release file on the forge itself, not one it only links to.
bool located(Forge forge, const QUrl& url) {
    return url.isValid() && url.scheme() == "https"_L1 && url.host() == info(forge).host && url.port() == -1 && url.userInfo().isEmpty()
        // GitLab keeps them in several places: uploads, build results, its package registry
        && (forge == Forge::GitLab || url.path().contains("/releases/download/"_L1));
}

/// The number a release name starts with: 2.0 for "v2.0-beta1", nothing for "nightly".
QVersionNumber leadingVersion(QStringView name);

QStringView withoutV(QStringView name) {
    return name.startsWith(u'v', Qt::CaseInsensitive) ? name.mid(1) : name;
}

QVersionNumber leadingVersion(QStringView name) {
    return QVersionNumber::fromString(withoutV(name)).normalized();
}

}  // namespace

namespace appimage {

QString forgeName(Forge forge) {
    return info(forge).name;
}

bool hasPreReleases(Forge forge) {
    return forge != Forge::GitLab;
}

QString Source::page() const {
    return info(forge).host + u'/' + slug();
}

std::optional<Source> parseSource(const QString& link) {
    auto text = link.trimmed();
    static const QRegularExpression bare(u"^[A-Za-z0-9-]+/[A-Za-z0-9._-]+$"_s);
    if (bare.match(text).hasMatch()) {
        text.prepend(u"https://github.com/"_s);
    } else if (!text.contains(u"://"_s)) {
        text.prepend(u"https://"_s);
    }
    const QUrl url(text, QUrl::StrictMode);
    const auto host   = url.host().toLower();
    const auto* forge = std::ranges::find_if(FORGES, [&host](const ForgeInfo& known) { return host == known.host || host == "www."_L1 + known.host; });
    if (!url.isValid() || (url.scheme() != "https"_L1 && url.scheme() != "http"_L1) || forge == FORGES.end() || url.port() != -1
        || !url.userInfo().isEmpty()) {
        return std::nullopt;
    }
    auto parts = url.path().split(u'/', Qt::SkipEmptyParts);
    // A project on GitLab can lie any number of groups deep; its own pages start with "-".
    // Elsewhere the first two parts are the project.
    QStringList below;
    const auto length = forge->forge == Forge::GitLab ? parts.indexOf("-"_L1) : 2;
    if (length >= 0 && length < parts.size()) {
        below = parts.mid(length);
        parts = parts.first(length);
    }
    if (parts.size() < 2) {
        return std::nullopt;
    }
    Source source{.forge = forge->forge, .owner = {}, .repo = parts.takeLast(), .file = {}};
    source.owner = parts.join(u'/');
    if (source.repo.endsWith(".git"_L1)) {
        source.repo.chop(4);
    }
    if (!valid(source)) {
        return std::nullopt;
    }
    // releases/download/<tag>/<file>, on GitLab -/releases/<tag>/downloads/<path of the file>
    if (forge->forge == Forge::GitLab) {
        if (below.size() >= 5 && below.at(1) == "releases"_L1 && below.at(3) == "downloads"_L1) {
            source.file = below.last();
        }
    } else if (below.size() == 4 && below.at(0) == "releases"_L1 && below.at(1) == "download"_L1) {
        source.file = below.at(3);
    }
    return source;
}

QString sourceValue(const Source& source) {
    return info(source.forge).prefix + source.slug();
}

std::optional<Source> sourceFromValue(const QString& value) {
    const auto* forge = std::ranges::find_if(FORGES, [&value](const ForgeInfo& known) { return value.startsWith(known.prefix); });
    if (forge == FORGES.end()) {
        return std::nullopt;
    }
    const auto slug  = value.mid(forge->prefix.size());
    const auto slash = slug.lastIndexOf(u'/');
    Source source{.forge = forge->forge, .owner = slug.left(std::max<qsizetype>(slash, 0)), .repo = slug.mid(slash + 1), .file = {}};
    return valid(source) ? std::optional{std::move(source)} : std::nullopt;
}

std::optional<std::strong_ordering> compareReleases(QStringView installed, QStringView offered) {
    const auto version = [](QStringView name) -> std::optional<QVersionNumber> {
        name = withoutV(name);
        qsizetype end   = 0;
        const auto read = QVersionNumber::fromString(name, &end);
        // "1.2-rc1" and "nightly" are more than a version: nothing to order them by
        return read.isNull() || end != name.size() ? std::nullopt : std::optional{read.normalized()};
    };
    const auto have = version(installed);
    const auto get  = version(offered);
    return have && get ? std::optional{QVersionNumber::compare(*have, *get) <=> 0} : std::nullopt;
}

bool sameRelease(QStringView one, QStringView other) {
    if (const auto order = compareReleases(one, other)) {
        return std::is_eq(*order);
    }
    return !one.isEmpty() && withoutV(one) == withoutV(other);
}

bool olderRelease(QStringView one, QStringView other) {
    const auto first  = leadingVersion(one);
    const auto second = leadingVersion(other);
    return !first.isNull() && !second.isNull() && first < second;
}

QUrl releaseUrl(const Source& source, bool preReleases) {
    switch (source.forge) {
    case Forge::GitHub:
        return QUrl(u"https://api.github.com/repos/%1/releases"_s.arg(source.slug()) + (preReleases ? "?per_page=10"_L1 : "/latest"_L1));
    case Forge::Codeberg:
        return QUrl(u"https://codeberg.org/api/v1/repos/%1/releases"_s.arg(source.slug()) + (preReleases ? "?limit=10"_L1 : "/latest"_L1));
    case Forge::GitLab: break;
    }
    // the whole path is one part of the address there
    return QUrl(u"https://gitlab.com/api/v4/projects/%1/releases?per_page=10"_s.arg(source.slug().replace(u'/', "%2F"_L1)));
}

QUrl releasesPage(const Source& source) {
    return QUrl(u"https://"_s + source.page() + (source.forge == Forge::GitLab ? "/-/releases"_L1 : "/releases"_L1));
}

std::optional<Release> parseRelease(const QByteArray& answer, Forge forge) {
    const auto document = QJsonDocument::fromJson(answer);
    auto object         = document.object();
    if (document.isArray()) {
        const auto list  = document.array();
        const auto found = std::ranges::find_if(list, [](const QJsonValue& entry) {
            return entry.isObject() && !entry["draft"_L1].toBool() && !entry["upcoming_release"_L1].toBool();
        });
        object           = found == list.end() ? QJsonObject() : found->toObject();
    }
    Release release{.tag = object.value("tag_name"_L1).toString().simplified().left(64), .assets = {}, .packages = {}};
    const bool gitlab = forge == Forge::GitLab;
    const auto listed = gitlab ? object.value("assets"_L1)["links"_L1] : object.value("assets"_L1);
    if (release.tag.isEmpty() || !listed.isArray()) {
        return std::nullopt;
    }
    const auto assets = listed.toArray();
    for (const auto& value : assets) {
        const auto entry = value.toObject();
        Asset asset{
            .id     = entry.value("id"_L1).toInteger(),
            .name   = entry.value("name"_L1).toString(),
            .url    = QUrl(entry.value(gitlab ? "url"_L1 : "browser_download_url"_L1).toString(), QUrl::StrictMode),
            .size   = entry.value("size"_L1).toInteger(),
            .sha256 = {},
        };
        // on GitLab the name is whatever the project typed; the address has the one of the file
        if (gitlab && !asset.name.endsWith(".appimage"_L1, Qt::CaseInsensitive) && !isPackage(asset.name)) {
            asset.name = asset.url.fileName();
        }
        const bool package = isPackage(asset.name);
        const bool recipe  = asset.name == "PKGBUILD"_L1;
        const bool bundle  = asset.name.endsWith(".appimage"_L1, Qt::CaseInsensitive);
        const bool program = !package && !recipe && !bundle && binaries::isProgram(asset.name);
        const bool named   = (package || recipe || bundle || program) && asset.name == safeName(asset.name);
        const bool sized = gitlab ? asset.size == 0 : asset.size > 0;  // GitLab lists none
        if (asset.id <= 0 || !named || !located(forge, asset.url) || !sized || asset.size > MAX_DOWNLOAD_BYTES || foreign(asset.name)) {
            continue;
        }
        // GitHub lists a checksum for newer uploads. One that is there has to be usable:
        // a file is not taken without the check it should have had.
        if (const auto digest = entry.value("digest"_L1).toString(); !digest.isEmpty()) {
            static const QRegularExpression sha256(u"^sha256:([0-9a-fA-F]{64})$"_s);
            const auto match = sha256.match(digest);
            if (!match.hasMatch()) {
                continue;
            }
            asset.sha256 = QByteArray::fromHex(match.captured(1).toLatin1());
        }
        if (recipe) {
            release.recipe = asset;
        } else {
            (package ? release.packages : program ? release.programs : release.assets) << asset;
        }
    }
    return release;
}

QString variant(const QString& fileName) {
    auto name = fileName.toLower();
    // The processor is part of the kind, numbers and all: "x86_64" is not "x86_64-v3".
    // Its digits become capital letters, which a lower-cased name has none of.
    static const QRegularExpression processor(u"x86[_-]64(?:[_-]v[2-4])?|amd64|x64"_s);
    for (auto it = processor.globalMatch(name); it.hasNext();) {
        const auto match = it.next();
        for (auto i = match.capturedStart(); i < match.capturedEnd(); ++i) {
            if (name.at(i).isDigit()) {
                name[i] = QChar(u'A' + name.at(i).digitValue());
            }
        }
    }
    // A version is a number that stands alone, "1.2.3" or "v7", with the count of a
    // pre-release if it has one: "1.2.3rc1", "2.0-beta.1". Digits inside a word stay:
    // "qt5" and "qt6" are different builds, and so is a "-beta" that is not counted.
    // Possessive, so that no shorter number is tried when what follows does not fit.
    static const QRegularExpression version(
        u"(?<![a-z0-9A-Z])v?\\d++(?:[._]\\d++)*+(?:[-._]?(?:rc|beta|alpha|pre)[._]?\\d++)?+(?![a-zA-Z0-9])"_s);
    return name.replace(version, u"#"_s);
}

qsizetype choose(const QList<Asset>& assets, const QString& variant, bool guessed) {
    qsizetype found = -1;
    int matches     = 0;
    for (qsizetype i = 0; i < assets.size(); ++i) {
        if (appimage::variant(assets.at(i).name) == variant) {
            found = i;
            ++matches;
        }
    }
    if (matches == 1) {
        return found;
    }
    // only a file whose kind was never known, or only guessed, may be continued by whatever is there
    return (variant.isEmpty() || guessed) && assets.size() == 1 ? 0 : -1;
}

namespace {

const Asset* newer(const QList<Asset>& files, const QString& tag, const Tracking& tracked) {
    if (!tracked.skip.isEmpty() && tracked.skip == tag) {
        return nullptr;
    }
    QList<qsizetype> candidates;
    QList<Asset> assets;
    const auto pattern = QRegularExpression::fromWildcard(tracked.filter, Qt::CaseInsensitive, QRegularExpression::NonPathWildcardConversion);
    for (qsizetype i = 0; i < files.size(); ++i) {
        if (tracked.filter.isEmpty() || pattern.match(files.at(i).name).hasMatch()) {
            candidates << i;
            assets << files.at(i);
        }
    }
    // A file this app never downloaded has the kind another program's records suggest. The
    // only file the user's filter leaves is the one that is meant, whatever its kind.
    const auto file = !tracked.filter.isEmpty() && assets.size() == 1 ? 0 : choose(assets, tracked.variant, tracked.asset == 0);
    if (file < 0) {
        return nullptr;
    }
    const auto& asset = files.at(candidates.at(file));
    // Versions say which is newer: a file uploaded again, or an older release that became
    // the latest, is no update. A release without one ("nightly") goes by the upload, and
    // by its name when another program downloaded the file and the upload is not known.
    if (const auto order = compareReleases(tracked.release, tag)) {
        return std::is_lt(*order) ? &asset : nullptr;
    }
    // "2.1-beta1" is not followed by "2.0", which is what is left without pre-releases
    if (olderRelease(tag, tracked.release)) {
        return nullptr;
    }
    const bool newer = asset.id != tracked.asset && (tracked.asset != 0 || !sameRelease(tracked.release, tag));
    return newer ? &asset : nullptr;
}

}  // namespace

const Asset* newerAsset(const Release& release, const Tracking& tracked) {
    return newer(release.assets, release.tag, tracked);
}

const Asset* newerPackage(const Release& release, const Tracking& tracked) {
    return newer(release.packages, release.tag, tracked);
}

const Asset* newerProgram(const Release& release, const Tracking& tracked) {
    // an AppImage kept as a program, under whatever name, is continued by the next AppImage
    const bool bundle = tracked.variant.endsWith(".appimage"_L1);
    return newer(bundle ? release.assets : release.programs, release.tag, tracked);
}

}  // namespace appimage
