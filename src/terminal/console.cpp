// SPDX-License-Identifier: GPL-3.0-or-later
#include "console.hpp"
#include "arguments.hpp"

#include <QCoreApplication>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryFile>

#include <cerrno>
#include <csignal>
#include <cstdio>

#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(terminal)
};

volatile std::sig_atomic_t s_interrupted = 0;

void write(FILE* stream, const QString& text) {
    const auto bytes = text.toLocal8Bit();
    std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stream);
    std::fflush(stream);
}

}  // namespace

terminal::Console::Console(bool yes)
  : m_yes(yes), m_colored(::isatty(STDOUT_FILENO) == 1 && qEnvironmentVariableIsEmpty("NO_COLOR") && qEnvironmentVariable("TERM") != "dumb"_L1) { }

bool terminal::Console::interactive() {
    return ::isatty(STDIN_FILENO) == 1 && ::isatty(STDOUT_FILENO) == 1;
}

QString terminal::Console::paint(const QString& text, Tone tone) const {
    const auto clean = harmless(text);
    if (!m_colored || tone == Tone::Plain || clean.isEmpty()) {
        return clean;
    }
    const auto code = [tone] {
        switch (tone) {
        case Tone::Bold: return "1"_L1;
        case Tone::Muted: return "2"_L1;
        case Tone::Good: return "1;32"_L1;
        case Tone::Warning: return "1;33"_L1;
        case Tone::Danger: return "1;31"_L1;
        case Tone::Accent: return "1;36"_L1;
        case Tone::Plain: break;
        }
        return "0"_L1;
    }();
    return u"\x1b[%1m%2\x1b[0m"_s.arg(code, clean);
}

void terminal::Console::print(const QString& text) const {
    write(stdout, text + u'\n');
}

void terminal::Console::status(const QString& text) const {
    if (::isatty(STDERR_FILENO) == 1) {
        write(stderr, (m_colored ? paint(text, Tone::Muted) : harmless(text)) + u'\n');
    }
}

void terminal::Console::warn(const QString& text) const {
    write(stderr, paint(text, Tone::Warning) + u'\n');
}

void terminal::Console::fail(const QString& text) const {
    write(stderr, paint(text, Tone::Danger) + u'\n');
}

std::optional<QString> terminal::Console::read(const QString& question) const {
    write(stdout, question + u' ');
    QByteArray line;
    char character = 0;
    // nothing is read ahead: what follows may be for a program that asks as well
    while (true) {
        const auto got = ::read(STDIN_FILENO, &character, 1);
        if (got < 0 && errno == EINTR) {
            if (takeInterrupt()) {
                print();
                throw Interrupted{};
            }
            continue;
        }
        if (got <= 0) {
            print();
            return line.isEmpty() ? std::nullopt : std::optional(QString::fromLocal8Bit(line).trimmed());
        }
        if (character == '\n') {
            return QString::fromLocal8Bit(line).trimmed();
        }
        line += character;
    }
}

bool terminal::Console::ask(const QString& question, bool byDefault) const {
    const auto shown = paint(question, Tone::Bold) + (byDefault ? u" [Y/n]"_s : u" [y/N]"_s);
    if (m_yes) {
        print(shown + (byDefault ? u" y"_s : u" n"_s));
        return byDefault;
    }
    while (true) {
        const auto answer = read(shown);
        if (!answer) {
            return false;  // nobody is there to agree
        }
        if (answer->isEmpty()) {
            return byDefault;
        }
        if (const auto first = answer->toLower(); first == "y"_L1 || first == "yes"_L1) {
            return true;
        } else if (first == "n"_L1 || first == "no"_L1) {
            return false;
        }
        say(Text::tr("Answer y or n."));
    }
}

void terminal::Console::page(const QString& text) const {
    const auto less = QStandardPaths::findExecutable(u"less"_s);
    QTemporaryFile file;
    if (less.isEmpty() || !interactive() || !file.open() || file.write(text.toLocal8Bit()) < 0 || !file.flush()) {
        print(text);
        return;
    }
    QProcess process;
    process.setInputChannelMode(QProcess::ForwardedInputChannel);
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    process.start(less, {u"-R"_s, file.fileName()});
    process.waitForFinished(-1);
    (void)takeInterrupt();  // Ctrl+C in less is about what it shows
}

void terminal::Console::catchInterrupts() {
    struct sigaction action{};
    action.sa_handler = [](int) { s_interrupted = 1; };
    ::sigaction(SIGINT, &action, nullptr);
}

bool terminal::Console::takeInterrupt() {
    const bool interrupted = s_interrupted != 0;
    s_interrupted          = 0;
    return interrupted;
}
