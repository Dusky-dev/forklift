// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonrules.hpp"

#include <QList>
#include <QRegularExpression>
#include <QSysInfo>

#include <algorithm>
#include <compare>
#include <limits>
#include <tuple>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

/// Numbers of a version. Its parts are put in the order PEP 440 gives them.
struct Version {
    static constexpr qint64 LOWEST  = std::numeric_limits<qint64>::min();
    static constexpr qint64 HIGHEST = std::numeric_limits<qint64>::max();

    qint64 epoch = 0;
    QList<qint64> release;  ///< without zeros at the end
    int preKind    = 3;     ///< 0 for a development release of a final one, 1 a, 2 b, 3 rc, 4 final
    qint64 pre     = 0;
    qint64 post    = LOWEST;
    qint64 dev     = HIGHEST;
    QStringList local;
    qsizetype written = 0;  ///< how many numbers `release` was written with

    bool preRelease() const { return preKind < 4 || dev != HIGHEST; }
    bool sameRelease(const Version& other) const { return epoch == other.epoch && release == other.release; }
};

std::strong_ordering compareLocal(const QStringList& a, const QStringList& b) {
    for (qsizetype i = 0; i < std::min(a.size(), b.size()); ++i) {
        bool numberA   = false;
        bool numberB   = false;
        const auto one = a.at(i).toLongLong(&numberA);
        const auto two = b.at(i).toLongLong(&numberB);
        // a number is newer than a word
        const auto order = numberA && numberB ? one <=> two : numberA != numberB ? numberA <=> numberB : a.at(i).compare(b.at(i)) <=> 0;
        if (order != 0) {
            return order;
        }
    }
    return a.size() <=> b.size();
}

std::strong_ordering operator<=>(const Version& a, const Version& b) {
    if (const auto order = a.epoch <=> b.epoch; order != 0) {
        return order;
    }
    if (const auto order = std::lexicographical_compare_three_way(a.release.begin(), a.release.end(), b.release.begin(), b.release.end()); order != 0) {
        return order;
    }
    if (const auto order = std::tie(a.preKind, a.pre, a.post, a.dev) <=> std::tie(b.preKind, b.pre, b.post, b.dev); order != 0) {
        return order;
    }
    return compareLocal(a.local, b.local);
}

std::optional<Version> parseVersion(const QString& text) {
    static const QRegularExpression pattern(
        uR"(^\s*v?(?:(\d+)!)?(\d+(?:\.\d+)*)(?:[-_.]?(alpha|a|beta|b|preview|pre|c|rc)[-_.]?(\d*))?(?:-(\d+)|[-_.]?(post|rev|r)[-_.]?(\d*))?(?:[-_.]?(dev)[-_.]?(\d*))?(?:\+([a-z0-9]+(?:[-_.][a-z0-9]+)*))?\s*$)"_s,
        QRegularExpression::CaseInsensitiveOption);
    const auto match = pattern.match(text);
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    bool good         = true;
    const auto number = [&good](const QString& digits) {
        bool fits        = true;
        const auto value = digits.isEmpty() ? 0 : digits.toLongLong(&fits);
        good             = good && fits;
        return value;
    };
    Version version;
    version.epoch = number(match.captured(1));
    for (const auto& part : match.captured(2).split(u'.')) {
        version.release << number(part);
    }
    version.written = version.release.size();
    while (version.release.size() > 1 && version.release.constLast() == 0) {
        version.release.removeLast();
    }
    const bool post = match.hasCaptured(5) || match.hasCaptured(6);
    const bool dev  = match.hasCaptured(8);
    if (const auto kind = match.captured(3).toLower(); !kind.isEmpty()) {
        version.preKind = kind.startsWith(u'a') ? 1 : kind.startsWith(u'b') ? 2 : 3;
        version.pre     = number(match.captured(4));
    } else {
        version.preKind = dev && !post ? 0 : 4;
    }
    if (post) {
        version.post = number(match.hasCaptured(5) ? match.captured(5) : match.captured(7));
    }
    if (dev) {
        version.dev = number(match.captured(9));
    }
    if (match.hasCaptured(10)) {
        static const QRegularExpression separator(u"[-_.]"_s);
        version.local = match.captured(10).toLower().split(separator);
    }
    return good ? std::optional{version} : std::nullopt;
}

/// Whether the first `count` numbers of both releases are the same.
bool samePrefix(const Version& version, const Version& prefix, qsizetype count) {
    if (version.epoch != prefix.epoch) {
        return false;
    }
    for (qsizetype i = 0; i < count; ++i) {
        if (version.release.value(i) != prefix.release.value(i)) {
            return false;
        }
    }
    return true;
}

