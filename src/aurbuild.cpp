// SPDX-License-Identifier: GPL-3.0-or-later
#include "aurbuild.hpp"
#include "cachefolder.hpp"
#include "filescan.hpp"
#include "pkgscan.hpp"
#include "sandbox.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QDirListing>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QTextStream>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace aurbuild {

namespace {

constexpr qsizetype MAX_QUOTED_LINES = 1000;
constexpr int KEYS_TIMEOUT           = 30000;

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool write(const QString& path, const QByteArray& text) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
}

/// The folder of the recipe that is built, see the header.
struct Folder {
    QString path;

    QString work() const { return path + u"/work"_s; }
    QString sources() const { return path + u"/sources"_s; }
    QString out() const { return path + u"/out"_s; }
    QString keys() const { return path + u"/keys.gpg"_s; }
    QString run() const { return path + u"/run"_s; }
    QString built() const { return path + u"/built"_s; }

    /// Clears what an earlier run has left, except for the downloads.
    bool prepare() const {
        const auto name = qgetenv(RUN_VARIABLE);
        if (!name.isEmpty() && read(run()) == name) {
            return true;
        }
        for (const auto& old : {run(), built(), keys(), work(), out()}) {
            CacheFolder::remove(old);
        }
        return !QFileInfo::exists(built()) && QDir().mkpath(work()) && QDir().mkpath(out()) && QDir().mkpath(sources()) && write(run(), name);
    }
};

/// The public keys that the recipe names, as far as the user has them: some are on no key server.
void exportKeys(const QString& recipe, const QString& file) {
    static const QRegularExpression key(u"^\\s*validpgpkeys = ([0-9A-Fa-f]{40})\\s*$"_s, QRegularExpression::MultilineOption);
    QStringList arguments{u"--batch"_s, u"--export"_s};
    for (const auto& match : key.globalMatch(QString::fromUtf8(read(recipe + u"/.SRCINFO"_s)))) {
        arguments << match.captured(1);
    }
    if (arguments.size() == 2) {
        return;  // it would export all
    }
    QProcess gpg;
    gpg.setStandardInputFile(QProcess::nullDevice());
    gpg.setStandardErrorFile(QProcess::nullDevice());
    gpg.start(u"/usr/bin/gpg"_s, arguments);
    if (!gpg.waitForFinished(KEYS_TIMEOUT)) {
        gpg.kill();
        gpg.waitForFinished();
        return;
    }
    if (const auto keys = gpg.readAllStandardOutput(); !keys.isEmpty()) {
        write(file, keys);
    }
}

/// The settings of the user for makepkg, in the two places where it looks for them.
QString userSettings() {
    for (const auto& file : {qEnvironmentVariable("XDG_CONFIG_HOME", QDir::homePath() + u"/.config"_s) + u"/pacman/makepkg.conf"_s, QDir::homePath() + u"/.makepkg.conf"_s}) {
        if (QFileInfo(file).isFile()) {
            return QFileInfo(file).canonicalFilePath();
        }
    }
    return {};
}

/// The list of packages a step has printed, with the paths they have outside of the sandbox. A
/// recipe can print what it likes, so anything else is left out.
QByteArray packageList(const QByteArray& printed, const Folder& folder) {
    static constexpr QByteArrayView OUT = "/out/";
    QByteArray list;
    for (const auto& line : printed.split('\n')) {
        if (const auto name = line.sliced(line.startsWith(OUT) ? OUT.size() : 0); name.size() < line.size() && !name.contains('/') && name.contains(".pkg.tar")) {
            list += QFile::encodeName(folder.out()) + '/' + name + '\n';
        }
    }
    return list;
}

/// Whether the recipe has a file with this content, which was there to be read in the review.
bool inRecipe(const QString& recipe, const QByteArray& script) {
    using Flag = QDirListing::IteratorFlag;
    return std::ranges::any_of(QDirListing(recipe, Flag::Recursive | Flag::IncludeHidden | Flag::FilesOnly), [&](const QDirListing::DirEntry& entry) {
        return !entry.filePath().startsWith(recipe + u"/.git/"_s) && !entry.isSymLink() && entry.size() == script.size() && read(entry.filePath()) == script;
    });
}

/// Text that looks like what it is: a carriage return, for one, would hide what is before it.
QString plain(QString text) {
    for (auto& c : text) {
        if (c != u'\t' && (c.category() == QChar::Other_Control || c.category() == QChar::Other_Format)) {
            c = QChar::ReplacementCharacter;
        }
    }
    return text;
}

void quote(QTextStream& out, const QString& name, const QByteArray& script) {
    const auto text = QString::fromUtf8(script);
    out << QUOTE_MARK << "# " << name << Qt::endl;
    for (const auto& finding : pkgscan::scanScript(text, u".INSTALL"_s)) {
        out << QUOTE_MARK << "# [" << pkgscan::severityName(finding.severity).toUpper() << "] " << plain(finding.title) << Qt::endl;
    }
    const auto lines = text.split(u'\n');
    for (const auto& line : lines.first(std::min(MAX_QUOTED_LINES, lines.size()))) {
        out << QUOTE_MARK << plain(line) << Qt::endl;
    }
    if (lines.size() > MAX_QUOTED_LINES) {
        out << QUOTE_MARK << "# … and " << lines.size() - MAX_QUOTED_LINES << " more lines, see " << name << Qt::endl;
    }
}

