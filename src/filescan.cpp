// SPDX-License-Identifier: GPL-3.0-or-later
#include "filescan.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDeadlineTimer>
#include <QDir>
#include <QDirListing>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <signal.h>
#include <sys/resource.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace filescan {

namespace {

QString tr(const char* text, const char* disambiguation = nullptr, int n = -1) {
    return QCoreApplication::translate("filescan", text, disambiguation, n);
}

/// ClamAV looks at no file larger than 2 GiB.
constexpr qint64 MAX_FILE     = 2'000'000'000;
constexpr qint64 MAX_UNPACKED = 8LL * 1024 * 1024 * 1024;
constexpr int SCAN_TIMEOUT    = 30 * 60 * 1000;
constexpr int FILES_TIMEOUT   = 4 * 60 * 60 * 1000;
constexpr int UNPACK_TIMEOUT  = 10 * 60 * 1000;
constexpr int UPDATE_TIMEOUT  = 10 * 60 * 1000;
constexpr int DAY             = 24 * 60 * 60;
constexpr int HOUR            = 60 * 60;

/// Malware of the attacks on the AUR in 2026, from https://github.com/lenucksi/aur-malware-check.
/// The texts are written as numbers so that this program is not taken for what it looks for.
/// Comments inside the rules are compiled in as well, so they do not name them either. The
/// filescan test looks for them in every installed file.
constexpr auto RULES = R"(rule AUR_2026_control_server {
  strings:
    // the onion address of its server
    $a = { 6f 6c 72 68 34 6d 69 62 73 36 32 6c 36 6b 6b 75 76 76 6a 79 63 35 6c 72 65 72 63 71 67 35 74 7a 35 34 33 72 34 6c 73 77 33 6f 36 6d 68 35 71 62 37 67 37 73 6e 65 69 64 }
  condition:
    $a
}
rule AUR_2026_rootkit {
  strings:
    // the maps in which it lists what it hides
    $a = { 68 69 64 64 65 6e 5f 70 69 64 73 }
    $b = { 68 69 64 64 65 6e 5f 6e 61 6d 65 73 }
    $c = { 68 69 64 64 65 6e 5f 69 6e 6f 64 65 73 }
  condition:
    $a and $b and $c
}
)";
constexpr auto HASHES =
    "6144d433f8a0316869877b5f834c801251bbb936e5f1577c5680878c7443c98b:*:AUR_2026_credential_stealer:73\n"
    "7883bda1ff15425f2dbe622c45a3ae105ddfa6175009bbf0b0cad9bf5c79b316:*:AUR_2026_credential_stealer:73\n"
    "47893d9badc38c54b71321263ce8178c1abb10396e0aadf9793e61ec8829e204:*:AUR_2026_cryptominer:73\n"
    "fd4852334ce1c2d7c9bf0e1c91dbf274a1247989b4827d4f7758cbf3bf42ebfe:*:AUR_2026_password_grabber:73\n";

struct Outcome {
    bool ended = false;  ///< by itself
    int code   = -1;
    QByteArray output;
};

/// How much the files in `folder` take up.
qint64 sizeOf(const QString& folder) {
    qint64 size = 0;
    for (const auto& entry : QDirListing(folder, QDirListing::IteratorFlag::Recursive | QDirListing::IteratorFlag::IncludeHidden | QDirListing::IteratorFlag::FilesOnly)) {
        size += entry.isSymLink() ? 0 : entry.size();
    }
    return size;
}

/// Runs a program to its end. One that fills `folder` beyond MAX_UNPACKED is stopped.
Outcome run(const QString& program, const QStringList& arguments, int timeout, const std::function<bool()>& cancelled, const QString& folder = {}) {
    QProcess process;
    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert(u"LC_ALL"_s, u"C.UTF-8"_s);
    process.setProcessEnvironment(environment);
    process.setStandardInputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.setChildProcessModifier([] {
        ::setpgid(0, 0);
        ::setpriority(PRIO_PROCESS, 0, 10);
    });
    process.start(program, arguments);
    Outcome outcome;
    QDeadlineTimer deadline(timeout);
    int rounds = 0;
    while (process.state() != QProcess::NotRunning && !process.waitForFinished(250)) {
        outcome.output += process.readAllStandardOutput();
        if (process.error() == QProcess::FailedToStart) {
            return outcome;
        }
        if (deadline.hasExpired() || (cancelled && cancelled()) || (!folder.isEmpty() && ++rounds % 4 == 0 && sizeOf(folder) > MAX_UNPACKED)) {
            ::kill(-static_cast<pid_t>(process.processId()), SIGKILL);
            process.waitForFinished();
            return outcome;
        }
    }
    outcome.output += process.readAllStandardOutput();
    outcome.ended = process.exitStatus() == QProcess::NormalExit && process.error() != QProcess::FailedToStart;
    outcome.code  = process.exitCode();
    return outcome;
}

