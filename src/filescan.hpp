// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

/// Looks for known malware in finished files with ClamAV, before they are installed.
///
/// ClamAV reads YARA rules as well: those of this app, and any the user puts into rulesFolder().
/// Nothing that is scanned is run. No finding does not mean that a file is safe.
namespace filescan {

struct Report {
    bool scanned = false;
    QStringList hits;  ///< what was recognised, each name once
    QString note;      ///< why the file was not scanned, or not all of it; empty when it was
};

/// ClamAV is installed.
[[nodiscard]] bool available();
/// The user wants finished files to be scanned.
[[nodiscard]] bool enabled();
void setEnabled(bool enabled);

/// Scans a file or a folder. Packages, archives and AppImages are unpacked first, as ClamAV
/// cannot look into all of them. Takes from seconds to minutes, so it is not for the GUI thread.
[[nodiscard]] Report scan(const QString& path, const std::function<bool()>& cancelled = {});

/// Something that was recognised, and in which file.
struct Hit {
    QString path;
    QString name;

    bool operator==(const Hit&) const = default;
};

struct FilesReport {
    bool scanned = false;
    QList<Hit> hits;
    QString note;  ///< why nothing was scanned
};
/// Scans files that are installed already, all of them in one run. They are read as they are, so
/// the contents of an AppImage need scan(). Takes minutes for many files.
[[nodiscard]] FilesReport scanFiles(const QStringList& paths, const std::function<bool()>& cancelled = {});

/// The YARA rules of this app.
[[nodiscard]] QByteArray rules();

/// Where the user can put YARA rules (*.yar) and ClamAV signatures of their own.
[[nodiscard]] QString rulesFolder();

/// What ClamAV printed, read. `limited` when something was too large to be scanned.
struct Output {
    QStringList hits;
    bool limited = false;
    QList<Hit> files;  ///< the same with the file of each
};
[[nodiscard]] Output readOutput(const QByteArray& output);

/// Where the file system inside an AppImage begins, which is where its program ends; 0 when
/// the file is no 64-bit program.
[[nodiscard]] qint64 imageOffset(const QByteArray& header);

/// Starts the line about each thing found in packages that paru has built, for Transaction.
constexpr auto FOUND_MARK = "forklift-scan: FOUND ";
/// Set for forklift-scan when it stands in for makepkg.
constexpr auto MAKEPKG_VARIABLE = "PI_SCAN_MAKEPKG";

constexpr auto MAKEPKG = "/usr/bin/makepkg";

/// Why the script `path` cannot be started; empty when it can. The system only says "No such
/// file", also when the script is there and the shell that it names is not.
[[nodiscard]] QString startObstacle(const QString& path);

/// Runs makepkg with `arguments` and scans the packages it made. Its exit code, or 1 when
/// something was found, so that paru does not install them.
int runMakepkg(const QStringList& arguments);

}  // namespace filescan
