// SPDX-License-Identifier: GPL-3.0-or-later
#include "pkgscan.hpp"
#include "files.hpp"

#include "pi/names.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QDirListing>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <array>
#include <string_view>
#include <tuple>
#include <utility>

using namespace Qt::StringLiterals;

namespace pkgscan {

namespace {

constexpr auto PKGBUILD         = "PKGBUILD"_L1;
constexpr auto SOURCE           = "source"_L1;
constexpr int MAX_PER_RULE      = 5;
constexpr qsizetype MAX_EXCERPT = 160;

enum Scope : unsigned { InPkgbuild = 1U,
    InScript                       = 2U,
    Everywhere                     = InPkgbuild | InScript };

/// Only the first matching rule of a group is reported for a line.
enum Group : unsigned { NoGroup = 0U,
    Net                         = 1U,
    Decode                      = 2U };

// TOOD(vnepogodin): drop that legacy shit
QString tr(const char* text, const char* disambiguation = nullptr, int n = -1) {
    return QCoreApplication::translate("pkgscan", text, disambiguation, n);
}

/// Something at the position of a command, as opposed to an argument or a string.
#define CMD R"((?:^|[;&|({`]|\b(?:then|do|else|elif|if|while|exec|sudo|xargs|env|time|nice)\s|\bExec\s*=)\s*)"

struct Rule {
    const char* id;
    Severity severity;
    unsigned scope;
    unsigned group;
    const char* pattern;
    const char* title;
    const char* detail;
};

// Ordered so that the most specific rule of a group comes first.
constexpr std::array RULES = {
    Rule{"pipe-to-shell", Severity::Danger, Everywhere, Net,
        R"(\b(?:curl|wget|fetch|aria2c)\b[^|#]*\|\s*(?:sudo\s+)?(?:env\s+)?(?:(?:ba|z|da|k|fi)?sh|python[0-9.]*|perl|ruby|node)\b)"
        R"(|\b(?:ba|z|da)?sh\s+<\(\s*(?:curl|wget)\b|\b(?:ba|z|da)?sh\s+-c\s+["']?\$\(\s*(?:curl|wget)\b)"
        R"(|\b(?:source|\.)\s+<\(\s*(?:curl|wget)\b|\beval\b[^#]*\$\(\s*(?:curl|wget)\b)",
        QT_TRANSLATE_NOOP("pkgscan", "Downloads a script and runs it directly"),
        QT_TRANSLATE_NOOP("pkgscan", "The downloaded code is executed without being stored or verified, so it can change at any time.")},
    Rule{"download", Severity::Warning, Everywhere, Net,
        CMD R"((?:curl|wget|aria2c)\s|)" CMD R"(git\s+(?:-\S+\s+)*clone\b)",
        QT_TRANSLATE_NOOP("pkgscan", "Downloads something outside the source list"),
        QT_TRANSLATE_NOOP("pkgscan", "Only files listed in source=() are checked against a checksum. This download is not.")},
    Rule{"decode-exec", Severity::Danger, Everywhere, Decode,
        R"(\bbase64\s+(?:-d|-D|--decode)\b[^#]*\|\s*(?:sudo\s+)?(?:ba|z|da)?sh\b|\beval\b[^#]*\bbase64\b|\bxxd\s+-r\b[^#]*\|\s*(?:ba|z|da)?sh\b)",
        QT_TRANSLATE_NOOP("pkgscan", "Decodes hidden text and runs it"),
        QT_TRANSLATE_NOOP("pkgscan", "Encoding a command before running it has no purpose other than hiding what it does.")},
    Rule{"decode", Severity::Warning, Everywhere, Decode,
        R"(\bbase64\s+(?:-d|-D|--decode)\b|\bopenssl\s+enc\s+-d\b|\bxxd\s+-r\b)",
        QT_TRANSLATE_NOOP("pkgscan", "Decodes encoded data"),
        QT_TRANSLATE_NOOP("pkgscan", "Check what the decoded data is and what happens with it.")},
    Rule{"hidden-service", Severity::Danger, Everywhere, NoGroup,
        R"(\b[a-z2-7]{16}(?:[a-z2-7]{40})?\.onion\b)",
        QT_TRANSLATE_NOOP("pkgscan", "Contacts a hidden address in the Tor network"),
        QT_TRANSLATE_NOOP("pkgscan", "Nobody can tell who runs it. Malware uses such addresses to receive orders and to send stolen data.")},
    Rule{"computed-command", Severity::Warning, Everywhere, NoGroup,
        CMD R"(["']?\$(?:\w+|\{\w+\})["']*\$(?:\w+|\{\w+\})["']?(?:\s|$|\$))",
        QT_TRANSLATE_NOOP("pkgscan", "Runs a command that is put together from variables"),
        QT_TRANSLATE_NOOP("pkgscan", "Look up what the variables hold. Splitting a command over several of them hides what runs.")},
    Rule{"reverse-shell", Severity::Danger, Everywhere, NoGroup,
        R"(/dev/(?:tcp|udp)/|\b(?:nc|ncat|netcat)\b[^#]*\s-[a-zA-Z]*e\b|\bsocat\b[^#]*\bexec:|\bbash\s+-i\s*>&)",
        QT_TRANSLATE_NOOP("pkgscan", "Opens a network connection from the shell"),
        QT_TRANSLATE_NOOP("pkgscan", "This is how remote-control backdoors are started. A build or install script has no reason to do this.")},
    Rule{"credentials", Severity::Danger, Everywhere, NoGroup,
        R"(\.ssh/|\bid_(?:rsa|ed25519|ecdsa)\b|\.gnupg\b|/etc/shadow\b|\.aws/credentials|\.mozilla/|cookies\.sqlite|logins\.json|Login Data)"
        R"(|\.config/(?:google-chrome|chromium|BraveSoftware|discord)|wallet\.dat|\.kube/config|\.netrc\b|\.git-credentials|\.local/share/keyrings)",
        QT_TRANSLATE_NOOP("pkgscan", "Accesses keys, passwords or browser data"),
        QT_TRANSLATE_NOOP("pkgscan", "These files hold your logins. Building or installing a package never needs them.")},
    Rule{"root-access", Severity::Danger, Everywhere, NoGroup,
        R"(/etc/sudoers|\bvisudo\b|/etc/polkit-1/rules\.d|/etc/ld\.so\.preload|/etc/pam\.d)",
        QT_TRANSLATE_NOOP("pkgscan", "Changes who may become administrator"),
        QT_TRANSLATE_NOOP("pkgscan", "Editing sudo, polkit, PAM or the library preload list can give lasting, silent root access.")},
    Rule{"destructive", Severity::Danger, Everywhere, NoGroup,
        CMD R"(rm\s+(?:-\S+\s+)*["']?(?:/|~|\$HOME|\$\{HOME\})["']?/?\*?(?:\s|$))",
        QT_TRANSLATE_NOOP("pkgscan", "Deletes a whole directory tree"),
        QT_TRANSLATE_NOOP("pkgscan", "This removes the root or home directory.")},
    Rule{"obfuscated-escapes", Severity::Warning, Everywhere, NoGroup,
        R"((?:\\x[0-9a-fA-F]{2}){8,}|(?:\\[0-7]{3}){8,})",
        QT_TRANSLATE_NOOP("pkgscan", "Contains text hidden as escape codes"),
        QT_TRANSLATE_NOOP("pkgscan", "Readable scripts do not need to spell out text byte by byte.")},
    Rule{"eval", Severity::Warning, Everywhere, NoGroup,
        CMD R"(eval\s)",
        QT_TRANSLATE_NOOP("pkgscan", "Runs text that is put together at run time"),
        QT_TRANSLATE_NOOP("pkgscan", "With eval the command that really runs is not visible in the script. Check where its input comes from.")},
    Rule{"privilege", Severity::Warning, InPkgbuild, NoGroup,
        CMD R"((?:sudo|doas|pkexec)\s|)" CMD R"(su\s+(?:-\S*\s+)*\S)",
        QT_TRANSLATE_NOOP("pkgscan", "Asks for administrator rights while building"),
        QT_TRANSLATE_NOOP("pkgscan", "A build runs as your user and must not need root.")},
    Rule{"home", Severity::Warning, Everywhere, NoGroup,
        R"((?<![A-Za-z0-9_])(?:\$HOME\b|\$\{HOME\}|~/)|(?<![A-Za-z0-9_.-])/home/|/root/)",
        QT_TRANSLATE_NOOP("pkgscan", "Touches a home directory"),
        QT_TRANSLATE_NOOP("pkgscan", "Packages install into system directories. Check what is read from or written to the home directory.")},
    Rule{"autostart", Severity::Warning, Everywhere, NoGroup,
        R"(\bcrontab\b|/etc/cron|\.config/autostart|/etc/xdg/autostart|\.(?:bashrc|zshrc|bash_profile|zprofile|profile)\b|/etc/systemd/system/|\.config/systemd/user|/etc/profile\.d|\bLD_PRELOAD=)",
        QT_TRANSLATE_NOOP("pkgscan", "Sets something up to run automatically"),
        QT_TRANSLATE_NOOP("pkgscan", "Cron jobs, autostart entries and shell start-up files keep running after the installation.")},
    Rule{"service", Severity::Warning, Everywhere, NoGroup,
        CMD R"(systemctl\s+(?:-\S+\s+)*(?:enable|start|restart|mask|unmask)\b)",
        QT_TRANSLATE_NOOP("pkgscan", "Enables or starts a service"),
        QT_TRANSLATE_NOOP("pkgscan", "Packages should leave it to you to enable their services.")},
    Rule{"setuid", Severity::Warning, Everywhere, NoGroup,
        CMD R"(chmod\s+(?:-\S+\s+)*(?:[4267][0-7]{3}\b|[ugoa]*\+[rwxX]*s))" "|" CMD R"(setcap\s)",
        QT_TRANSLATE_NOOP("pkgscan", "Gives a program elevated rights"),
        QT_TRANSLATE_NOOP("pkgscan", "A setuid bit or capability lets the program act with more rights than the user who starts it.")},
    Rule{"tls-off", Severity::Warning, Everywhere, NoGroup,
        R"(--no-check-certificate|\bcurl\b[^#|;]*\s(?:-[a-zA-Z]*k[a-zA-Z]*|--insecure)(?:\s|$)|GIT_SSL_NO_VERIFY|sslVerify\s*=?\s*false|NODE_TLS_REJECT_UNAUTHORIZED)",
        QT_TRANSLATE_NOOP("pkgscan", "Turns off the check of the server's identity"),
        QT_TRANSLATE_NOOP("pkgscan", "Without certificate checks anybody on the network can replace the download.")},
    Rule{"system-state", Severity::Warning, InPkgbuild, NoGroup,
        CMD R"((?:modprobe|insmod|iptables|nft|chattr|mount|sysctl|useradd|usermod|passwd|groupadd|pacman|systemd-run)\s)",
        QT_TRANSLATE_NOOP("pkgscan", "Changes the system while building"),
        QT_TRANSLATE_NOOP("pkgscan", "A build only creates files inside its own directory.")},
    Rule{"inline-script", Severity::Info, Everywhere, NoGroup,
        CMD R"((?:python[0-9.]*|perl|ruby|node)\s+(?:-\S+\s+)*-[ce]\s)",
        QT_TRANSLATE_NOOP("pkgscan", "Runs an inline script in another language"),
        QT_TRANSLATE_NOOP("pkgscan", "Read the embedded code as carefully as the rest.")},
};