void write(const QString& path, const char* text) {
    if (QFile file(path); file.open(QIODevice::WriteOnly)) {
        file.write(text);
    }
}

/// The newest change of the signatures in `folder`; none when there are no complete ones.
QDateTime signaturesOf(const QString& folder) {
    QDateTime newest;
    bool complete = false;
    for (const auto& file : QDir(folder).entryInfoList({u"*.cvd"_s, u"*.cld"_s}, QDir::Files)) {
        complete = complete || file.baseName() == "main"_L1;
        newest   = newest.isValid() ? std::max(newest, file.lastModified()) : file.lastModified();
    }
    return complete ? newest : QDateTime();
}

/// The folder of ClamAV's signatures, those of the system if it has some. Otherwise they are
/// kept in the cache of this app and brought up to date here, which needs no administrator.
QString signatures(QString& note, const std::function<bool()>& cancelled) {
    const auto old = [&note](const QDateTime& date) {
        if (const auto days = date.daysTo(QDateTime::currentDateTime()); days > 14) {
            note = tr("The malware signatures are %n day(s) old, so newer malware is not recognised.", nullptr, static_cast<int>(days));
        }
    };
    const auto system = u"/var/lib/clamav"_s;
    if (const auto date = signaturesOf(system); date.isValid()) {
        old(date);
        return system;
    }
    const auto own = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/Forklift/forklift/clamav"_s;
    if (!QDir().mkpath(own)) {
        return {};
    }
    // the date of the last answer, as the files only change when there is something new
    QFileInfo checked(own + u"/checked"_s);
    const auto within = [](const QFileInfo& stamp, int seconds) {
        return stamp.exists() && stamp.lastModified().secsTo(QDateTime::currentDateTime()) < seconds;
    };
    // a server that did not answer is not asked again for every package
    const QFileInfo failed(own + u"/failed"_s);
    if (!within(checked, DAY) && !within(failed, HOUR)) {
        QLockFile lock(own + u"/lock"_s);
        lock.setStaleLockTime(UPDATE_TIMEOUT);
        if (lock.tryLock(UPDATE_TIMEOUT)) {
            const auto configuration = own + u"/freshclam.conf"_s;
            write(configuration, "DatabaseMirror database.clamav.net\n");
            const auto updated = run(u"/usr/bin/freshclam"_s, {u"--config-file="_s + configuration, u"--datadir="_s + own, u"--quiet"_s}, UPDATE_TIMEOUT, cancelled);
            const bool done = updated.ended && updated.code == 0;
            if (done || !cancelled || !cancelled()) {
                write((done ? checked : failed).filePath(), "\n");
            }
            checked.refresh();
        }
    }
    const auto date = signaturesOf(own);
    if (!date.isValid()) {
        note = tr("The malware signatures of ClamAV could not be downloaded, so only the few rules of this app were used.");
        return {};
    }
    old(checked.exists() ? checked.lastModified() : date);
    return own;
}

