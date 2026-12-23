// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonimports.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

constexpr qint64 MAX_SOURCE   = 4 * 1024 * 1024;
constexpr qint64 MAX_NOTEBOOK = 64 * 1024 * 1024;  // they hold pictures
constexpr int MAX_ENTRIES     = 500'000;           // files and folders to look at

/// The statements of some code, one per line, without comments and with all strings empty.
QByteArray statementsOf(const QByteArray& source) {
    QByteArray plain;
    plain.reserve(source.size());
    qsizetype depth = 0;  // of brackets, in which a statement goes on
    for (qsizetype i = 0; i < source.size(); ++i) {
        const char c = source.at(i);
        if (c == '#') {
            const auto end = source.indexOf('\n', i);
            i              = (end < 0 ? source.size() : end) - 1;
        } else if (c == '"' || c == '\'') {
            const bool block = source.size() > i + 2 && source.at(i + 1) == c && source.at(i + 2) == c;
            for (i += block ? 3 : 1; i < source.size(); ++i) {
                const char at = source.at(i);
                if (at == '\\') {
                    ++i;
                } else if (!block && (at == c || at == '\n')) {
                    i -= at == '\n' ? 1 : 0;  // it was not a string after all
                    break;
                } else if (block && at == c && source.size() > i + 2 && source.at(i + 1) == c && source.at(i + 2) == c) {
                    i += 2;
                    break;
                }
            }
            plain += "''";
        } else if (c == '\\' && i + 1 < source.size() && (source.at(i + 1) == '\n' || source.at(i + 1) == '\r')) {
            i += source.at(i + 1) == '\r' && i + 2 < source.size() && source.at(i + 2) == '\n' ? 2 : 1;
            plain += ' ';
        } else if (c == '\n' || c == '\r' || c == ';') {
            plain += depth > 0 ? ' ' : '\n';
        } else {
            depth += c == '(' || c == '[' || c == '{' ? 1 : 0;
            depth -= depth > 0 && (c == ')' || c == ']' || c == '}') ? 1 : 0;
            plain += c;
        }
    }
    return plain;
}

/// The names in "a as b, c", without what they are called here.
QStringList namesIn(QString list) {
    static const QRegularExpression name(u"^[^\\W\\d]\\w*(?:\\.\\w+)*$|^\\*$"_s);
    QStringList names;
    for (const auto& part : list.remove(u'(').remove(u')').split(u',')) {
        if (const auto first = part.simplified().section(u' ', 0, 0); name.match(first).hasMatch()) {
            names << first;
        }
    }
    return names;
}

/// Whether the text says which packages the file wants, as in PEP 723. It then runs with those alone.
bool hasOwnRequirements(const QByteArray& source) {
    return source.contains("\n# /// script") || source.startsWith("# /// script");
}

bool isEnvironment(const QString& folder) {
    return QFileInfo::exists(folder + "/pyvenv.cfg"_L1) || QFileInfo::exists(folder + "/conda-meta"_L1);
}

python::CodeFile readFile(const QFileInfo& info) {
    python::CodeFile read{.modified = info.lastModified(), .size = info.size(), .imports = {}};
    const auto suffix   = info.suffix().toLower();
    const bool notebook = suffix == "ipynb"_L1;
    QFile file(info.filePath());
    if (info.size() > (notebook ? MAX_NOTEBOOK : MAX_SOURCE) || !file.open(QIODevice::ReadOnly)) {
        return read;
    }
    if (suffix.isEmpty()) {
        const auto first = file.peek(256);
        if (!first.startsWith("#!") || !first.left(first.indexOf('\n')).contains("python")) {
            return read;
        }
    }
    const auto source = file.readAll();
    read.python       = true;
    read.apart        = !notebook && hasOwnRequirements(source);
    read.imports      = notebook ? python::importsInNotebook(source) : python::importsIn(source);
    return read;
}

}  // namespace

