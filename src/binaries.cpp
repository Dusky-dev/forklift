// SPDX-License-Identifier: GPL-3.0-or-later
#include "binaries.hpp"
#include "appimagedesktop.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTemporaryFile>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <optional>
#include <span>
#include <utility>

#include <archive.h>
#include <archive_entry.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MAX_UNPACKED_BYTES = 4LL * 1024 * 1024 * 1024;  ///< of all entries together
constexpr int MAX_ENTRIES           = 200'000;
constexpr qsizetype MAX_PROGRAMS    = 64;
constexpr std::size_t BLOCK         = 256 * 1024;
constexpr qint64 MAX_LAUNCHER_BYTES = 4096;

const QRegularExpression& archiveSuffix() {
    static const QRegularExpression pattern(u"\\.(?:tar(?:\\.(?:gz|xz|zst|bz2|lz4))?|tgz|txz|tzst|tbz2?|zip|gz|xz|zst|bz2)$"_s, QRegularExpression::CaseInsensitiveOption);
    return pattern;
}

enum class Kind { Other,
    Program,
    Script,
    Foreign };

/// Whether the file is a short script that only starts something installed elsewhere:
/// a wrapper around a program, or what pip writes for each command of a package. No
/// project's release is behind one.
bool isLauncher(const QFileInfo& info) {
    // a line that hands over to another program: exec (not only redirecting), flatpak, or a path
    static const QRegularExpression handOver(
        uR"(^[ \t]*(?:env[ \t]+)?(?:[A-Za-z_]\w*=(?:"[^"\n]*"|'[^'\n]*'|\S*)[ \t]+)*(?:exec[ \t]+(?![0-9]*[<>&])|flatpak[ \t]+run[ \t]|["']?(?:/|~/|\$\{?HOME\b\}?/)))"_s,
        QRegularExpression::MultilineOption);
    // pip: imports one thing from an installed package and exits with what it returns
    static const QRegularExpression entryPoint(uR"(^from[ \t]+[\w.]+[ \t]+import[ \t]+(\w+)[ \t]*$[\s\S]*\bsys\.exit\(\1(?:\.\w+)*\(\)\))"_s,
        QRegularExpression::MultilineOption);
    QFile file(info.filePath());
    if (info.size() > MAX_LAUNCHER_BYTES || !file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const auto contents = file.readAll();
    if (!contents.startsWith("#!")) {
        return false;
    }
    const auto text = QString::fromUtf8(contents);
    return handOver.match(text).hasMatch() || entryPoint.match(text).hasMatch();
}

/// What a file is, by how it starts.
Kind kindOf(std::span<const char> head) {
    const QByteArrayView bytes(head.data(), static_cast<qsizetype>(head.size()));
    if (bytes.startsWith("#!")) {
        return Kind::Script;
    }
    if (bytes.size() < 20 || !bytes.startsWith("\x7f" "ELF")) {
        return Kind::Other;
    }
    // 64 bit, little endian; an executable, position independent or not; x86-64
    const bool type = (bytes[16] == 2 || bytes[16] == 3) && bytes[17] == 0;
    const bool here = bytes[4] == 2 && bytes[5] == 1 && bytes[18] == 62 && bytes[19] == 0;
    return !type ? Kind::Other : here ? Kind::Program : Kind::Foreign;
}

bool isLibrary(const QString& name) {
    static const QRegularExpression pattern(u"\\.so(?:\\.[0-9.]+)?$"_s);
    return pattern.match(name).hasMatch();
}

/// Something a program may look for next to itself, rather than its manual.
bool isExtra(const QString& path) {
    static const QRegularExpression pattern(u"(?:^|/)(?:lib|lib64|libexec|plugins|runtime|share/(?!man/|doc/|licenses/|icons/|applications/|metainfo/|bash-completion/|zsh/|fish/|locale/))"_s);
    return isLibrary(path) || (!path.endsWith(u'/') && pattern.match(path).hasMatch());
}

struct Reader {
    void operator()(archive* reader) const { archive_read_free(reader); }
};