/// Unpacks what ClamAV cannot look into to `folder`. False when that was needed and failed.
bool unpack(const QString& file, const QString& folder, QString& note, const std::function<bool()>& cancelled) {
    QFile input(file);
    if (!input.open(QIODevice::ReadOnly)) {
        return false;
    }
    const auto header = input.read(64);
    if (const auto offset = imageOffset(header); offset > 0) {
        if (!input.seek(offset) || input.read(4) != "hsqs") {
            return true;  // a plain program
        }
        const auto tool = u"/usr/bin/unsquashfs"_s;
        if (!QFileInfo(tool).isExecutable()) {
            note = tr("Only the outside of this AppImage was scanned. Install “squashfs-tools” to have its contents scanned as well.");
            return true;
        }
        const auto outcome = run(tool, {u"-no-progress"_s, u"-no-xattrs"_s, u"-quiet"_s, u"-offset"_s, QString::number(offset), u"-dest"_s, folder + u"/image"_s, file},
            UNPACK_TIMEOUT, cancelled, folder);
        return outcome.ended && outcome.code == 0;
    }
    if (header.startsWith("\x7f" "ELF") || header.startsWith("#!")) {
        return true;
    }
    // bsdtar refuses paths and links that lead out of the folder
    if (run(u"/usr/bin/bsdtar"_s, {u"-tf"_s, file}, UNPACK_TIMEOUT, cancelled).code != 0) {
        return true;  // no archive
    }
    const auto inside  = folder + u"/files"_s;
    const auto outcome = QDir().mkpath(inside)
        ? run(u"/usr/bin/bsdtar"_s, {u"-xf"_s, file, u"-C"_s, inside, u"--no-same-owner"_s, u"--no-same-permissions"_s, u"--no-xattrs"_s, u"--no-acls"_s, u"--no-fflags"_s},
              UNPACK_TIMEOUT, cancelled, folder)
        : Outcome{};
    return outcome.ended && outcome.code == 0;
}

/// Folders and files that their owner may not read would be passed over.
void makeReadable(const QString& folder) {
    QStringList folders{folder};
    while (!folders.isEmpty()) {
        const auto path = folders.takeLast();
        QFile::setPermissions(path, QFile::permissions(path) | QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        for (const auto& entry : QDir(path).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
            if (entry.isSymLink()) {
                continue;
            }
            if (entry.isDir()) {
                folders << entry.filePath();
            } else if (entry.isFile() && !entry.isReadable()) {
                QFile::setPermissions(entry.filePath(), entry.permissions() | QFile::ReadOwner);
            }
        }
    }
}

QSettings settings() {
    // by name: the scanner on the command line is another program
    return QSettings(u"Forklift"_s, u"forklift"_s);
}

}  // namespace

bool available() {
    return QFileInfo(u"/usr/bin/clamscan"_s).isExecutable();
}

bool enabled() {
    return settings().value(u"scan/files"_s, true).toBool();
}

void setEnabled(bool enabled) {
    settings().setValue(u"scan/files"_s, enabled);
}

QByteArray rules() {
    return RULES;
}

QString rulesFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/Forklift/scan-rules"_s;
}

namespace {

/// Where the folders of scans go. On disk: what is unpacked may not fit into /tmp.
QString workTemplate() {
    const auto cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/Forklift/forklift"_s;
    QDir().mkpath(cache);
    return cache + u"/scan-XXXXXX"_s;
}

/// The options for clamscan, with the rules of this app written into `work`.
QStringList scanOptions(const QTemporaryDir& work, QString& note, const std::function<bool()>& cancelled) {
    const auto rules = work.filePath(u"rules"_s);
    QDir().mkpath(rules);
    write(rules + u"/app.yar"_s, RULES);
    write(rules + u"/app.hsb"_s, HASHES);

    QStringList arguments{u"--infected"_s, u"--no-summary"_s, u"--stdout"_s, u"--recursive"_s, u"--allmatch"_s, u"--alert-exceeds-max"_s, u"--follow-dir-symlinks=0"_s,
        u"--follow-file-symlinks=0"_s, u"--max-filesize=%1"_s.arg(MAX_FILE), u"--max-scansize=%1"_s.arg(MAX_FILE), u"--max-files=1000000"_s,
        u"--max-scantime=0"_s, u"--max-dir-recursion=100"_s, u"--database="_s + rules};
    if (const auto known = signatures(note, cancelled); !known.isEmpty()) {
        arguments << u"--database="_s + known;
    }
    if (const auto own = rulesFolder(); !QDir(own).isEmpty(QDir::Files)) {
        arguments << u"--database="_s + own;
    }
    return arguments;
}

QString failedNote() {
    return tr("The malware scan failed. It may have run out of time or memory, or a rule in %1 may be faulty.").arg(rulesFolder());
}

}  // namespace