std::optional<bool> satisfiesOne(const QString& text, const Version& version, const QString& op, QString wanted) {
    if (op == "==="_L1) {
        return text.trimmed().compare(wanted, Qt::CaseInsensitive) == 0;
    }
    const bool prefix = wanted.endsWith(".*"_L1);
    if (prefix) {
        if (op != "=="_L1 && op != "!="_L1) {
            return std::nullopt;
        }
        wanted.chop(2);
    }
    const auto other = parseVersion(wanted);
    if (!other) {
        return std::nullopt;
    }
    Version plain = version;
    plain.local.clear();
    const auto same = [&] {
        return prefix ? samePrefix(version, *other, other->written) : (other->local.isEmpty() ? plain : version) <=> *other == 0;
    };
    if (op == "=="_L1) {
        return same();
    }
    if (op == "!="_L1) {
        return !same();
    }
    if (op == "<="_L1) {
        return plain <=> *other <= 0;
    }
    if (op == ">="_L1) {
        return plain <=> *other >= 0;
    }
    if (op == "<"_L1) {
        // "<2" is not meant to let 2.0rc1 in
        return version <=> *other < 0 && (other->preRelease() || !version.preRelease() || !version.sameRelease(*other));
    }
    if (op == ">"_L1) {
        // nor ">2" the post release of 2, or a build of it
        return version <=> *other > 0 && !(version.sameRelease(*other) && ((version.post != Version::LOWEST && other->post == Version::LOWEST) || !version.local.isEmpty()));
    }
    if (op == "~="_L1 && other->written > 1) {
        return plain <=> *other >= 0 && samePrefix(version, *other, other->written - 1);
    }
    return std::nullopt;
}