/// Findings that do not come from a line rule.
constexpr std::array OTHER_IDS = {"encoded-blob", "top-level-command", "system-write", "dynamic-source", "ip-host",
    "throwaway-host", "vcs-unpinned", "no-checksum", "weak-checksum", "srcinfo-mismatch",
    "known-malware", "hidden-command", "package-fetch"};
constexpr std::size_t KINDS = RULES.size() + OTHER_IDS.size();

constexpr const char* idOf(std::size_t kind) {
    return kind < RULES.size() ? RULES.at(kind).id : OTHER_IDS.at(kind - RULES.size());
}

consteval std::size_t kind(std::string_view id) {
    for (std::size_t k = 0; k < KINDS; ++k) {
        if (id == idOf(k)) {
            return k;
        }
    }
    throw "unknown finding id";
}

const std::array<QRegularExpression, RULES.size()>& compiledRules() {
    static const auto rules = [] {
        std::array<QRegularExpression, RULES.size()> out;
        std::ranges::transform(RULES, out.begin(), [](const Rule& rule) { return QRegularExpression(QLatin1StringView(rule.pattern)); });
        return out;
    }();
    return rules;
}

QString excerptOf(QStringView raw) {
    const auto text = raw.trimmed();
    return text.size() > MAX_EXCERPT ? text.first(MAX_EXCERPT - 3).toString() + u'…' : text.toString();
}

/// Collects findings for one file, at most MAX_PER_RULE of each kind.
class Report {
 public:
    Report(QList<Finding>& out, QString file) : m_out(out), m_file(std::move(file)) { }

    void operator()(std::size_t kind, Severity severity, int line, const QString& title, const QString& detail, QStringView excerpt) {
        if (++m_hits.at(kind) <= MAX_PER_RULE) {
            m_out << Finding{QString::fromLatin1(idOf(kind)), severity, m_file, line, title, detail, excerptOf(excerpt)};
        }
    }

 private:
    QList<Finding>& m_out;
    QString m_file;
    std::array<int, KINDS> m_hits{};
};

/// Cuts an unquoted trailing comment. Quotes are tracked per line only.
QStringView stripComment(QStringView line) {
    bool single = false;
    bool dbl    = false;
    for (qsizetype i = 0; i < line.size(); ++i) {
        const auto c = line.at(i);
        if (c == u'\\' && !single) {
            ++i;
        } else if (c == u'\'' && !dbl) {
            single = !single;
        } else if (c == u'"' && !single) {
            dbl = !dbl;
        } else if (c == u'#' && !single && !dbl && (i == 0 || line.at(i - 1).isSpace())) {
            return line.first(i);
        }
    }
    return line;
}

/// A long run of base64 characters that is not a hexadecimal checksum.
bool hasEncodedBlob(const QString& code) {
    static const QRegularExpression blob(u"[A-Za-z0-9+/]{160,}={0,2}"_s);
    const auto isHex = [](QChar c) { return c.isDigit() || (c.toLower() >= u'a' && c.toLower() <= u'f'); };
    for (const auto& match : blob.globalMatch(code)) {
        const auto text = match.capturedView();
        // paths and URLs are long runs of the same alphabet, real base64 rarely has many slashes
        if (!std::ranges::all_of(text, isHex) && text.count(u'/') < text.size() / 12) {
            return true;
        }
    }
    return false;
}

/// Packages that were published for attacks on the AUR, in June 2026 and before.
/// From https://github.com/lenucksi/aur-malware-check and the incident notes of traur.
bool namesKnownMalware(const QString& code) {
    static const QRegularExpression names(u"(?<![\\w-])(?:atomic-lockfile|js-digest|lockfile-js|nextfile-js|crypto-javascript)(?![\\w-])"_s);
    return names.match(code).hasMatch();
}

/// Undoes the ways to spell a command so that a search for it finds nothing: b''u''n, n\pm,
/// $'\x62un' and ${IFS} in place of a space. Nothing when the line has none of them.
std::optional<QString> unhide(const QString& code) {
    static const QRegularExpression ansi(uR"(\$'((?:[^'\\]|\\.)*)')"_s);
    static const QRegularExpression escape(uR"(\\(?:x([0-9a-fA-F]{1,2})|u([0-9a-fA-F]{1,4})|([0-7]{1,3})))"_s);
    static const QRegularExpression separator(uR"((?<=[A-Za-z0-9'"])\$(?:\{IFS[^}]*\}|IFS(?![A-Za-z0-9_]))(?:\$[0-9@*])?(?=[A-Za-z0-9_'"$/.@-]))"_s);
    static const QRegularExpression word(uR"([A-Za-z0-9'"\\]+)"_s);
    static const QRegularExpression splitWord(uR"([A-Za-z0-9]['"\\]+[A-Za-z0-9])"_s);
    static const QSet<QString> tools{u"npm"_s, u"npx"_s, u"pnpm"_s, u"yarn"_s, u"bun"_s, u"bunx"_s, u"node"_s, u"pip"_s, u"pip3"_s, u"curl"_s, u"wget"_s,
        u"bash"_s, u"sh"_s, u"zsh"_s, u"dash"_s, u"python"_s, u"python3"_s, u"perl"_s, u"ruby"_s, u"eval"_s, u"exec"_s, u"source"_s, u"base64"_s, u"xxd"_s,
        u"openssl"_s, u"nc"_s, u"ncat"_s, u"socat"_s, u"sudo"_s, u"git"_s, u"systemctl"_s, u"crontab"_s, u"chmod"_s};

    bool hidden = false;
    // replaces the matches for which `with` knows a text
    const auto replace = [&hidden](const QString& text, const QRegularExpression& pattern, const auto& with) {
        QString out;
        qsizetype last = 0;
        for (const auto& match : pattern.globalMatch(text)) {
            if (const std::optional<QString> plain = with(match)) {
                out += QStringView(text).sliced(last, match.capturedStart() - last);
                out += *plain;
                last   = match.capturedEnd();
                hidden = true;
            }
        }
        return out + QStringView(text).sliced(last);
    };
    auto text = replace(code, ansi, [](const QRegularExpressionMatch& match) -> std::optional<QString> {
        const auto body = match.captured(1);
        QString out;
        qsizetype last = 0;
        bool letters   = false;
        for (const auto& found : escape.globalMatch(body)) {
            const int group = found.lastCapturedIndex();
            const QChar c(static_cast<char16_t>(found.capturedView(group).toUInt(nullptr, group == 3 ? 8 : 16)));
            letters = letters || (c.unicode() < 0x80 && c.isLetter());
            out += QStringView(body).sliced(last, found.capturedStart() - last);
            out += c;
            last = found.capturedEnd();
        }
        out += QStringView(body).sliced(last);
        // line breaks and colours are what this quoting is for, letters are not
        return letters ? std::optional(out) : std::nullopt;
    });
    text = replace(text, separator, [](const QRegularExpressionMatch&) { return std::optional(u" "_s); });
    text = replace(text, word, [](const QRegularExpressionMatch& match) -> std::optional<QString> {
        auto plain = match.captured();
        if (!splitWord.match(plain).hasMatch()) {
            return std::nullopt;
        }
        plain.removeIf([](QChar c) { return c == u'\'' || c == u'"' || c == u'\\'; });
        return tools.contains(plain) ? std::optional(plain) : std::nullopt;
    });
    return hidden ? std::optional(text) : std::nullopt;
}

struct PackageFetch {
    bool any  = false;  ///< a package manager installs or runs something
    bool only = true;   ///< it runs tools that the project most likely brought itself, as npx does
    QStringList names;  ///< what it is told to install by name
};