Report scan(const QString& path, const std::function<bool()>& cancelled) {
    Report report;
    if (!available()) {
        report.note = tr("ClamAV is not installed, so this was not scanned for malware.");
        return report;
    }
    const QTemporaryDir work(workTemplate());
    if (!work.isValid()) {
        report.note = tr("There is no room to unpack this, so it was not scanned for malware.");
        return report;
    }
    const auto contents = work.filePath(u"contents"_s);
    QDir().mkpath(contents);
    const auto arguments = scanOptions(work, report.note, cancelled);
    const bool folder   = QFileInfo(path).isDir();
    const bool unpacked = folder || unpack(path, contents, report.note, cancelled);
    makeReadable(contents);
    const auto outcome = run(u"/usr/bin/clamscan"_s, arguments + QStringList{u"--"_s, QFileInfo(path).absoluteFilePath(), contents}, SCAN_TIMEOUT, cancelled);
    makeReadable(contents);  // so that it can be deleted

    const auto output = readOutput(outcome.output);
    report.hits       = output.hits;
    // 2: some file could not be read, or the rules could not. What was found still counts.
    report.scanned = outcome.ended && (outcome.code == 0 || outcome.code == 1 || !output.hits.isEmpty());
    if (!report.scanned) {
        report.note = failedNote();
    } else if (!unpacked) {
        report.note = tr("This could not be unpacked for the malware scan, so only its outside was scanned.");
    } else if (output.limited) {
        report.note = tr("Some of the files are too large for the malware scan and were left out.");
    }
    return report;
}

FilesReport scanFiles(const QStringList& paths, const std::function<bool()>& cancelled) {
    FilesReport report;
    if (!available()) {
        report.note = tr("ClamAV is not installed, so nothing was scanned for malware.");
        return report;
    }
    const QTemporaryDir work(workTemplate());
    QFile list(work.filePath(u"files"_s));
    if (!work.isValid() || !list.open(QIODevice::WriteOnly)) {
        report.note = tr("There is no room for the malware scan, so nothing was scanned.");
        return report;
    }
    bool any = false;
    for (const auto& path : paths) {
        // one that the user may not read would count as a failure, and a pipe never ends
        if (const QFileInfo file(path); !path.contains(u'\n') && file.isFile() && !file.isSymLink() && file.isReadable()) {
            list.write(QFile::encodeName(path) + '\n');
            any = true;
        }
    }
    list.close();
    if (!any) {
        report.scanned = true;
        return report;
    }
    if (cancelled && cancelled()) {
        return report;
    }
    auto arguments = scanOptions(work, report.note, cancelled);
    report.note.clear();  // old signatures are mentioned when something is installed
    arguments.removeAll(u"--no-summary"_s);
    arguments << u"--file-list="_s + list.fileName();
    const auto outcome = run(u"/usr/bin/clamscan"_s, arguments, FILES_TIMEOUT, cancelled);
    report.hits        = readOutput(outcome.output).files;
    // 2: the rules could not be read, or only a file that was replaced meanwhile. The summary
    // comes after a scan that took place.
    report.scanned = outcome.ended && (outcome.code == 0 || outcome.code == 1 || outcome.output.contains("SCAN SUMMARY"));
    if (!report.scanned) {
        report.note = failedNote();
    }
    return report;
}

Output readOutput(const QByteArray& output) {
    Output read;
    static const QRegularExpression suffix(u"\\.UNOFFICIAL$"_s);
    for (const auto line : QStringView(QString::fromUtf8(output)).split(u'\n')) {
        // "path: Name FOUND", and the path may hold anything
        if (!line.endsWith(" FOUND"_L1)) {
            continue;
        }
        const auto colon = line.lastIndexOf(u": ");
        if (colon < 0) {
            continue;
        }
        auto name = line.sliced(colon + 2).chopped(6).toString().remove(suffix);
        if (name.startsWith("Heuristics.Limits.Exceeded"_L1)) {
            read.limited = true;
            continue;
        }
        // ClamAV names a file twice that it looked at both as it is and as text
        if (const Hit hit{.path = line.first(colon).toString(), .name = name}; !read.files.contains(hit)) {
            read.files.append(hit);
        }
        if (!read.hits.contains(name)) {
            read.hits << name;
        }
    }
    return read;
}