namespace python {

QStringList importsIn(const QByteArray& source) {
    // also after "try:" and the like; "lazy" is from PEP 810
    static const QRegularExpression statement(u"^(?:[^\\n]*:)?[ \\t]*(?:lazy[ \\t]+)?(?:import[ \\t]+([^\\n]+)|from[ \\t]+([\\w.]+)[ \\t]+import[ \\t]*([ \\t(*][^\\n]*))$"_s,
        QRegularExpression::MultilineOption);
    QStringList imports;
    if (!source.contains("import")) {
        return imports;
    }
    for (const auto& match : statement.globalMatch(QString::fromUtf8(statementsOf(source)))) {
        if (match.hasCaptured(1)) {
            imports << namesIn(match.captured(1));
        } else if (const auto module = match.captured(2); !module.startsWith(u'.')) {
            for (const auto& name : namesIn(match.captured(3))) {
                imports << (name == "*"_L1 ? module : module + u'.' + name);
            }
        }
    }
    imports.removeAll(u"*"_s);
    imports.removeDuplicates();
    return imports;
}

QStringList importsInNotebook(const QByteArray& notebook) {
    QStringList imports;
    for (const auto& entry : QJsonDocument::fromJson(notebook).object().value("cells"_L1).toArray()) {
        const auto cell = entry.toObject();
        if (cell.value("cell_type"_L1).toString() != "code"_L1) {
            continue;
        }
        const auto source = cell.value("source"_L1);
        auto text         = source.toString();
        for (const auto& line : source.toArray()) {
            text += line.toString();
        }
        auto lines = text.split(u'\n');
        // commands of the notebook, which are not Python
        lines.removeIf([](const QString& line) { return line.trimmed().startsWith(u'%') || line.trimmed().startsWith(u'!'); });
        imports << importsIn(lines.join(u'\n').toUtf8());
    }
    imports.removeDuplicates();
    return imports;
}

Code readCode(const QStringList& folders, const Code& before, const std::function<bool()>& stopped) {
    static const QSet<QString> SKIPPED{u"node_modules"_s, u"__pycache__"_s, u"site-packages"_s, u"dist-packages"_s};
    Code code;
    QList<std::pair<QString, bool>> open;  // and whether the project has an environment of its own
    for (const auto& folder : folders) {
        if (const auto real = QFileInfo(folder).canonicalFilePath(); !real.isEmpty()) {
            open.emplaceBack(real, false);
        }
    }
    QSet<QString> seen;
    int entries = 0;
    while (!open.isEmpty() && !stopped()) {
        auto [folder, apart] = open.takeLast();
        if (seen.contains(folder)) {
            continue;  // one of the folders is in another
        }
        seen.insert(folder);
        QStringList below;
        for (const auto& info : QDir(folder).entryInfoList(QDir::Dirs | QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
            if (++entries > MAX_ENTRIES) {
                code.complete = false;
                return code;
            }
            const auto name = info.fileName();
            if (info.isDir()) {
                if (isEnvironment(info.filePath())) {
                    apart = true;
                } else if (!name.startsWith(u'.') && !SKIPPED.contains(name)) {
                    below << info.filePath();
                }
                continue;
            }
            const auto suffix = info.suffix().toLower();
            if (name.startsWith(u'.') || !(suffix.isEmpty() || suffix == "py"_L1 || suffix == "pyw"_L1 || suffix == "ipynb"_L1)) {
                continue;
            }
            const auto old = before.files.constFind(info.filePath());
            const bool same = old != before.files.constEnd() && old->size == info.size() && old->modified == info.lastModified();
            code.files.insert(info.filePath(), same ? *old : readFile(info));
        }
        for (const auto& path : std::as_const(below)) {
            open.emplaceBack(path, apart);
        }
        if (apart) {
            code.apart.insert(folder);
        }
    }
    return code;
}

}  // namespace python