/// The folders that are there, one of each: one may be a link to another.
QStringList distinct(const QStringList& folders) {
    QStringList result;
    QStringList seen;
    for (const auto& folder : folders) {
        const auto real = QFileInfo(folder).canonicalFilePath();
        if (!real.isEmpty() && !seen.contains(real)) {
            seen << real;
            result << folder;
        }
    }
    return result;
}

void sortByName(QList<binaries::Found>& found) {
    std::ranges::stable_sort(found, [](const binaries::Found& a, const binaries::Found& b) {
        return a.path.section(u'/', -1).compare(b.path.section(u'/', -1), Qt::CaseInsensitive) < 0;
    });
}

}  // namespace

namespace binaries {

bool isProgram(const QString& fileName) {
    static const QRegularExpression other(
        u"darwin|macos|osx|apple|windows|(?<![a-z])(?:mac|win)(?:32|64)?(?![a-z])|mingw|msvc|freebsd|openbsd|netbsd|android|linux32|32bit|wasm"
        "|sums?$|checksum|(?<![a-z])(?:src|sources?|vendor|debug|dbg|symbols|licen[cs]e|readme|changelog|manifest|sbom|install|docs?|completions?)(?![a-z])"_s,
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression mark(u"linux|x86[_-]?64|amd64|(?<![a-z0-9])x64"_s, QRegularExpression::CaseInsensitiveOption);
    if (other.match(fileName).hasMatch()) {
        return false;
    }
    const bool marked = mark.match(fileName).hasMatch();
    if (archiveSuffix().match(fileName).hasMatch()) {
        return marked;  // else it is as likely the source code
    }
    // an ending says that it is something else: "tool-linux.sha256", but not "tool-1.2" or "tool.linux-amd64"
    static const QRegularExpression ending(u"\\.(?!linux|x86|amd64|x64)[A-Za-z][^.]*$"_s);
    static const QRegularExpression plain(u"^[a-z][a-z0-9_-]*$"_s);
    return !ending.match(fileName).hasMatch() && (marked || plain.match(fileName).hasMatch());
}

QString programName(const QString& fileName) {
    static const QRegularExpression rest(
        u"[-_.](?:v?\\d+\\.\\d|v\\d+(?![a-z0-9])|linux(?:64)?(?![a-z])|x86[_-]?64|amd64|x64|unknown|musl|gnu|static(?![a-z])).*$"_s,
        QRegularExpression::CaseInsensitiveOption);
    const auto whole = QString(fileName).remove(archiveSuffix());
    const auto name  = QString(whole).remove(rest);
    return appimage::safeName(name.isEmpty() ? whole : name);
}

Contents unpack(const QString& file, const QString& fileName, const QString& folder) {
    Contents contents;
    QList<Program> scripts;
    const auto add = [&](const QString& name, Kind kind, const auto& write) {
        auto& list = kind == Kind::Script ? scripts : contents.programs;
        if (name.isEmpty() || list.size() >= MAX_PROGRAMS || std::ranges::contains(list, name, &Program::name)) {
            return true;
        }
        // a name of our own, so that nothing in the archive decides where it ends up
        QFile out(u"%1/%2%3"_s.arg(folder, kind == Kind::Script ? u"script"_s : u"program"_s).arg(list.size()));
        if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly) || !write(out) || !out.flush()) {
            return false;
        }
        list << Program{.name = name, .path = out.fileName(), .size = out.size()};
        return true;
    };

    if (!archiveSuffix().match(fileName).hasMatch()) {
        // not given to libarchive: a program can end in an archive of its own
        QFile in(file);
        if (!in.open(QIODevice::ReadOnly)) {
            return contents;
        }
        const auto kind  = kindOf(in.peek(64));
        contents.foreign = kind == Kind::Foreign;
        if (kind == Kind::Program || kind == Kind::Script) {
            contents.programs << Program{.name = programName(fileName), .path = file, .size = in.size()};
        }
        return contents;
    }