/// Finds calls like "npm install name", "bun add name" or "pip install name". What such a
/// package manager downloads runs its own scripts and is on no source list.
PackageFetch packageFetch(const QString& code) {
    static const QRegularExpression call(QStringLiteral(
        R"((?:^|[;&|({`]|\b(?:then|do|else|exec|sudo|env|time|nice|command)\s|\bExec\s*=|\s-l?c\s+["'])\s*(?:[A-Za-z_]\w*=\S*\s+)*(?:/\S*/)?)"
        R"((?:(?:npm|pnpm|bun)\s+(?:-\S+\s+)*(?:install|i|add|dlx)|(?:npm\s+exec|bun\s+x)|yarn\s+(?:global\s+)?(?:add|dlx)|npx|pnpx|bunx)"
        R"(|(?:python[0-9.]*\s+-m\s+|uv\s+)?pip[0-9.]*\s+install|(?:pipx|gem|cargo|go|uv\s+tool)\s+install)(?=[\s;&|"')]|$)([^;|&)`]*))"));
    // options that take the next word with them
    static const QSet<QString> valued{u"--cache"_s, u"--prefix"_s, u"--loglevel"_s, u"--registry"_s, u"-C"_s, u"--root"_s, u"--target"_s, u"-t"_s, u"-r"_s,
        u"--requirement"_s, u"-c"_s, u"--constraint"_s, u"--python"_s, u"--find-links"_s, u"-f"_s, u"--index-url"_s, u"--path"_s, u"--features"_s, u"-F"_s,
        u"--jobs"_s, u"-j"_s, u"--target-dir"_s, u"--profile"_s, u"--omit"_s, u"--include"_s, u"--userconfig"_s, u"--cwd"_s, u"--config"_s, u"--bin"_s,
        u"--install-dir"_s, u"--bindir"_s, u"--ldflags"_s, u"-ldflags"_s, u"-tags"_s, u"-o"_s, u"--filter"_s, u"--index-strategy"_s, u"--workspace"_s, u"-w"_s};
    static const QRegularExpression name(uR"(^(?:@[\w.-]+/)?[A-Za-z][\w.-]*(?:/[\w.-]+)*(?:\[[\w,.-]*\])?(?:(?:@|[=<>~!]=)\S*)?$)"_s);
    static const QRegularExpression space(u"\\s+"_s);
    static constexpr std::array ARCHIVES = {".tgz", ".tar.gz", ".whl", ".gem", ".tar.xz", ".zip"};
    PackageFetch out;
    for (const auto& match : call.globalMatch(code)) {
        static const QRegularExpression runner(uR"(\b(?:npx|pnpx|bunx|npm\s+exec|bun\s+x)$)"_s);
        const bool runs = runner.matchView(match.capturedView().first(match.capturedStart(1) - match.capturedStart())).hasMatch();
        out.any         = true;
        auto words = match.captured(1).remove(u'"').remove(u'\'').split(space, Qt::SkipEmptyParts);
        // from files that are there already
        if (words.contains("--no-index"_L1) || (match.capturedView().contains(u"cargo") && words.contains("--path"_L1))) {
            continue;
        }
        for (qsizetype i = 0; i < words.size(); ++i) {
            const auto& word = words.at(i);
            if (word.startsWith(u'>') || word.startsWith(u'<') || word.startsWith("2>"_L1)) {
                break;
            }
            if (valued.contains(word)) {
                ++i;
            } else if (word != "PKGPATH"_L1 && name.match(word).hasMatch()
                && !std::ranges::any_of(ARCHIVES, [&word](const char* ending) { return word.endsWith(QLatin1StringView(ending)); })) {
                out.names << word;
                out.only = out.only && runs;
                if (runs) {
                    break;  // the rest is for that tool
                }
            }
        }
    }
    return out;
}

/// Reports what a line shows only once its hidden words are spelled out. Returns that spelling.
std::optional<QString> reportHidden(const QString& code, QStringView raw, int line, Report& report) {
    auto plain = unhide(code);
    if (plain) {
        report(kind("hidden-command"), Severity::Danger, line, tr("Spells a command so that it is hard to recognise"),
            tr("Without the disguise the line reads: %1").arg(excerptOf(*plain)), raw);
    }
    if (namesKnownMalware(plain.value_or(code))) {
        report(kind("known-malware"), Severity::Danger, line, tr("Names a package that is known malware"),
            tr("It was published to steal passwords and keys through hijacked AUR packages. Do not install this."), raw);
    }
    return plain;
}

/// Applies the line rules. `code` is the line with harmless parts (package directory paths) masked.
/// `plain` is the same line with its variables filled in and disguises undone, where that differs.
/// `root`: pacman runs the file as administrator.
void applyRules(const QString& code, const std::optional<QString>& plain, QStringView raw, int line, unsigned scope, bool root, Report& report) {
    unsigned taken = NoGroup;
    for (std::size_t k = 0; k < RULES.size(); ++k) {
        const auto& rule = RULES.at(k);
        const auto& expression = compiledRules().at(k);
        if ((rule.scope & scope) == 0U || (rule.group & taken) != 0U
            || !(expression.match(code).hasMatch() || (plain && expression.match(*plain).hasMatch()))) {
            continue;
        }
        taken |= rule.group;
        report(k, rule.severity, line, tr(rule.title), tr(rule.detail), raw);
    }
    if (const auto fetch = packageFetch(plain.value_or(code)); root && fetch.any) {
        report(kind("package-fetch"), Severity::Danger, line, tr("Installs more software as administrator"),
            tr("This runs a package manager as root while the package is installed. That is how AUR packages were hijacked in June 2026; pacman has dependencies for this."), raw);
    } else if (!fetch.names.isEmpty()) {
        report(kind("package-fetch"), fetch.only && (scope & InPkgbuild) != 0U ? Severity::Info : Severity::Warning, line, tr("Installs more software outside the source list"),
            tr("It downloads %1 and runs its install scripts. Nothing checks what the server sends, so make sure that the app really needs it.").arg(fetch.names.join(u", "_s)), raw);
    }
    if (hasEncodedBlob(code)) {
        report(kind("encoded-blob"), Severity::Warning, line, tr("Contains a long block of encoded data"),
            tr("Encoded blocks can hide a program or script. Check what it is decoded into."), raw);
    }
}

bool plainName(QStringView name, pi::utils::NameRules rules) {
    return std::cmp_less_equal(name.size(), rules.max_size) && pi::utils::is_plain_name(name.toUtf8(), rules);
}

// ---------------------------------------------------------------------------------------
// Sources

struct Entry {
    /// With the variables that could be resolved expanded.
    QString value;
    /// As written in the PKGBUILD, for display.
    QString raw;
    int line = 0;
};

using Arrays = QHash<QString, QList<Entry>>;

struct Sources {
    Arrays arrays;
    /// Every value assigned to `install`: a split package can set one per package.
    QStringList installs;
    QString pkgname;
};

struct Parsed {
    Sources sources;
    QHash<QString, QString> scalars;
    /// Lines that only hold array data (dependency names, checksums, ...).
    QList<bool> dataLine;
};

/// Replaces `$name` and `${name}` with known top-level values. Anything else is left alone.
QString expand(QString value, const Parsed& parsed) {
    static const QRegularExpression variable(u"\\$\\{([A-Za-z_][A-Za-z0-9_]*)\\}|\\$([A-Za-z_][A-Za-z0-9_]*)"_s);
    // ${NAME:-fallback}: an environment override, the fallback is what a normal build uses
    static const QRegularExpression fallback(u"\\$\\{[A-Za-z_][A-Za-z0-9_]*:?[-=]([^{}]*)\\}"_s);
    value.replace(fallback, u"\\1"_s);
    for (int pass = 0; pass < 8; ++pass) {
        QString out;
        qsizetype last = 0;
        bool changed   = false;
        for (const auto& match : variable.globalMatch(value)) {
            const auto name  = match.captured(match.lastCapturedIndex());
            const auto array = parsed.sources.arrays.constFind(name);
            out += QStringView(value).sliced(last, match.capturedStart() - last);
            last = match.capturedEnd();
            if (const auto scalar = parsed.scalars.constFind(name); scalar != parsed.scalars.cend()) {
                out += *scalar;
            } else if (array != parsed.sources.arrays.cend() && !array->isEmpty()) {
                out += array->first().raw;
            } else {
                out += match.capturedView();
                continue;
            }
            changed = true;
        }
        out += QStringView(value).sliced(last);
        value = out.replace(fallback, u"\\1"_s);
        if (!changed) {
            break;
        }
    }
    return value;
}

/// Reads arrays, scalars and install scriptlets from the PKGBUILD text, as far as that is possible without running it.
Parsed parse(const QString& text) {
    Parsed parsed;
    auto& arrays = parsed.sources.arrays;
    parsed.dataLine.fill(false, text.count(u'\n') + 3);

    static const QRegularExpression arrayStart(u"^[ \\t]*([A-Za-z_][A-Za-z0-9_]*)\\+?=\\("_s, QRegularExpression::MultilineOption);
    qsizetype counted = 0;
    int startLine     = 1;
    for (const auto& match : arrayStart.globalMatch(text)) {
        startLine += static_cast<int>(QStringView(text).sliced(counted, match.capturedStart() - counted).count(u'\n'));
        counted        = match.capturedStart();
        auto& entries  = arrays[match.captured(1)];
        const auto isCode = [&](qsizetype i) { return text.at(i) == u'`' || (text.at(i) == u'$' && i + 1 < text.size() && text.at(i + 1) == u'('); };

        int line      = startLine;
        int tokenLine = line;
        bool inToken  = false;
        bool hasCode  = false;
        QString token;
        QChar quote;
        const auto begin = [&] {
            if (!inToken) {
                inToken   = true;
                tokenLine = line;
            }
        };
        const auto flush = [&] {
            if (inToken) {
                entries << Entry{{}, token, tokenLine};
            }
            token.clear();
            inToken = false;
        };
        qsizetype i = match.capturedEnd();
        for (; i < text.size(); ++i) {
            const auto c = text.at(i);
            line += c == u'\n' ? 1 : 0;
            if (!quote.isNull()) {
                if (c == quote) {
                    quote = QChar();
                } else {
                    // double quotes do not stop a command substitution
                    hasCode = hasCode || (quote == u'"' && isCode(i));
                    token += c;
                }
            } else if (c == u'\'' || c == u'"') {
                quote = c;
                begin();
            } else if (c == u')') {
                break;
            } else if (c.isSpace()) {
                flush();
            } else if (c == u'#' && !inToken) {
                while (i + 1 < text.size() && text.at(i + 1) != u'\n') {
                    ++i;
                }
            } else {
                hasCode = hasCode || isCode(i);
                begin();
                token += c;
            }
        }
        flush();
        // "name=(); command" continues with code behind the closing parenthesis
        if (i < text.size()) {
            auto end = text.indexOf(u'\n', i);
            end      = end < 0 ? text.size() : end;
            hasCode  = hasCode || !stripComment(QStringView(text).sliced(i + 1, end - i - 1)).trimmed().isEmpty();
        }
        // arrays that run commands are still looked at by the line rules
        for (int n = startLine; !hasCode && n <= line && n < parsed.dataLine.size(); ++n) {
            parsed.dataLine[n] = true;
        }
    }

    static const QRegularExpression scalar(u"^[ \\t]*([A-Za-z_][A-Za-z0-9_]*)=(?!\\()(.*)$"_s, QRegularExpression::MultilineOption);
    QStringList installs;
    for (const auto& match : scalar.globalMatch(text)) {
        auto value = stripComment(match.capturedView(2)).trimmed();
        if (value.size() >= 2 && (value.startsWith(u'"') || value.startsWith(u'\'')) && value.endsWith(value.front())) {
            value = value.sliced(1, value.size() - 2);
        }
        parsed.scalars.insert(match.captured(1), value.toString());
        if (match.capturedView(1) == "install"_L1 && !installs.contains(value)) {
            installs << value.toString();
        }
    }

    for (auto& entries : arrays) {
        for (auto& entry : entries) {
            entry.value = expand(entry.raw, parsed);
        }
    }
    for (const auto& install : std::as_const(installs)) {
        parsed.sources.installs << expand(install, parsed);
    }
    parsed.sources.pkgname = expand(u"$pkgname"_s, parsed);
    return parsed;
}

/// Reads the `key = value` lines of a .SRCINFO. Values are matched to their entry in the
/// PKGBUILD to report the line and text a reviewer finds there.
Sources parseSrcinfo(const QString& srcinfo, const Arrays& pkgbuild) {
    Sources out;
    for (const auto line : QStringView(srcinfo).split(u'\n')) {
        const auto separator = line.indexOf(u" = ");
        if (separator < 0) {
            continue;
        }
        const auto key   = line.first(separator).trimmed().toString();
        const auto value = line.sliced(separator + 3).trimmed().toString();
        const auto& candidates = pkgbuild.value(key);
        const auto known       = std::ranges::find(candidates, value, &Entry::value);
        out.arrays[key] << (known != candidates.end() ? *known : Entry{value, value, candidates.isEmpty() ? 0 : candidates.first().line});
    }
    for (const auto& entry : out.arrays.value(u"install"_s)) {
        out.installs << entry.value;
    }
    out.pkgname = out.arrays.value(u"pkgname"_s).value(0).value;
    return out;
}

bool isSourceArray(const QString& name) {
    return name == SOURCE || (name.startsWith(SOURCE) && name.at(SOURCE.size()) == u'_');
}

/// Reports sources of the PKGBUILD that resolve to an address the .SRCINFO, and with it the AUR web page, does not show.
bool matchesSrcinfo(const Arrays& pkgbuild, const Sources& srcinfo, Report& report) {
    bool matches = true;
    for (const auto& [name, entries] : pkgbuild.asKeyValueRange()) {
        if (!isSourceArray(name)) {
            continue;
        }
        const auto& listed = srcinfo.arrays.value(name);
        for (const auto& entry : entries) {
            const bool resolved = !entry.value.contains(u'$') && !entry.value.contains(u'{') && !entry.value.contains(u'`');
            if (resolved && std::ranges::find(listed, entry.value, &Entry::value) == listed.end()) {
                matches = false;
                report(kind("srcinfo-mismatch"), Severity::Warning, entry.line, tr("The PKGBUILD downloads something .SRCINFO does not list"),
                    tr("The AUR shows the sources from .SRCINFO, but makepkg downloads what the PKGBUILD says."), entry.raw);
            }
        }
    }
    return matches;
}

/// Places anyone can upload to anonymously, or that hide the real address.
bool isThrowawayHost(const QString& host) {
    static constexpr std::array HOSTS = {
        "bit.ly", "tinyurl.com", "t.co", "is.gd", "goo.gl", "cutt.ly", "rb.gy", "shorturl.at",
        "pastebin.com", "paste.rs", "paste.ee", "dpaste.com", "dpaste.org", "hastebin.com", "termbin.com", "ix.io", "rentry.co",
        "0x0.st", "transfer.sh", "temp.sh", "file.io", "catbox.moe", "anonfiles.com", "gofile.io",
        "cdn.discordapp.com", "media.discordapp.net", "ngrok.io", "ngrok-free.app", "trycloudflare.com", "serveo.net",
        "gist.githubusercontent.com", "mega.nz", "mediafire.com", "dropbox.com", "dropboxusercontent.com", "drive.google.com",
    };
    return host.endsWith(".onion"_L1) || std::ranges::any_of(HOSTS, [&](const char* domain) {
        const QLatin1StringView view(domain);
        return host == view || (host.endsWith(view) && host.at(host.size() - view.size() - 1) == u'.');
    });
}

template <std::size_t N>
bool endsWithAny(const QString& name, const std::array<const char*, N>& suffixes) {
    return std::ranges::any_of(suffixes, [&](const char* suffix) { return name.endsWith(QLatin1StringView(suffix)); });
}

/// Splits "name::address". The name is empty for a source that is not renamed.
std::pair<QString, QString> splitRename(const QString& spec) {
    const auto rename = spec.indexOf("::"_L1);
    const auto scheme = spec.indexOf("://"_L1);
    if (rename > 0 && (scheme < 0 || rename < scheme)) {
        return {spec.first(rename), spec.sliced(rename + 2)};
    }
    return {{}, spec};
}

/// Who a source comes from. On a forge anybody can have a repository, so there it is the owner.
QString originOf(const QUrl& url) {
    static constexpr std::array FORGES = {"github.com", "gitlab.com", "codeberg.org", "bitbucket.org", "git.sr.ht", "raw.githubusercontent.com"};
    const auto host = url.host().toLower();
    if (!std::ranges::any_of(FORGES, [&host](const char* forge) { return host == QLatin1StringView(forge); })) {
        return host;
    }
    const auto owner = url.path().section(u'/', 1, 1).toLower();
    return (host == "raw.githubusercontent.com"_L1 ? u"github.com"_s : host) + u'/' + owner;
}

/// Name under which makepkg stores a source: the part before "::", else the last part of the
/// address. Only version control sources lose their "#fragment" and "?query"; for a plain
/// download makepkg keeps them, so "x.sig?download=1" is not stored as a signature.
QString localName(const QString& spec) {
    if (auto [name, _] = splitRename(spec); !name.isEmpty()) {
        return name;
    }
    // expansions that could not be resolved may hold "#", "?" and "/" of their own
    static const QRegularExpression expansion(u"\\$\\{[^}]*\\}"_s);
    static const QRegularExpression vcs(u"^((git|svn|hg|bzr|fossil)\\+|git://)"_s);
    static const QRegularExpression tail(u"[?#].*$"_s);
    auto address = spec;
    address.replace(expansion, u"$"_s);
    if (vcs.match(address).hasMatch()) {
        address.remove(tail);
        while (address.endsWith(u'/')) {
            address.chop(1);
        }
    }
    return address.section(u'/', -1);
}

/// Whether the PKGBUILD runs a local source file, whatever it is called.
bool runsFile(const QString& script, const QString& name) {
    // a command can be split over lines with a backslash, even in the middle of a word
    auto text = script;
    text.remove("\\\n"_L1);
    const QRegularExpression run(
        uR"((?:^|[\s;|&(!])(?:(?:ba|z|da|k|fi)?sh|python[0-9.]*|perl|ruby|node|lua|php|source|\.|exec|eval|chmod\s+\S*x\S*)\s[^\n;|&]*?(?<![A-Za-z0-9@._+-])%1(?![A-Za-z0-9@._+-]))"
        uR"(|(?:^|[\s;|&("'])\./%1(?![A-Za-z0-9@._+-]))"_s.arg(QRegularExpression::escape(name)),
        QRegularExpression::MultilineOption);
    return run.match(text).hasMatch();
}

void scanSources(const Sources& sources, const QString& text, Report& report, Analysis& analysis) {
    static constexpr std::array STRONG    = {"sha256sums", "sha512sums", "b2sums", "sha384sums", "sha224sums"};
    static constexpr std::array WEAK      = {"md5sums", "sha1sums", "cksums"};
    static constexpr std::array VCS_NAMES = {"-git", "-svn", "-hg", "-bzr", "-cvs", "-fossil", "-darcs", "-nightly"};
    static constexpr std::array SCRIPTS   = {".install", ".sh", ".bash", ".hook", ".service", ".timer", ".path", ".socket", ".py", ".desktop", ".rules"};
    static const QRegularExpression vcsPrefix(u"^(git|svn|hg|bzr|fossil)\\+"_s);
    static const QRegularExpression ipHost(u"^(\\d{1,3}\\.){3}\\d{1,3}$"_s);
    static const QRegularExpression pinned(u"#(commit|tag|revision)="_s);
    // makepkg treats a source as a detached signature when its stored name ends in .sig,
    // .sign or .asc, and checks it against the source of the same name without that ending
    // (also when that source is stored compressed: x.tar.sign signs x.tar.xz). What counts is
    // the set of sources one architecture really gets: the common ones plus its own.
    static const QRegularExpression signature(u"\\.(sig|sign|asc)$"_s);
    static const QRegularExpression compression(u"\\.(gz|bz2|xz|lrz|lzo|Z|zst|lz4|lz)$"_s);

    QStringList names;
    QHash<QString, QSet<QString>> storedIn;
    QSet<QString> everything;
    for (const auto& [name, entries] : sources.arrays.asKeyValueRange()) {
        if (isSourceArray(name)) {
            names << name;
            for (const auto& entry : entries) {
                storedIn[name] << localName(entry.value);
            }
            everything += storedIn.value(name);
        }
    }
    names.sort();

    QSet<QString> stored;
    const auto unpacked = [](const QString& local) {
        const auto packed = compression.match(local);
        return packed.hasMatch() ? local.first(packed.capturedStart()) : QString();
    };
    // a signature file is recognised wherever its source is listed; whether a source counts
    // as signed is decided within the sources of its own architecture
    const auto isSignature = [&](const QString& local) {
        const auto match = signature.match(local);
        const auto base  = local.first(match.hasMatch() ? match.capturedStart() : 0);
        return match.hasMatch() && (everything.contains(base) || std::ranges::any_of(everything, [&](const QString& other) { return !base.isEmpty() && unpacked(other) == base; }));
    };
    const auto isSigned = [&](const QString& local) {
        return std::ranges::any_of(QStringList{local, unpacked(local)}, [&](const QString& base) {
            return !base.isEmpty() && std::ranges::any_of(std::array{".sig"_L1, ".sign"_L1, ".asc"_L1}, [&](QLatin1StringView ending) { return stored.contains(base + ending); });
        });
    };
    const bool hasKeys = !sources.arrays.value(u"validpgpkeys"_s).isEmpty();
    const bool vcsName = endsWithAny(sources.pkgname, VCS_NAMES);

    QStringList plainLocal;
    for (const auto& name : std::as_const(names)) {
        const auto arch     = name.sliced(SOURCE.size());
        const auto& entries = sources.arrays[name];
        stored              = storedIn.value(SOURCE) + storedIn.value(name);
        const auto checksum = [&](const char* algorithm, qsizetype index) {
            const auto sums = sources.arrays.value(QLatin1StringView(algorithm) + arch);
            return index < sums.size() && sums.at(index).value != "SKIP"_L1;
        };

        for (qsizetype i = 0; i < entries.size(); ++i) {
            const auto& entry   = entries.at(i);
            const auto local    = localName(entry.value);
            const auto spec     = splitRename(entry.value).second;
            const auto prefix   = vcsPrefix.match(spec);
            const bool vcs      = prefix.hasMatch() || spec.startsWith("git://"_L1);
            const auto address  = spec.sliced(prefix.hasMatch() ? prefix.capturedLength() : 0);
            const auto add      = [&](std::size_t id, Severity severity, const QString& title, const QString& detail) {
                report(id, severity, entry.line, title, detail, entry.raw);
            };

            if (!address.contains("://"_L1)) {
                if (plainName(address, pi::utils::kLocalFileName) && !plainLocal.contains(address)) {
                    plainLocal << address;
                }
                continue;
            }

            const QUrl url(address);
            const auto host = url.host().toLower();
            if (host.isEmpty() || host.contains(u'$')) {
                add(kind("dynamic-source"), Severity::Info, tr("Download address is put together from variables"), tr("Work out where this source really comes from."));
            } else {
                if (!analysis.hosts.contains(host)) {
                    analysis.hosts << host;
                }
                if (const auto origin = originOf(url); url.scheme() != "file"_L1 && url.scheme() != "local"_L1 && !analysis.origins.contains(origin)) {
                    analysis.origins << origin;
                }
                if (ipHost.match(host).hasMatch() || host.contains(u':')) {
                    add(kind("ip-host"), Severity::Warning, tr("Downloads from a bare IP address"),
                        tr("Real projects publish their files under a name. %1 cannot be traced to anybody.").arg(host));
                } else if (isThrowawayHost(host)) {
                    add(kind("throwaway-host"), Severity::Warning, tr("Downloads from a file-sharing, paste or link-shortening service"),
                        tr("Anybody can upload to %1 anonymously and replace the file later.").arg(host));
                }
            }

            if (vcs) {
                if (!pinned.match(address).hasMatch() && !vcsName) {
                    add(kind("vcs-unpinned"), Severity::Info, tr("Builds whatever is in the repository at that moment"),
                        tr("The source is not pinned to a commit or tag, so the code can differ from what the maintainer tested."));
                }
                continue;
            }

            // a detached signature needs no checksum of its own, and a source it signs is
            // verified against validpgpkeys
            if (isSignature(local)) {
                continue;
            }
            static const QRegularExpression sha256(u"^[0-9a-f]{64}$"_s);
            const auto sums = sources.arrays.value(u"sha256sums"_s + arch);
            if (const auto sum = i < sums.size() ? sums.at(i).value.toLower() : QString(); sha256.match(sum).hasMatch()) {
                if (const Download download{.name = local, .sha256 = sum}; !analysis.downloads.contains(download)) {
                    analysis.downloads << download;
                }
            }
            const bool verified  = std::ranges::any_of(STRONG, [&](const char* a) { return checksum(a, i); }) || (isSigned(local) && hasKeys);
            const bool weak      = std::ranges::any_of(WEAK, [&](const char* a) { return checksum(a, i); });
            const bool plaintext = url.scheme() == "http"_L1 || url.scheme() == "ftp"_L1;
            if (!verified && !weak) {
                add(kind("no-checksum"), Severity::Warning, tr("Download is not verified"),
                    plaintext ? tr("This file has no checksum and is fetched without encryption, so anybody on the network can replace it.")
                              : tr("This file has no checksum (SKIP), so whatever the server sends is accepted."));
            } else if (!verified) {
                add(kind("weak-checksum"), Severity::Info, tr("Download is only verified with an outdated checksum"),
                    tr("MD5 and SHA-1 can be forged. Current packages use SHA-256 or BLAKE2."));
            }
        }
    }

    static const QRegularExpression version(u"[<>=:].*$"_s);
    for (const auto& [name, entries] : sources.arrays.asKeyValueRange()) {
        const bool keys = name == "validpgpkeys"_L1;
        if (!keys && !name.startsWith("depends"_L1) && !name.startsWith("makedepends"_L1) && !name.startsWith("checkdepends"_L1)) {
            continue;
        }
        for (const auto& entry : entries) {
            (keys ? analysis.keys : analysis.depends) << (keys ? entry.value.toUpper() : QString(entry.value).remove(version));
        }
    }
    analysis.depends.sort();
    analysis.depends.removeDuplicates();
    analysis.keys.sort();

    // install scriptlets first, in the order of the PKGBUILD
    QStringList installs;
    for (const auto& install : sources.installs) {
        if (plainName(install, pi::utils::kLocalFileName) && !installs.contains(install)) {
            installs << install;
        }
    }
    analysis.localFiles = installs;
    for (const auto& name : std::as_const(plainLocal)) {
        if (!installs.contains(name)) {
            (endsWithAny(name, SCRIPTS) || runsFile(text, name) ? analysis.localFiles : analysis.otherLocalFiles) << name;
        }
    }
}

// ---------------------------------------------------------------------------------------
// Line rules

struct LogicalLine {
    int line = 0;
    /// First physical line, for display.
    QString raw;
    /// Comment-free code with backslash continuations joined.
    QString code;
};

QList<LogicalLine> logicalLines(const QString& text) {
    QList<LogicalLine> out;
    const auto lines = QStringView(text).split(u'\n');
    for (qsizetype index = 0; index < lines.size(); ++index) {
        LogicalLine logical{static_cast<int>(index) + 1, lines.at(index).toString(), stripComment(lines.at(index)).toString()};
        while (logical.code.endsWith(u'\\') && index + 1 < lines.size()) {
            // like the shell: the backslash and the line break vanish, nothing is inserted
            logical.code.chop(1);
            logical.code += stripComment(lines.at(++index));
        }
        if (!logical.code.trimmed().isEmpty()) {
            out << logical;
        }
    }
    return out;
}

/// Masks paths below the package and source directories, which a PKGBUILD is meant to write to.
QString maskBuildPaths(const QString& code) {
    // stops in front of a command substitution, which is code and not part of the path
    static const QRegularExpression buildPath(u"[\"']?\\$\\{?(pkgdir|srcdir|startdir|_?builddir)\\}?(?:[^\\s;|&)$`]|\\$(?!\\())*"_s);
    return QString(code).replace(buildPath, u" PKGPATH "_s);
}

/// Fills in the variables of a line that runs one as its command, as in "$_tool add name", or
/// that hands one to a package manager.
std::optional<QString> withVariables(const QString& code, const Parsed& parsed) {
    static const QRegularExpression command(QStringLiteral(CMD R"(["']?\$\{?[A-Za-z_])"));
    if (!code.contains(u'$') || (!command.match(code).hasMatch() && !packageFetch(code).any)) {
        return std::nullopt;
    }
    auto text = expand(code, parsed);
    return text != code ? std::optional(std::move(text)) : std::nullopt;
}

/// Whether a line consists of variable assignments only, with no command behind them.
bool onlyAssigns(const QString& code) {
    static const QRegularExpression name(u"\\G\\s*(?:(?:export|local|declare(?:\\s+-\\S+)*|readonly)\\s+)?[A-Za-z_][A-Za-z0-9_]*(?:\\[[^\\]]*\\])?\\+?="_s);
    qsizetype i = 0;
    bool any    = false;
    while (true) {
        const auto match = name.match(code, i);
        if (!match.hasMatch()) {
            return any && QStringView(code).sliced(i).trimmed().isEmpty();
        }
        any       = true;
        i         = match.capturedEnd();
        int depth = 0;
        QChar quote;
        for (; i < code.size(); ++i) {
            const auto c = code.at(i);
            if (!quote.isNull()) {
                if (c == u'\\' && quote == u'"') {
                    ++i;
                } else if (c == quote) {
                    quote = QChar();
                }
            } else if (c == u'\'' || c == u'"') {
                quote = c;
            } else if (c == u'\\') {
                ++i;
            } else if (c == u'(') {
                ++depth;
            } else if (c == u')' && depth > 0) {
                --depth;
            } else if (depth == 0 && (c.isSpace() || QStringView(u";|&<>)").contains(c))) {
                break;
            }
        }
        // a value that is still open continues on the next line
        if (!quote.isNull() || depth > 0) {
            return true;
        }
    }
}

bool writesOutsidePackage(const QString& masked) {
    static const QRegularExpression redirect(u">{1,2}\\s*[\"']?/(usr|etc|opt|var|boot|root|srv|bin|sbin|lib|lib64)/"_s);
    static const QRegularExpression write(QStringLiteral(CMD R"((install|cp|mv|mkdir|ln|rm|tee|touch|chown|chmod|rmdir)\s[^#;|&]*?\s["']?/(usr|etc|opt|var|boot|root|srv|bin|sbin|lib|lib64)\b)"));
    static const QRegularExpression separator(u"[;|&]"_s);
    static constexpr std::array<QStringView, 4> COPIES = {u"install", u"cp", u"ln", u"mv"};
    if (redirect.match(masked).hasMatch()) {
        return true;
    }
    const auto match = write.match(masked);
    if (!match.hasMatch()) {
        return false;
    }
    // copying or linking *from* the system *into* the package is ordinary packaging
    if (std::ranges::contains(COPIES, match.capturedView(1))) {
        auto command = QStringView(masked).sliced(match.capturedStart());
        if (const auto end = command.indexOf(separator); end >= 0) {
            command.truncate(end);
        }
        return !command.trimmed().endsWith(u"PKGPATH");
    }
    return true;
}

#undef CMD

}  // namespace

Analysis scanPkgbuild(const QString& text, const QString& srcinfo) {
    Analysis analysis;
    Report report(analysis.findings, PKGBUILD);
    const auto parsed = parse(text);
    if (srcinfo.isEmpty()) {
        scanSources(parsed.sources, text, report, analysis);
    } else {
        auto listed = parseSrcinfo(srcinfo, parsed.sources.arrays);
        // when they disagree, what makepkg really downloads is what counts
        if (!matchesSrcinfo(parsed.sources.arrays, listed, report)) {
            listed.arrays = parsed.sources.arrays;
        }
        listed.installs += parsed.sources.installs;
        scanSources(listed, text, report, analysis);
    }

    static const QRegularExpression functionStart(u"^\\s*(?:function\\s+)?([A-Za-z_][A-Za-z0-9_.+-]*)\\s*\\(\\s*\\)"_s);
    static const QRegularExpression plainArray(u"^\\s*(?:local\\s+)?[A-Za-z_][A-Za-z0-9_]*\\+?=\\([^$`()]*\\)?\\s*$"_s);
    static const QRegularExpression homeAssigned(u"\\b(?:HOME|[A-Z_]+_HOME|GOPATH)="_s);
    static const QRegularExpression homeVariable(u"\\$HOME\\b|\\$\\{HOME\\}"_s);

    bool inFunction = false;
    qsizetype depth = 0;
    for (const auto& [line, raw, code] : logicalLines(text)) {
        const bool starts = !inFunction && functionStart.match(code).hasMatch();
        if (starts) {
            inFunction = true;
            depth      = 0;
        }
        const bool inBody = inFunction && !starts;
        if (inFunction) {
            depth += code.count(u'{') - code.count(u'}');
            inFunction = depth > 0 || !code.contains(u'}');
        }

        auto plain = reportHidden(code, raw, line, report);
        if (parsed.dataLine.value(line) || plainArray.match(code).hasMatch()) {
            continue;
        }

        const bool substitution = code.contains("$("_L1) || code.contains(u'`');
        if (!inBody && !starts) {
            // Outside of functions only look at lines that execute something: descriptions
            // and option strings would otherwise match command names.
            if (!substitution && onlyAssigns(code)) {
                continue;
            }
            if (substitution) {
                report(kind("top-level-command"), Severity::Info, line, tr("Runs a command as soon as the PKGBUILD is read"),
                    tr("Code outside of the build functions already runs when package information is generated, before anything is built."), raw);
            }
        }

        auto masked = maskBuildPaths(code);
        if (homeAssigned.match(masked).hasMatch()) {
            // redirecting HOME or a tool's home into the build directory is the careful thing to do
            masked.replace(homeVariable, u"PKGPATH"_s);
        }
        const auto maskedPlain = plain ? maskBuildPaths(*plain) : masked;
        plain = withVariables(maskedPlain, parsed);
        if (!plain && maskedPlain != masked) {
            plain = maskedPlain;
        }
        applyRules(masked, plain, raw, line, InPkgbuild, false, report);
        if (writesOutsidePackage(masked)) {
            report(kind("system-write"), Severity::Warning, line, tr("Writes outside the package directory"),
                tr("A build may only create files below $pkgdir and $srcdir. This line changes the running system directly."), raw);
        }
    }

    sort(analysis.findings);
    return analysis;
}

QList<Finding> scanScript(const QString& text, const QString& file) {
    QList<Finding> findings;
    Report report(findings, file);
    const auto parsed = parse(text);
    const bool root   = runsAsRoot(file);
    for (const auto& [line, raw, code] : logicalLines(text)) {
        const auto unhidden = reportHidden(code, raw, line, report);
        auto plain          = withVariables(unhidden.value_or(code), parsed);
        applyRules(code, plain ? plain : unhidden, raw, line, InScript, root, report);
    }
    sort(findings);
    return findings;
}

QString youngAge(qint64 since, const QDateTime& now) {
    constexpr qint64 HOUR = 3600;
    const auto seconds    = now.toSecsSinceEpoch() - since;
    // a clock that is a little behind is no reason to say nothing
    if (since <= 0 || seconds < -HOUR || seconds >= NEW_HOURS * HOUR) {
        return {};
    }
    return seconds < HOUR ? tr("less than an hour old") : tr("%n hour(s) old", nullptr, static_cast<int>(seconds / HOUR));
}

QList<Finding> scanMetadata(const Metadata& meta, const QDateTime& now) {
    QList<Finding> findings;
    const auto add = [&](const char* id, Severity severity, const QString& title, const QString& detail) {
        findings << Finding{QString::fromLatin1(id), severity, {}, 0, title, detail, {}};
    };
    constexpr qint64 DAY = 86400;
    const auto seconds   = now.toSecsSinceEpoch();
    const auto ageDays   = meta.firstSubmitted > 0 ? (seconds - meta.firstSubmitted) / DAY : -1;
    const auto editHours = meta.lastModified > 0 ? (seconds - meta.lastModified) / 3600 : -1;

    if (meta.maintainer.isEmpty()) {
        add("orphaned", Severity::Warning, tr("Nobody maintains this package"),
            tr("Orphaned packages can be adopted by anyone, and nobody is watching for problems."));
    } else if (!meta.submitter.isEmpty() && meta.submitter != meta.maintainer) {
        add("adopted", Severity::Info, tr("The maintainer has changed"),
            tr("Submitted by %1, now maintained by %2. Taking over an abandoned package is a known way to slip in malware.").arg(meta.submitter, meta.maintainer));
    }
    if (ageDays >= 0 && ageDays < 30) {
        add("new-package", Severity::Warning, tr("This package is very new"),
            tr("It was first submitted %n day(s) ago, so few people have looked at it.", nullptr, static_cast<int>(ageDays)));
    }
    if (editHours >= 0 && editHours < NEW_HOURS && ageDays >= 30) {
        add("recent-change", Severity::Info, tr("This package changed very recently"),
            tr("The last change is %n hour(s) old. Malicious updates are usually found and removed within days.", nullptr,
                static_cast<int>(editHours)));
    }
    if (meta.votes < 3 && meta.popularity < 0.05) {
        add("few-users", Severity::Info, tr("Hardly anybody uses this package"),
            tr("It has %n vote(s). Problems in rarely used packages stay unnoticed for longer.", nullptr, meta.votes));
    }
    return findings;
}

namespace {

/// Optimal string alignment distance, stopped early once it exceeds 1.
bool withinOneEdit(QStringView a, QStringView b) {
    if (a.size() > b.size()) {
        std::swap(a, b);
    }
    if (b.size() - a.size() > 1) {
        return false;
    }
    qsizetype i = 0;
    while (i < a.size() && a.at(i) == b.at(i)) {
        ++i;
    }
    if (i == a.size()) {
        return true;  // equal, or one character appended
    }
    if (a.size() == b.size()) {
        // one substitution, or two neighbours swapped
        return a.sliced(i + 1) == b.sliced(i + 1)
            || (i + 1 < a.size() && a.at(i) == b.at(i + 1) && a.at(i + 1) == b.at(i) && a.sliced(i + 2) == b.sliced(i + 2));
    }
    return a.sliced(i) == b.sliced(i + 1);  // one character inserted
}

QString withoutDigits(QString text) {
    return text.removeIf([](QChar c) { return c.isDigit(); });
}

/// Drops the suffixes AUR variants of a package commonly carry.
QString baseName(QString name) {
    static constexpr std::array SUFFIXES = {"-bin", "-git", "-appimage", "-nightly", "-beta", "-dev", "-stable", "-wayland", "-qt5", "-qt6", "-gtk", "-electron"};
    for (bool stripped = true; stripped;) {
        stripped = false;
        for (const char* suffix : SUFFIXES) {
            const QLatin1StringView view(suffix);
            if (name.size() > view.size() + 2 && name.endsWith(view)) {
                name.chop(view.size());
                stripped = true;
            }
        }
    }
    return name;
}

}  // namespace

QString similarName(const QString& name, const QStringList& known) {
    const auto base = baseName(name);
    if (base.size() < 5 || known.contains(name) || known.contains(base)) {
        return {};
    }
    const auto baseLetters = withoutDigits(base);
    const auto similar     = std::ranges::find_if(known, [&](const QString& candidate) {
        // foo2 next to foo3, or qt5-x next to qt6-x, are versions and not look-alikes
        return candidate.size() >= 5 && qAbs(candidate.size() - base.size()) <= 1 && withinOneEdit(base, candidate)
            && withoutDigits(candidate) != baseLetters;
    });
    return similar != known.end() ? *similar : QString();
}

QString srcinfoVersion(QStringView srcinfo) {
    QString pkgver;
    QString pkgrel;
    QString epoch;
    for (const auto line : srcinfo.tokenize(u'\n')) {
        // the package base comes first; the packages after it may only repeat its version
        if (line.startsWith("pkgname"_L1)) {
            break;
        }
        const auto separator = line.indexOf(u" = ");
        if (separator < 0) {
            continue;
        }
        const auto key   = line.first(separator).trimmed();
        const auto value = line.sliced(separator + 3).trimmed().toString();
        if (key == "pkgver"_L1) {
            pkgver = value;
        } else if (key == "pkgrel"_L1) {
            pkgrel = value;
        } else if (key == "epoch"_L1) {
            epoch = value;
        }
    }
    if (pkgver.isEmpty() || pkgrel.isEmpty()) {
        return {};
    }
    return (epoch.isEmpty() || epoch == "0"_L1 ? QString() : epoch + u':') + pkgver + u'-' + pkgrel;
}

std::optional<QString> readText(const QString& path, qint64 maxSize) {
    return readCapped(path, maxSize, pi::file_utils::Links::Refuse).transform([](const QByteArray& bytes) { return QString::fromUtf8(bytes); });
}

LocalFiles collectFiles(const QDir& dir, Analysis& analysis, qsizetype maxFiles, qint64 maxSize) {
    // a source without a telling name is still a script when it starts with "#!"
    for (const auto& name : std::as_const(analysis.otherLocalFiles)) {
        const QFileInfo info(dir, name);
        if (QFile file(info.filePath()); !info.isSymLink() && info.isFile() && file.open(QIODevice::ReadOnly) && file.read(2) == "#!") {
            analysis.localFiles << name;
        }
    }
    LocalFiles out;
    const auto count = std::min(analysis.localFiles.size(), maxFiles);
    out.unreadable   = analysis.localFiles.sliced(count);
    for (const auto& name : analysis.localFiles.first(count)) {
        if (auto text = readText(dir.filePath(name), maxSize)) {
            out.files << ScriptFile{name, *std::move(text)};
        } else {
            out.unreadable << name;
        }
    }
    return out;
}

Recipe readRecipe(const QDir& dir, const QString& pkgbuild, const QString& srcinfo) {
    constexpr int MAX_ENTRIES = 2000;
    Recipe recipe{.pkgbuild = pkgbuild, .analysis = scanPkgbuild(pkgbuild, srcinfo), .files = {}, .unreadable = {}};
    auto& findings = recipe.analysis.findings;
    auto local     = collectFiles(dir, recipe.analysis);
    recipe.files      = std::move(local.files);
    recipe.unreadable = std::move(local.unreadable);
    for (const auto& file : std::as_const(recipe.files)) {
        findings += scanScript(file.text, file.name);
    }
    for (const auto& name : std::as_const(recipe.unreadable)) {
        findings << Finding{u"unreadable-file"_s, Severity::Warning, {}, 0,
            QCoreApplication::translate("AurClient", "“%1” could not be checked").arg(name),
            QCoreApplication::translate("AurClient", "This file is part of the package and may run on your machine, but it could not be loaded for review."), {}};
    }
    // whether the recipe lists them or not: a build can use everything that is next to it
    int entries = 0;
    int programs = 0;
    for (const auto& entry : QDirListing(dir.path(), QDirListing::IteratorFlag::Recursive | QDirListing::IteratorFlag::IncludeHidden | QDirListing::IteratorFlag::FilesOnly)) {
        const auto name = dir.relativeFilePath(entry.filePath());
        if (name.startsWith(".git/"_L1) || entry.isSymLink()) {
            continue;
        }
        if (++entries > MAX_ENTRIES || programs == MAX_PER_RULE) {
            break;
        }
        if (QFile file(entry.filePath()); file.open(QIODevice::ReadOnly) && file.read(4) == "\x7f" "ELF") {
            ++programs;
            findings << Finding{u"bundled-program"_s, Severity::Warning, {}, 0, tr("“%1” is a finished program").arg(name),
                tr("It comes with the recipe instead of the project's own download, and nobody can read what it does."), name};
        }
    }
    sort(findings);
    return recipe;
}

bool runsAsRoot(QStringView file) {
    return file.endsWith(".install"_L1) || file == ".INSTALL"_L1 || file.endsWith(".hook"_L1);
}

void markFresh(QList<Finding>& findings, const QList<Finding>& before) {
    for (auto& finding : findings) {
        finding.fresh = !std::ranges::any_of(before, [&finding](const Finding& old) { return old.id == finding.id && old.excerpt == finding.excerpt; });
    }
    sort(findings);
}

QList<Finding> compareRecipes(const Recipe& before, Recipe& after) {
    // a package manager that a recipe suddenly needs is there to download something
    static const QSet<QString> managers{u"npm"_s, u"bun"_s, u"bun-bin"_s, u"pnpm"_s, u"yarn"_s, u"python-pip"_s, u"python-pipx"_s, u"uv"_s, u"rubygems"_s, u"deno"_s};
    QList<Finding> findings;
    const auto add = [&findings](const QString& id, Severity severity, const QString& title, const QString& detail, const QString& file = {}) {
        findings << Finding{.id = id, .severity = severity, .file = file, .line = 0, .title = title, .detail = detail, .excerpt = {}, .fresh = true};
    };
    const auto added = [](const QStringList& now, const QStringList& then) {
        QStringList out;
        std::ranges::copy_if(now, std::back_inserter(out), [&then](const QString& one) { return !then.contains(one); });
        return out;
    };

    for (const auto& file : std::as_const(after.files)) {
        if (runsAsRoot(file.name) && !std::ranges::contains(before.files, file.name, &ScriptFile::name)) {
            // the same script under another name is not new
            if (std::ranges::contains(before.files, file.text, &ScriptFile::text)) {
                continue;
            }
            add(u"new-root-script"_s, Severity::Warning, tr("The update adds a script that runs as administrator"),
                tr("“%1” was not part of the version you have. Read it: hijacked packages often bring their malware in this way.").arg(file.name), file.name);
        }
    }
    if (const auto origins = added(after.analysis.origins, before.analysis.origins); !origins.isEmpty()) {
        add(u"new-origin"_s, Severity::Warning, tr("The update downloads from a new place"),
            tr("%1 was not used by the version you have. Make sure that it belongs to the project.").arg(origins.join(u", "_s)));
    }
    if (!before.analysis.keys.isEmpty() && before.analysis.keys != after.analysis.keys) {
        add(u"changed-keys"_s, Severity::Warning,
            after.analysis.keys.isEmpty() ? tr("The update no longer checks who signed the download") : tr("The update accepts downloads signed by somebody else"),
            tr("The list of trusted signing keys changed. The project should have announced that."));
    }
    auto needs = added(after.analysis.depends, before.analysis.depends);
    needs.removeIf([](const QString& name) { return !managers.contains(name); });
    if (!needs.isEmpty()) {
        add(u"new-package-manager"_s, Severity::Warning, tr("The update now needs a package manager for other software"),
            tr("It needs %1, which the version you have did not. It can download and run code that is not in the recipe.").arg(needs.join(u", "_s)));
    }
    markFresh(after.analysis.findings, before.analysis.findings);
    return findings;
}

QList<Finding> scanCommitters(QStringView before, QStringView since) {
    QSet<QString> names;
    QSet<QString> addresses;
    const auto each = [](QStringView log, const auto& use) {
        for (const auto line : log.tokenize(u'\n')) {
            if (const auto tab = line.lastIndexOf(u'\t'); tab >= 0) {
                use(line.first(tab).trimmed().toString(), line.sliced(tab + 1).trimmed().toString().toLower());
            }
        }
    };
    each(before, [&](const QString& name, const QString& address) {
        names << name.toLower();
        addresses << address;
    });
    QList<Finding> findings;
    if (names.isEmpty()) {
        return findings;  // nothing to compare with
    }
    QSet<QString> reported;
    each(since, [&](const QString& name, const QString& address) {
        if (addresses.contains(address) || reported.contains(address) || findings.size() == MAX_PER_RULE) {
            return;
        }
        reported << address;
        const bool known = names.contains(name.toLower());
        findings << Finding{.id = known ? u"changed-address"_s : u"new-committer"_s, .severity = known ? Severity::Warning : Severity::Info, .file = {}, .line = 0,
            .title  = known ? tr("“%1” now signs changes with another email address").arg(name) : tr("“%1” changed this package for the first time").arg(name),
            .detail = known ? tr("The name is the same as before the update, the address is not. Anybody can write any name there, and attackers have used that of the old maintainer.")
                            : tr("Nobody of that name or address worked on the version you have."),
            .excerpt = {}, .fresh = true};
    });
    return findings;
}

QList<Finding> scanHandover(const QString& before, const QString& now, bool risky) {
    if (now.isEmpty() || before == now) {
        return {};
    }
    const auto who = before.isEmpty() ? tr("Nobody maintained it when you installed it, now %1 does.").arg(now)
                                      : tr("It was maintained by %1 when you installed it, now by %2.").arg(before, now);
    return {Finding{.id = u"new-maintainer"_s, .severity = risky ? Severity::Danger : Severity::Warning, .file = {}, .line = 0,
        .title  = risky ? tr("Somebody new took over this package and changed what it runs or downloads") : tr("Somebody new took over this package"),
        .detail = who + u' ' + (risky ? tr("Together with the other new points here, this is what hijacked packages look like.")
                                      : tr("That is usually harmless, but it is also how packages are hijacked.")),
        .excerpt = {}, .fresh = true}};
}

QStringList maintainerRecord(const QStringList& record, const QString& version, const QString& maintainer, bool upgradable) {
    const bool known = record.size() == 2;
    return upgradable || (known && record.at(1) == version) ? record : QStringList{maintainer, version};
}

bool validPkgbase(QStringView name) {
    return plainName(name, pi::utils::kPkgbase);
}

std::optional<GitSource> trackedGitSource(QStringView srcinfo, QStringView arch) {
    const auto archKey = u"source_"_s + arch;
    for (const auto line : srcinfo.tokenize(u'\n')) {
        // the sources belong to the package base, which comes first
        if (line.startsWith("pkgname"_L1)) {
            break;
        }
        const auto separator = line.indexOf(u" = ");
        if (separator < 0) {
            continue;
        }
        const auto key = line.first(separator).trimmed();
        if (key != "source"_L1 && key != archKey) {
            continue;
        }
        auto [_, spec] = splitRename(line.sliced(separator + 3).trimmed().toString());
        static const QRegularExpression vcs(u"^((git|svn|hg|bzr|fossil)\\+|git://)"_s);
        if (!vcs.match(spec).hasMatch()) {
            continue;  // a plain download
        }
        // only the first one: it is usually the one the version is made from
        if (!spec.startsWith("git+https://"_L1)) {
            return std::nullopt;
        }
        spec.remove(0, 4);
        QString ref = u"HEAD"_s;
        if (const auto hash = spec.indexOf(u'#'); hash >= 0) {
            const auto fragment = spec.sliced(hash + 1);
            spec.truncate(hash);
            if (!fragment.startsWith("branch="_L1)) {
                return std::nullopt;  // a commit or a tag never moves
            }
            const auto branch = fragment.sliced(7);
            static const QRegularExpression name(u"^[A-Za-z0-9._][A-Za-z0-9._/-]{0,199}$"_s);
            if (!name.match(branch).hasMatch() || branch.contains(".."_L1)) {
                return std::nullopt;
            }
            ref = u"refs/heads/"_s + branch;
        }
        if (const auto query = spec.indexOf(u'?'); query >= 0) {
            spec.truncate(query);  // "?signed"
        }
        const QUrl url(spec, QUrl::StrictMode);
        if (!url.isValid() || url.scheme() != "https"_L1 || url.host().isEmpty() || !url.userInfo().isEmpty()
            || std::ranges::any_of(spec, [](QChar c) { return c.isSpace() || c.unicode() < 0x20; })) {
            return std::nullopt;
        }
        return GitSource{spec, ref};
    }
    return std::nullopt;
}

QStringList versionCommits(QStringView version) {
    // without the epoch and the release
    if (const auto colon = version.indexOf(u':'); colon >= 0) {
        version = version.sliced(colon + 1);
    }
    if (const auto dash = version.lastIndexOf(u'-'); dash >= 0) {
        version = version.first(dash);
    }
    static const QRegularExpression revision(u"^r[0-9]+$"_s);
    const auto hex = [](QChar c) { return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f'); };
    QList<QStringView> parts;
    for (qsizetype start = 0, end = 0; end <= version.size(); ++end) {
        if (end == version.size() || QStringView(u"._+").contains(version.at(end))) {
            parts << version.sliced(start, end - start);
            start = end + 1;
        }
    }
    QStringList commits;
    QStringView previous;
    for (auto part : std::as_const(parts)) {
        // "gd8dd24274" as git describe writes it, "r340.5782442" as the AUR guidelines suggest,
        // or else "c89f677" with at least one letter, so that a date like "20240101" is no commit
        const bool counted   = revision.matchView(previous).hasMatch();
        const bool described = part.size() > 7 && part.front() == u'g';
        previous             = part;
        if (described) {
            part = part.sliced(1);
        }
        const bool letter = std::ranges::any_of(part, [](QChar c) { return c >= u'a' && c <= u'f'; });
        if (part.size() >= 7 && part.size() <= 64 && std::ranges::all_of(part, hex) && (described || counted || letter)) {
            commits << part.toString();
        }
    }
    return commits;
}

QString remoteCommit(QStringView lsRemote, QStringView ref) {
    for (const auto line : lsRemote.tokenize(u'\n')) {
        const auto tab = line.indexOf(u'\t');
        if (tab < 0 || line.sliced(tab + 1).trimmed() != ref) {
            continue;
        }
        const auto commit = line.first(tab);
        const bool full   = (commit.size() == 40 || commit.size() == 64)
            && std::ranges::all_of(commit, [](QChar c) { return (c >= u'0' && c <= u'9') || (c >= u'a' && c <= u'f'); });
        return full ? commit.toString() : QString();
    }
    return {};
}

SourceState followSource(const QStringList& record, const QString& version, qint64 installDate, const QString& remote) {
    // version, install date, a commit of the source and what it is: where the source was when
    // this build was first checked, or what the commit named by its version was found behind.
    // A rebuild has another install date, even when its version stayed the same.
    static constexpr auto SEEN   = "seen"_L1;
    static constexpr auto BEHIND = "behind"_L1;
    const QStringList build{version, QString::number(installDate)};
    const bool known     = record.size() == 4;
    const bool sameBuild = known && record.first(2) == build;
    const auto keep      = [&](QLatin1StringView what) { return build + QStringList{remote, what}; };

    // any of them: some versions name more than the commit, like a checksum of the patches
    const auto own = versionCommits(version);
    if (std::ranges::any_of(own, [&](const QString& commit) { return remote.startsWith(commit); })) {
        return {false, {}};
    }
    const bool counted = own.isEmpty() || (known && (record.at(3) == SEEN || (record.at(3) == BEHIND && !sameBuild && record.at(2) == remote)));
    if (counted) {
        if (!sameBuild || record.at(3) != SEEN) {
            return {false, keep(SEEN)};
        }
        return {record.at(2) != remote, record};
    }
    return {true, sameBuild && record.at(2) == remote ? record : keep(BEHIND)};
}

void sort(QList<Finding>& findings) {
    // what an update brings first, then metadata, then the PKGBUILD, then the other files
    std::ranges::stable_sort(findings, std::less{}, [](const Finding& f) {
        const int rank = f.file.isEmpty() ? 0 : f.file == PKGBUILD ? 1 : 2;
        return std::tuple<int, bool, int, const QString&, int>(-std::to_underlying(f.severity), !f.fresh, rank, f.file, f.line);
    });
}

QString severityName(Severity severity) {
    static constexpr std::array NAMES = {QStringView(u"info"), QStringView(u"warning"), QStringView(u"danger")};
    return NAMES.at(static_cast<std::size_t>(severity)).toString();
}

QJsonObject toJson(const Finding& finding) {
    return {
        {u"id"_s, finding.id},
        {u"severity"_s, severityName(finding.severity)},
        {u"file"_s, finding.file},
        {u"line"_s, finding.line},
        {u"title"_s, finding.title},
        {u"detail"_s, finding.detail},
        {u"excerpt"_s, finding.excerpt},
        {u"new"_s, finding.fresh},
    };
}

}  // namespace pkgscan