qint64 imageOffset(const QByteArray& header) {
    if (header.size() < 64 || !header.startsWith("\x7f" "ELF\x02\x01")) {
        return 0;
    }
    const auto* data   = header.constData();
    const auto start   = qFromLittleEndian<quint64>(data + 0x28);
    const auto size    = qFromLittleEndian<quint16>(data + 0x3a);
    const auto count   = qFromLittleEndian<quint16>(data + 0x3c);
    constexpr quint64 LARGEST = 1ULL << 40U;
    return start < LARGEST ? static_cast<qint64>(start + quint64{size} * count) : 0;
}

QString startObstacle(const QString& path) {
    QFile file(path);
    if (!file.exists()) {
        return tr("%1 is missing. Reinstall the package it belongs to.").arg(path);
    }
    if (!QFileInfo(path).isExecutable()) {
        return tr("%1 may not be executed.").arg(path);
    }
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    static const QRegularExpression shebang(u"^#![ \\t]*([^\\s]+)"_s);
    const auto interpreter = shebang.match(QString::fromLocal8Bit(file.readLine(4096))).captured(1);
    if (interpreter.isEmpty() || QFileInfo(interpreter).isExecutable()) {
        return {};
    }
    const QFileInfo named(interpreter);
    // these folders are links to /usr/bin, until an installer from elsewhere puts a real one there
    if (const auto folder = named.path(); QStringList{u"/usr/sbin"_s, u"/sbin"_s, u"/bin"_s}.contains(folder) && QFileInfo(u"/usr/bin/"_s + named.fileName()).isExecutable()) {
        return tr("%1 cannot start because %2 does not exist. %3 should be a link to /usr/bin on this system, but it is not.").arg(path, interpreter, folder);
    }
    return tr("%1 cannot start because %2 does not exist.").arg(path, interpreter);
}

int runMakepkg(const QStringList& arguments) {
    const auto started = QDateTime::currentDateTime();
    const auto program = QString::fromLatin1(MAKEPKG);
    qunsetenv(MAKEPKG_VARIABLE);
    QTextStream out(stdout);
    QProcess makepkg;
    makepkg.setProcessChannelMode(QProcess::ForwardedChannels);
    makepkg.setInputChannelMode(QProcess::ForwardedInputChannel);
    makepkg.start(program, arguments);
    if (!makepkg.waitForFinished(-1) || makepkg.exitStatus() != QProcess::NormalExit) {
        // paru shows what is written here, and does not know a reason itself
        const auto obstacle = startObstacle(program);
        QTextStream(stderr) << (obstacle.isEmpty() ? tr("%1 did not finish: %2").arg(program, makepkg.errorString()) : obstacle) << Qt::endl;
        return 1;
    }
    // only this step of paru makes packages, the others fetch and unpack the sources
    const bool builds = std::ranges::any_of(arguments, [](const QString& argument) {
        return argument == "--noextract"_L1 || (argument.startsWith(u'-') && !argument.startsWith("--"_L1) && argument.contains(u'e'));
    });
    if (makepkg.exitCode() != 0 || !builds) {
        return makepkg.exitCode();
    }
    bool found = false;
    const auto list = run(program, {u"--packagelist"_s}, 60000, {});
    for (const auto& line : QString::fromUtf8(list.output).split(u'\n', Qt::SkipEmptyParts)) {
        // of a split package there are only those that were built; whole seconds, as some file systems store no more
        if (const QFileInfo package(line); !package.isFile() || package.lastModified().toSecsSinceEpoch() < started.toSecsSinceEpoch()) {
            continue;
        }
        const auto name = QFileInfo(line).fileName();
        out << tr("Scanning %1 for malware…").arg(name) << Qt::endl;
        const auto report = scan(line);
        for (const auto& hit : report.hits) {
            out << FOUND_MARK << name << ": " << hit << Qt::endl;
        }
        found = found || !report.hits.isEmpty();
        if (!report.note.isEmpty()) {
            out << report.note << Qt::endl;
        } else if (report.hits.isEmpty()) {
            out << tr("No known malware was found.") << Qt::endl;
        }
    }
    return found ? 1 : 0;
}

}  // namespace filescan
