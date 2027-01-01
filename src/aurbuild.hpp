// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

/// Stands between paru and makepkg when a package from the AUR is built.
///
/// paru works out the order and installs the results, but every makepkg it starts is this one:
/// each step runs in the sandbox, on a copy of the recipe that was reviewed. Once a package is
/// built, it is looked at from the outside before paru may go on.
///
/// Each recipe has a folder of its own below the one in FOLDER_VARIABLE:
///   work/     what the steps leave for each other, /build in the sandbox
///   sources/  the downloads, which are kept for the next try
///   out/      the finished packages, which only the step that makes them may write
///   run, built, keys.gpg   notes of this program, which the sandbox cannot write
namespace aurbuild {

/// Set for forklift-scan when it stands in for makepkg: the folder that it may use.
constexpr auto FOLDER_VARIABLE = "FORKLIFT_BUILD_FOLDER";
/// Names the run of paru. What an earlier run has built is built again, but what this one has
/// built is not: the user may want to have it installed although it was stopped.
constexpr auto RUN_VARIABLE = "FORKLIFT_BUILD_RUN";
/// "1" when finished packages are to be scanned for malware.
constexpr auto SCAN_VARIABLE = "FORKLIFT_BUILD_SCAN";

/// Start of the line about each thing that the malware scan found, for Transaction.
constexpr auto FOUND_MARK = "forklift-scan: FOUND ";
/// Start of the line that names a package with an install script that is not in its recipe.
constexpr auto UNSEEN_MARK = "forklift-scan: UNREVIEWED ";
/// Start of each line about such a script.
constexpr auto QUOTE_MARK = "  | ";

/// Runs one step, makepkg with `arguments`, for the recipe in the current folder. Its exit code,
/// or 1 when what was built has to be seen by the user first, so that paru does not install it.
int runMakepkg(const QStringList& arguments);

}  // namespace aurbuild
