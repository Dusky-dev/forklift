// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonrequirements.hpp"
#include "pythonrules.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QStringDecoder>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MAX_FILE     = 4 * 1024 * 1024;
constexpr qsizetype MAX_FILES = 50;

QString textOf(const QString& path) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const auto data = file.read(MAX_FILE);
    // PowerShell writes UTF-16 for `pip freeze > requirements.txt`
    return QStringDecoder(QStringConverter::encodingForData(data).value_or(QStringConverter::Utf8)).decode(data);
}

struct Source {
    QString path;
    bool limitOnly = false;
};

}  // namespace

namespace python {

QList<PythonListed> requirementsIn(const QString& project, const QStringList& files, const QString& version) {
    static const QRegularExpression comment(uR"((?:^|\s)#.*$)"_s);
    static const QRegularExpression option(uR"(\s--?[A-Za-z].*$)"_s);
    static const QRegularExpression other(uR"(^(-r|--requirement|-c|--constraint)(?:\s*=\s*|\s+|(?<=^-[rc]))(.+)$)"_s);
    static const QRegularExpression versions(u"^(?:===|~=|==|!=|<=|>=|<|>)"_s);
    const auto here = environment(QString(version).remove(u't'));
    const QDir folder(project);
    QList<Source> open;
    for (const auto& file : files) {
        open << Source{.path = folder.filePath(file)};
    }
    QList<PythonListed> found;
    QSet<QString> seen;
    while (!open.isEmpty() && seen.size() < MAX_FILES) {
        const auto source = open.takeFirst();
        const auto real   = QFileInfo(source.path).canonicalFilePath();
        if (real.isEmpty() || seen.contains(real)) {
            continue;
        }
        seen.insert(real);
        auto text = textOf(real);
        text.replace("\r\n"_L1, "\n"_L1).replace("\\\n"_L1, " "_L1);
        for (auto line : text.split(u'\n')) {
            line = line.remove(comment).trimmed();
            if (const auto match = other.match(line); match.hasMatch()) {
                // named as seen from the file it is in
                auto path = match.captured(2).trimmed();
                path.remove(u'"').remove(u'\'');
                open << Source{.path = QDir(QFileInfo(source.path).path()).filePath(path), .limitOnly = source.limitOnly || match.captured(1) == "-c"_L1 || match.captured(1) == "--constraint"_L1};
                continue;
            }
            if (line.startsWith(u'-')) {
                continue;
            }
            const auto entry = parseRequirement(line.remove(option));
            // neither a link nor a file, which can look like a name
            const bool readable = entry && (entry->specifier.isEmpty() ? !entry->name.endsWith(".whl"_L1) && !entry->name.endsWith(".zip"_L1) && !entry->name.endsWith(".gz"_L1)
                                                                       : versions.match(entry->specifier).hasMatch());
            if (!readable || !applies(entry->marker, here)) {
                continue;
            }
            PythonListed listed{.id = entry->key, .name = entry->name, .wanted = QString(entry->specifier).remove(u' '), .file = folder.relativeFilePath(QDir::cleanPath(source.path)), .version = {}, .limitOnly = source.limitOnly};
            if (!found.contains(listed)) {
                found << listed;
            }
        }
    }
    return found;
}

}  // namespace python