/// Reads a condition such as `python_version < "3.11" and extra == "socks"`.
class Marker {
 public:
    Marker(const QString& text, const python::Environment& environment, const QString& extra) : m_environment(environment), m_extra(extra) {
        static const QRegularExpression pattern(uR"re(\s*(?:(\()|(\))|"([^"]*)"|'([^']*)'|(===|~=|==|!=|<=|>=|<|>)|([A-Za-z_][\w.]*)))re"_s);
        qsizetype at = 0;
        const auto trimmed = text.trimmed();
        while (at < trimmed.size()) {
            const auto match = pattern.match(trimmed, at, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
            if (!match.hasMatch()) {
                m_good = false;
                return;
            }
            const bool quoted = match.hasCaptured(3) || match.hasCaptured(4);
            m_tokens << Token{.quoted = quoted, .text = quoted ? match.captured(3) + match.captured(4) : match.captured(0).trimmed()};
            at = match.capturedEnd();
        }
    }

    std::optional<bool> result() {
        const bool value = either();
        return m_good && m_at == m_tokens.size() ? std::optional{value} : std::nullopt;
    }

 private:
    struct Token {
        bool quoted = false;
        QString text;
    };

    bool take(QLatin1StringView word) {
        const bool there = m_at < m_tokens.size() && !m_tokens.at(m_at).quoted && m_tokens.at(m_at).text == word;
        m_at += there ? 1 : 0;
        return there;
    }

    Token next() {
        if (m_at >= m_tokens.size()) {
            m_good = false;
            return {};
        }
        return m_tokens.at(m_at++);
    }

    bool either() {
        bool value = both();
        while (m_good && take("or"_L1)) {
            const bool other = both();
            value            = value || other;
        }
        return value;
    }

    bool both() {
        bool value = single();
        while (m_good && take("and"_L1)) {
            const bool other = single();
            value            = value && other;
        }
        return value;
    }

    bool single() {
        if (take("("_L1)) {
            // deeper than anyone writes one, but it comes from a file
            if (++m_depth > 50) {
                m_good = false;
                return false;
            }
            const bool value = either();
            --m_depth;
            m_good = take(")"_L1) && m_good;
            return value;
        }
        const auto left = next();
        auto op         = next();
        if (op.text == "not"_L1) {
            m_good = take("in"_L1) && m_good;
            op.text = u"not in"_s;
        }
        const auto right = next();
        return m_good && compare(left, op.text, right);
    }

    QString valueOf(const Token& token) {
        if (token.quoted) {
            return token.text;
        }
        // written with a dot by very old packages
        auto name = token.text;
        name.replace(u'.', u'_');
        if (name == "extra"_L1) {
            return m_extra;
        }
        const auto found = m_environment.constFind(name == "python_implementation"_L1 ? u"platform_python_implementation"_s : name);
        if (found == m_environment.constEnd()) {
            m_good = false;
            return {};
        }
        return *found;
    }

    bool compare(const Token& leftToken, const QString& op, const Token& rightToken) {
        auto left  = valueOf(leftToken);
        auto right = valueOf(rightToken);
        if (!m_good) {
            return false;
        }
        const auto isExtra = [](const Token& token) { return !token.quoted && token.text == "extra"_L1; };
        if (isExtra(leftToken) || isExtra(rightToken)) {
            left  = python::normalized(left);
            right = python::normalized(right);
        } else if (op != "in"_L1 && op != "not in"_L1) {
            const auto version = parseVersion(left);
            if (const auto answer = version ? satisfiesOne(left, *version, op, right) : std::nullopt) {
                return *answer;
            }
        }
        if (op == "in"_L1 || op == "not in"_L1) {
            return right.contains(left) == (op == "in"_L1);
        }
        const auto order = left.compare(right);
        if (op == "=="_L1 || op == "==="_L1) {
            return order == 0;
        }
        if (op == "!="_L1) {
            return order != 0;
        }
        if (op == "<="_L1) {
            return order <= 0;
        }
        if (op == ">="_L1) {
            return order >= 0;
        }
        if (op == "<"_L1) {
            return order < 0;
        }
        if (op == ">"_L1) {
            return order > 0;
        }
        m_good = false;
        return false;
    }

    const python::Environment& m_environment;
    QString m_extra;
    QList<Token> m_tokens;
    qsizetype m_at = 0;
    int m_depth    = 0;
    bool m_good    = true;
};

}  // namespace

namespace python {

QString normalized(const QString& name) {
    static const QRegularExpression separators(u"[-_.]+"_s);
    return name.trimmed().toLower().replace(separators, u"-"_s);
}

std::optional<bool> satisfies(const QString& version, const QString& specifier) {
    static const QRegularExpression pattern(uR"(^\s*(===|~=|==|!=|<=|>=|<|>)\s*([^\s,]+)\s*$)"_s);
    const auto parsed = parseVersion(version);
    if (!parsed) {
        return std::nullopt;
    }
    bool good = true;
    for (const auto& part : specifier.split(u',', Qt::SkipEmptyParts)) {
        if (part.trimmed().isEmpty()) {
            continue;
        }
        const auto match = pattern.match(part);
        if (!match.hasMatch()) {
            return std::nullopt;
        }
        const auto answer = satisfiesOne(version, *parsed, match.captured(1), match.captured(2));
        if (!answer) {
            return std::nullopt;
        }
        good = good && *answer;
    }
    return good;
}

bool isAbove(const QString& version, const QString& specifier) {
    static const QRegularExpression pattern(uR"(^\s*(~=|==|<=|<)\s*([^\s,]+?)(?:\.\*)?\s*$)"_s);
    const auto parsed = parseVersion(version);
    for (const auto& part : specifier.split(u',', Qt::SkipEmptyParts)) {
        const auto match = pattern.match(part);
        const auto limit = match.hasMatch() ? parseVersion(match.captured(2)) : std::nullopt;
        if (parsed && limit && *parsed >= *limit && !satisfies(version, part).value_or(true)) {
            return true;
        }
    }
    return false;
}

Environment environment(const QString& version) {
    const auto full = version.count(u'.') < 2 ? version + ".0"_L1 : version;
    return {
        {u"python_version"_s, version.section(u'.', 0, 1)},
        {u"python_full_version"_s, full},
        {u"implementation_version"_s, full},
        {u"implementation_name"_s, u"cpython"_s},
        {u"platform_python_implementation"_s, u"CPython"_s},
        {u"os_name"_s, u"posix"_s},
        {u"sys_platform"_s, u"linux"_s},
        {u"platform_system"_s, u"Linux"_s},
        {u"platform_machine"_s, QSysInfo::currentCpuArchitecture() == "arm64"_L1 ? u"aarch64"_s : QSysInfo::currentCpuArchitecture()},
        {u"platform_release"_s, QSysInfo::kernelVersion()},
        {u"platform_version"_s, QString()},
    };
}

std::optional<Requirement> parseRequirement(const QString& line) {
    static const QRegularExpression pattern(
        uR"(^\s*([A-Za-z0-9](?:[\w.-]*[A-Za-z0-9])?)\s*(?:\[([^\]]*)\])?\s*(?:@\s*(\S+)|\(([^)]*)\)|([^;@(]*))\s*(?:;(.*))?$)"_s);
    const auto match = pattern.match(line);
    if (!match.hasMatch()) {
        return std::nullopt;
    }
    Requirement requirement{
        .name      = match.captured(1),
        .key       = normalized(match.captured(1)),
        .extras    = {},
        .specifier = (match.captured(4) + match.captured(5)).trimmed(),
        .marker    = match.captured(6).trimmed(),
    };
    for (const auto& extra : match.captured(2).split(u',', Qt::SkipEmptyParts)) {
        requirement.extras << normalized(extra);
    }
    return requirement;
}

bool applies(const QString& marker, const Environment& environment, const QString& extra) {
    return marker.isEmpty() || Marker(marker, environment, extra).result().value_or(true);
}

}  // namespace python