/// Looks at all that was built, whatever the recipe says it has made. False when the user has to
/// see something first.
bool inspect(const Folder& folder, const QString& recipe) {
    QTextStream out(stdout);
    const bool scans = qgetenv(SCAN_VARIABLE) == "1";
    bool fine        = true;
    for (const auto& entry : QDir(folder.out()).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot, QDir::Name)) {
        const auto path = entry.filePath();
        if (entry.isSymLink() || !entry.isFile()) {
            CacheFolder::remove(path);  // could lead to another file
            continue;
        }
        const auto name = plain(entry.fileName());
        if (!name.contains(".pkg.tar"_L1) || name.endsWith(".sig"_L1)) {
            continue;
        }
        const auto script = filescan::installScript(path);
        if (!script) {
            out << UNSEEN_MARK << name << Qt::endl << QUOTE_MARK << "# The install script of " << name << " could not be read." << Qt::endl;
            fine = false;
        } else if (!script->isEmpty() && !inRecipe(recipe, *script)) {
            out << UNSEEN_MARK << name << Qt::endl;
            quote(out, name, *script);
            fine = false;
        }
        if (scans) {
            out << "Scanning " << name << " for malware…" << Qt::endl;
            const auto report = filescan::scan(path);
            for (const auto& hit : report.hits) {
                out << FOUND_MARK << name << ": " << hit << Qt::endl;
            }
            fine = fine && report.hits.isEmpty();
            if (!report.note.isEmpty()) {
                out << report.note << Qt::endl;
            } else if (report.hits.isEmpty()) {
                out << "No known malware was found." << Qt::endl;
            }
        }
    }
    return fine;
}

/// Whether a short option with this letter is among `arguments`, as in "-feA".
bool has(const QStringList& arguments, QChar letter) {
    return std::ranges::any_of(arguments, [letter](const QString& argument) {
        return argument.startsWith(u'-') && !argument.startsWith("--"_L1) && argument.contains(letter);
    });
}

}  // namespace

int runMakepkg(const QStringList& given) {
    QTextStream err(stderr);
    const auto recipe = QDir::currentPath();
    const Folder folder{qEnvironmentVariable(FOLDER_VARIABLE) + u'/'
        + QString::fromLatin1(QCryptographicHash::hash(QFile::encodeName(recipe), QCryptographicHash::Sha256).toHex().first(16))};
    if (!folder.prepare()) {
        err << "Cannot write to " << folder.path << Qt::endl;
        return 1;
    }

    auto arguments = given;
    // MakepkgConf in the settings of paru
    QString settings;
    if (const auto at = arguments.indexOf("--config"_L1); at >= 0 && at + 1 < arguments.size()) {
        settings = QFileInfo(arguments.at(at + 1)).canonicalFilePath();
        arguments.remove(at, 2);
    }
    const bool lists  = arguments.contains("--packagelist"_L1);
    const bool prints = lists || arguments.contains("--printsrcinfo"_L1);
    // paru fetches and unpacks the sources in steps of their own
    const bool builds = !prints && (arguments.contains("--noextract"_L1) || has(arguments, u'e'));
    if (!prints && QFileInfo::exists(folder.built())) {
        return 0;  // the user has seen it and wants it installed
    }
    if (arguments.contains("--verifysource"_L1)) {
        exportKeys(recipe, folder.keys());  // paru has just fetched those that were missing
    }

    QProcess makepkg;
    sandbox::apply(makepkg);
    makepkg.setProcessChannelMode(prints ? QProcess::ForwardedErrorChannel : QProcess::ForwardedChannels);
    makepkg.start(u"/usr/bin/bwrap"_s,
        sandbox::stepArguments({.recipe = recipe, .directory = {}, .work = folder.work()},
            {.arguments    = arguments,
                .network      = !prints,
                .builds       = builds,
                .out          = folder.out(),
                .sources      = folder.sources(),
                .keys         = QFileInfo::exists(folder.keys()) ? folder.keys() : QString(),
                .userSettings = settings.isEmpty() ? userSettings() : QString(),
                .settings     = settings}));
    if (!makepkg.waitForFinished(-1) || makepkg.exitStatus() != QProcess::NormalExit) {
        err << "The sandbox did not finish: " << makepkg.errorString() << Qt::endl;
        return 1;
    }
    if (prints) {
        const auto printed = makepkg.readAllStandardOutput();
        QFile out;
        if (!out.open(stdout, QIODevice::WriteOnly) || out.write(lists ? packageList(printed, folder) : printed) < 0) {
            return 1;
        }
    }
    if (makepkg.exitCode() != 0 || !builds) {
        return makepkg.exitCode();
    }
    const bool fine = inspect(folder, recipe);
    // from now on paru only gets what was looked at
    return write(folder.built(), {}) && fine ? 0 : 1;
}

}  // namespace aurbuild