    const std::unique_ptr<archive, Reader> reader(archive_read_new());
    archive_read_support_filter_all(reader.get());
    archive_read_support_format_tar(reader.get());
    archive_read_support_format_zip(reader.get());
    archive_read_support_format_raw(reader.get());  // a single file that is only compressed
    if (archive_read_open_filename(reader.get(), QFile::encodeName(file).constData(), BLOCK) != ARCHIVE_OK) {
        return contents;
    }
    QByteArray block(static_cast<qsizetype>(BLOCK), Qt::Uninitialized);
    qint64 total = 0;
    // the next piece of the entry; nothing on an error or when there is too much of it all
    const auto next = [&]() -> std::optional<qsizetype> {
        const auto size = archive_read_data(reader.get(), block.data(), BLOCK);
        total += std::max<qint64>(size, 0);
        return size < 0 || total > MAX_UNPACKED_BYTES ? std::nullopt : std::optional<qsizetype>(size);
    };
    archive_entry* entry = nullptr;
    int status           = ARCHIVE_OK;
    int count            = 0;
    while ((status = archive_read_next_header(reader.get(), &entry)) == ARCHIVE_OK || status == ARCHIVE_WARN) {
        if (++count > MAX_ENTRIES) {
            return {};
        }
        const bool raw   = archive_format(reader.get()) == ARCHIVE_FORMAT_RAW;
        const auto* text = archive_entry_pathname_utf8(entry);
        const auto path  = raw ? fileName : QString::fromUtf8(text != nullptr ? text : archive_entry_pathname(entry));
        contents.extras  = contents.extras || (!raw && isExtra(path));
        if (!raw && (archive_entry_filetype(entry) != AE_IFREG || archive_entry_hardlink(entry) != nullptr)) {
            continue;
        }
        const auto base = path.section(u'/', -1);
        if (isLibrary(base)) {
            continue;
        }
        auto size = next();
        if (!size) {
            return {};
        }
        const auto kind = kindOf(std::span(block.constData(), static_cast<std::size_t>(*size)));
        if (kind == Kind::Foreign) {
            contents.foreign = true;
        }
        const bool script = kind == Kind::Script && (raw || (archive_entry_perm(entry) & 0111U) != 0) && !base.contains(u'.');
        if (kind != Kind::Program && !script) {
            continue;
        }
        const bool written = add(programName(base), kind, [&](QFile& out) {
            while (size && *size > 0) {
                if (out.write(block.constData(), *size) != *size) {
                    return false;
                }
                size = next();
            }
            return size.has_value();
        });
        if (!written) {
            return {};
        }
    }
    if (status != ARCHIVE_EOF) {
        return {};  // cut off or damaged
    }
    if (contents.programs.isEmpty()) {
        contents.programs = scripts;
    }
    return contents;
}

bool place(const QString& from, const QString& target) {
    const auto folder = QFileInfo(target).path();
    QFile in(from);
    if (!QDir().mkpath(folder) || !in.open(QIODevice::ReadOnly)) {
        return false;
    }
    QTemporaryFile out(folder + u"/.forklift-XXXXXX"_s);
    if (!out.open()) {
        return false;
    }
    QByteArray block(static_cast<qsizetype>(BLOCK), Qt::Uninitialized);
    for (;;) {
        const auto size = in.read(block.data(), block.size());
        if (size == 0) {
            break;
        }
        if (size < 0 || out.write(block.constData(), size) != size) {
            return false;
        }
    }
    using enum QFileDevice::Permission;
    if (!out.setPermissions(ReadOwner | WriteOwner | ExeOwner | ReadGroup | ExeGroup | ReadOther | ExeOther) || !out.flush() || ::fsync(out.handle()) != 0) {
        return false;
    }
    if (std::rename(QFile::encodeName(out.fileName()).constData(), QFile::encodeName(target).constData()) != 0) {
        return false;
    }
    out.setAutoRemove(false);
    return true;
}

QStringList folders() {
    return {QDir::homePath() + u"/.local/bin"_s, QDir::homePath() + u"/bin"_s};
}

