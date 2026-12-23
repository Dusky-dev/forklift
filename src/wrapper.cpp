// SPDX-License-Identifier: GPL-3.0-or-later
#include "wrapper.hpp"

#include "appimagedesktop.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <memory>

#include <archive.h>
#include <archive_entry.h>

using namespace Qt::StringLiterals;

namespace {

constexpr qsizetype BLOCK = 256 * 1024;

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Wrapper)
};

struct Closer {
    void operator()(archive* writer) const { archive_write_free(writer); }
    void operator()(archive_entry* entry) const { archive_entry_free(entry); }
};
using Writer = std::unique_ptr<archive, Closer>;
using Entry  = std::unique_ptr<archive_entry, Closer>;

/// One line of .PKGINFO: nothing in a value may start another one.
QByteArray line(const char* key, QString value) {
    std::ranges::replace_if(value, [](QChar c) { return c.category() == QChar::Other_Control; }, u' ');
    return QByteArray(key) + " = " + value.toUtf8() + '\n';
}

Entry entryFor(const QByteArray& path, mode_t type, int mode, qint64 size, qint64 time) {
    Entry entry(archive_entry_new());
    archive_entry_set_pathname(entry.get(), path.constData());
    archive_entry_set_filetype(entry.get(), type);
    archive_entry_set_perm(entry.get(), static_cast<mode_t>(mode));
    archive_entry_set_size(entry.get(), size);
    archive_entry_set_mtime(entry.get(), time, 0);
    archive_entry_set_uid(entry.get(), 0);
    archive_entry_set_gid(entry.get(), 0);
    return entry;
}

bool add(archive* writer, const QByteArray& path, const QByteArray& contents, qint64 time) {
    const auto entry = entryFor(path, AE_IFREG, 0644, contents.size(), time);
    return archive_write_header(writer, entry.get()) == ARCHIVE_OK
        && archive_write_data(writer, contents.constData(), static_cast<std::size_t>(contents.size())) == contents.size();
}

/// The folders and the programs, which are in the package as well as in its table of contents.
bool addTree(archive* writer, const QList<wrapper::Program>& programs, qint64 time) {
    for (const auto* folder : {"usr/", "usr/bin/"}) {
        const auto entry = entryFor(folder, AE_IFDIR, 0755, 0, time);
        if (archive_write_header(writer, entry.get()) != ARCHIVE_OK) {
            return false;
        }
    }
    QByteArray block(BLOCK, Qt::Uninitialized);
    for (const auto& program : programs) {
        QFile file(program.file);
        if (!file.open(QIODevice::ReadOnly)) {
            return false;
        }
        auto left        = file.size();
        const auto entry = entryFor("usr/bin/" + QFile::encodeName(program.name), AE_IFREG, 0755, left, time);
        if (archive_write_header(writer, entry.get()) != ARCHIVE_OK) {
            return false;
        }
        while (left > 0) {
            const auto size = file.read(block.data(), std::min<qint64>(left, block.size()));
            if (size <= 0 || archive_write_data(writer, block.constData(), static_cast<std::size_t>(size)) != size) {
                return false;
            }
            left -= size;
        }
    }
    return true;
}

la_ssize_t append(archive*, void* target, const void* data, std::size_t size) {
    static_cast<QByteArray*>(target)->append(static_cast<const char*>(data), static_cast<qsizetype>(size));
    return static_cast<la_ssize_t>(size);
}

/// What `pacman -Qkk` compares the installed files with, as makepkg writes it.
QByteArray tableOfContents(const QList<wrapper::Program>& programs, qint64 time) {
    QByteArray table;
    const Writer writer(archive_write_new());
    const bool written = archive_write_set_format_mtree(writer.get()) == ARCHIVE_OK && archive_write_add_filter_gzip(writer.get()) == ARCHIVE_OK
        && archive_write_set_options(writer.get(), "!all,use-set,type,uid,gid,mode,time,size,sha256,link") == ARCHIVE_OK
        && archive_write_open2(writer.get(), &table, nullptr, append, nullptr, nullptr) == ARCHIVE_OK && addTree(writer.get(), programs, time)
        && archive_write_close(writer.get()) == ARCHIVE_OK;
    return written ? table : QByteArray();
}

}  // namespace

namespace wrapper {

QString packageName(const QString& program) {
    return appimage::safeName(program.toLower()).left(100) + u"-forklift"_s;
}

QString packageVersion(const QString& repo, const QString& tag) {
    static const QRegularExpression mark(u"^[vV](?=\\d)"_s);
    static const QRegularExpression other(u"[^A-Za-z0-9._+]+"_s);
    auto version = tag;
    if (version.size() > repo.size() + 1 && version.startsWith(repo, Qt::CaseInsensitive) && u"-_/@"_s.contains(version.at(repo.size()))) {
        version = version.sliced(repo.size() + 1);
    }
    version.remove(mark).replace(other, u"_"_s);
    return (version.isEmpty() ? u"0"_s : version.left(100)) + u"-1"_s;
}

std::expected<QByteArray, QString> write(const Package& package, const QString& path) {
    const auto failed = [&path](const Writer& writer) {
        const auto* reason = writer ? archive_error_string(writer.get()) : nullptr;
        QFile::remove(path);
        return std::unexpected(Text::tr("The package could not be made: %1").arg(reason != nullptr ? QString::fromLocal8Bit(reason) : Text::tr("a file could not be read")));
    };
    const auto time = QDateTime::currentSecsSinceEpoch();
    qint64 size     = 0;
    for (const auto& program : package.programs) {
        size += QFileInfo(program.file).size();
    }
    const auto info = "# Made by Forklift\n" + line("pkgname", package.name) + line("pkgbase", package.name) + line("xdata", u"pkgtype=pkg"_s)
        + line("pkgver", package.version) + line("pkgdesc", package.description) + line("url", package.url) + line("builddate", QString::number(time))
        + line("packager", u"Forklift"_s) + line("size", QString::number(size)) + line("arch", u"x86_64"_s);
    const auto table = tableOfContents(package.programs, time);

    Writer writer(archive_write_new());
    if (table.isEmpty()) {
        return failed(nullptr);
    }
    if (archive_write_set_format_pax_restricted(writer.get()) != ARCHIVE_OK || archive_write_add_filter_zstd(writer.get()) != ARCHIVE_OK
        || archive_write_open_filename(writer.get(), QFile::encodeName(path).constData()) != ARCHIVE_OK || !add(writer.get(), ".PKGINFO", info, time)
        || !add(writer.get(), ".MTREE", table, time) || !addTree(writer.get(), package.programs, time) || archive_write_close(writer.get()) != ARCHIVE_OK) {
        return failed(writer);
    }
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) {
        return failed(nullptr);
    }
    return hash.result();
}

}  // namespace wrapper
