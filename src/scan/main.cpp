// SPDX-License-Identifier: GPL-3.0-or-later
//
// forklift-scan: prints what a reviewer should look at in an AUR package.
// Reads files only, nothing from the package is executed.
#include "aurbuild.hpp"
#include "filescan.hpp"
#include "pkgscan.hpp"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTextStream>

#include <backward.hpp>

using namespace Qt::StringLiterals;

namespace {

constexpr int EXIT_UNREADABLE = 3;

}  // namespace

int main(int argc, char** argv) {
    const backward::SignalHandling signalHandling;
    const QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(u"forklift-scan"_s);
    QCoreApplication::setApplicationVersion(u"" PI_VERSION ""_s);

    // paru calls it like makepkg then, so none of its own options apply
    if (qEnvironmentVariableIsSet(aurbuild::FOLDER_VARIABLE)) {
        return aurbuild::runMakepkg(QCoreApplication::arguments().sliced(1));
    }

    QCommandLineParser parser;
    parser.setApplicationDescription(
        u"Lists the parts of an AUR package that deserve a closer look.\n"
        "This is a reading aid: no findings does not mean the package is safe.\n\n"
        "Exit status: 0 nothing or notes only, 1 warnings, 2 dangerous patterns, 3 could not read the package."_s);
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption json(u"json"_s, u"Print the result as JSON."_s);
    const QCommandLineOption srcinfoOption(u"srcinfo"_s, u"The .SRCINFO to read sources from (default: .SRCINFO next to the PKGBUILD)."_s, u"file"_s);
    const QCommandLineOption since(u"since"_s, u"Compare with an older version of the package in this directory, and mark what is new."_s, u"directory"_s);
    const QCommandLineOption finished(u"finished"_s, u"Scan this package, program, AppImage or folder for known malware with ClamAV instead."_s, u"path"_s);
    parser.addOptions({json, srcinfoOption, since, finished});
    parser.addPositionalArgument(u"path"_s, u"A PKGBUILD or the directory that contains it."_s, u"[path]"_s);
    parser.process(app);

    QTextStream out(stdout);
    QTextStream err(stderr);

    if (parser.isSet(finished)) {
        const auto report = filescan::scan(parser.value(finished));
        for (const auto& hit : report.hits) {
            out << "[DANGER] " << hit << '\n';
        }
        if (!report.note.isEmpty()) {
            out << report.note << '\n';
        } else if (report.hits.isEmpty()) {
            out << "No known malware was found.\n";
        }
        return !report.hits.isEmpty() ? 2 : report.scanned ? 0 : EXIT_UNREADABLE;
    }

    const auto args = parser.positionalArguments();
    QFileInfo target(args.isEmpty() ? u"."_s : args.first());
    if (target.isDir()) {
        target = QFileInfo(QDir(target.absoluteFilePath()), u"PKGBUILD"_s);
    }
    const auto pkgbuild = pkgscan::readText(target.absoluteFilePath());
    const auto srcinfoPath = parser.isSet(srcinfoOption) ? parser.value(srcinfoOption) : target.absoluteDir().filePath(u".SRCINFO"_s);
    const auto srcinfo  = pkgscan::readText(srcinfoPath);
    if (!pkgbuild || (!srcinfo && parser.isSet(srcinfoOption))) {
        err << "forklift-scan: cannot read " << (pkgbuild ? srcinfoPath : target.filePath()) << '\n';
        return EXIT_UNREADABLE;
    }

    auto files     = pkgscan::readRecipe(target.absoluteDir(), *pkgbuild, srcinfo.value_or(QString()));
    auto& analysis = files.analysis;
    if (parser.isSet(since)) {
        const QDir old(parser.value(since));
        const auto before = pkgscan::readText(old.filePath(u"PKGBUILD"_s));
        if (!before) {
            err << "forklift-scan: cannot read " << old.filePath(u"PKGBUILD"_s) << '\n';
            return EXIT_UNREADABLE;
        }
        const auto changes = pkgscan::compareRecipes(
            pkgscan::readRecipe(old, *before, pkgscan::readText(old.filePath(u".SRCINFO"_s)).value_or(QString())), files);
        analysis.findings += changes;
        pkgscan::sort(analysis.findings);
    }

    if (parser.isSet(json)) {
        QJsonArray findings;
        for (const auto& finding : std::as_const(analysis.findings)) {
            findings << pkgscan::toJson(finding);
        }
        const QJsonObject root{
            {u"findings"_s, findings},
            {u"hosts"_s, QJsonArray::fromStringList(analysis.hosts)},
            {u"files"_s, QJsonArray::fromStringList(analysis.localFiles)},
            {u"unreadable"_s, QJsonArray::fromStringList(files.unreadable)},
        };
        out << QJsonDocument(root).toJson(QJsonDocument::Indented);
    } else {
        for (const auto& finding : std::as_const(analysis.findings)) {
            out << '[' << pkgscan::severityName(finding.severity).toUpper() << (finding.fresh ? ", NEW] " : "] ") << finding.title << '\n';
            if (finding.line > 0) {
                out << "    " << finding.file << ':' << finding.line << "  " << finding.excerpt << '\n';
            }
            out << "    " << finding.detail << '\n';
        }
        if (!analysis.hosts.isEmpty()) {
            out << "Downloads from: " << analysis.hosts.join(u", "_s) << '\n';
        }
        if (analysis.findings.isEmpty()) {
            out << "Nothing flagged. That does not make the package safe: read the PKGBUILD.\n";
        }
    }

    // findings are sorted most severe first, and the severities are the exit codes 0 to 2
    return analysis.findings.isEmpty() ? 0 : static_cast<int>(analysis.findings.first().severity);
}