QStringList systemFolders() {
    return {u"/usr/local/bin"_s, u"/usr/bin"_s};
}

QList<Found> scan(const QStringList& folders) {
    QList<Found> found;
    for (const auto& folder : distinct(folders)) {
        for (const auto& file : QDir(folder).entryInfoList(QDir::Files)) {
            // a link belongs to whatever made it
            if (file.isExecutable() && !file.isSymLink() && !isLauncher(file)) {
                found << Found{.path = file.filePath(), .size = file.size()};
            }
        }
    }
    sortByName(found);
    return found;
}

QList<Found> scanStrays(const QStringList& folders, const OwnedOf& ownedOf) {
    struct Candidate {
        Found found;
        QString real;    ///< the path as a package would have it
        QString leadsTo;  ///< the end of a chain of links; empty for a file or a link to nothing
    };
    QList<Candidate> candidates;
    QSet<QString> asked;
    for (const auto& folder : distinct(folders)) {
        const auto real = QFileInfo(folder).canonicalFilePath();
        // System brings in the links that lead nowhere
        for (const auto& file : QDir(folder).entryInfoList(QDir::Files | QDir::System)) {
            const bool link     = file.isSymLink();
            const bool dangling = link && !file.exists();
            if (!dangling && (!file.isFile() || !file.isExecutable())) {
                continue;
            }
            Candidate candidate{
                .found   = {.path = file.filePath(), .size = link ? 0 : file.size(), .target = link ? file.symLinkTarget() : QString()},
                .real    = real + u'/' + file.fileName(),
                .leadsTo = link ? file.canonicalFilePath() : QString(),
            };
            asked << candidate.real;
            if (!candidate.leadsTo.isEmpty()) {
                asked << candidate.leadsTo;
            }
            candidates << std::move(candidate);
        }
    }
    const auto owned = ownedOf(asked);
    QList<Found> found;
    for (const auto& candidate : std::as_const(candidates)) {
        if (!owned.contains(candidate.real) && !owned.contains(candidate.leadsTo)) {
            found << candidate.found;
        }
    }
    sortByName(found);
    return found;
}

QString stamp(const QString& path) {
    const QFileInfo file(path);
    return file.isFile() ? u"%1:%2"_s.arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch()) : QString();
}

QStringList commandNames(const QString& name, const QStringList& files, const QStringList& provides) {
    QStringList names;
    for (const auto& path : files) {
        // the database of installed packages gives whole paths, the list of `pacman -F` does not
        const auto file = path.startsWith(u'/') ? path.sliced(1) : path;
        for (const auto folder : {"usr/bin/"_L1, "usr/local/bin/"_L1}) {
            if (file.startsWith(folder) && file.size() > folder.size() && !file.sliced(folder.size()).contains(u'/')) {
                names << file.sliced(folder.size());
            }
        }
    }
    if (names.isEmpty()) {
        static const QRegularExpression variant(u"-(?:bin|git|appimage|forklift)$"_s);
        static const QRegularExpression version(u"[<>=].*$"_s);
        names << name << QString(name).remove(variant);
        for (auto provided : provides) {
            names << provided.remove(version);
        }
    }
    names.removeDuplicates();
    return names;
}

QStringList copies(const QStringList& names, const QStringList& folders) {
    QStringList found;
    for (const auto& folder : distinct(folders)) {
        for (const auto& name : names) {
            const QFileInfo file(folder + u'/' + name);
            if (name.contains(u'/') || !file.isFile() || !file.isExecutable()) {
                continue;
            }
            const auto real = file.canonicalFilePath();
            if (real.startsWith("/usr/"_L1) || real.startsWith("/opt/"_L1)) {
                continue;
            }
            QFile script(real);
            if (file.size() <= MAX_LAUNCHER_BYTES && script.open(QIODevice::ReadOnly) && script.peek(2) == "#!"
                && script.readAll().contains("/usr/bin/" + name.toUtf8())) {
                continue;
            }
            found << file.filePath();
        }
    }
    return found;
}

}  // namespace binaries
