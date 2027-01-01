// SPDX-License-Identifier: GPL-3.0-or-later
#include "picklist.hpp"
#include "arguments.hpp"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHash>
#include <QSize>
#include <QSocketNotifier>
#include <QTimer>

#include <algorithm>
#include <cwchar>
#include <ranges>
#include <utility>

#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

struct Text {
    Q_DECLARE_TR_FUNCTIONS(terminal)
};

using terminal::Key;
using Tone = terminal::Console::Tone;

constexpr int WIDE       = 100;  ///< columns from which the details have room beside the list
constexpr int TALL       = 18;   ///< lines from which they have room below it
constexpr int SETTLED_MS = 350;
constexpr int ESCAPE_MS  = 60;  ///< after which Esc was the key, and not the start of another one
constexpr int TICK_MS    = 30;

int columnsOfCharacter(char32_t character) {
    return std::max(0, ::wcwidth(static_cast<wchar_t>(character)));
}

/// One line, as it can be shown in a list.
QString singleLine(const QString& text) {
    return terminal::harmless(text).simplified();
}

/// Keeps the terminal for itself: a screen of its own, and each key right when it is pressed.
class FullScreen {
 public:
    FullScreen() {
        ::tcgetattr(STDIN_FILENO, &m_before);
        auto raw = m_before;
        raw.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO | ISIG | IEXTEN);
        raw.c_iflag &= ~static_cast<tcflag_t>(IXON | ICRNL);
        raw.c_cc[VMIN]  = 0;
        raw.c_cc[VTIME] = 0;
        ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
        send("\x1b[?1049h\x1b[?25l\x1b[?7l");  // another screen, no cursor, no wrapping
    }
    ~FullScreen() {
        send("\x1b[?7h\x1b[?25h\x1b[?1049l");
        ::tcsetattr(STDIN_FILENO, TCSAFLUSH, &m_before);
    }
    Q_DISABLE_COPY_MOVE(FullScreen)

    static void send(const QByteArray& bytes) {
        std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stdout);
        std::fflush(stdout);
    }
    static QSize size() {
        winsize now{};
        if (::ioctl(STDOUT_FILENO, TIOCGWINSZ, &now) != 0 || now.ws_col == 0 || now.ws_row == 0) {
            return {80, 24};
        }
        return {now.ws_col, now.ws_row};
    }

 private:
    termios m_before{};
};

}  // namespace

QList<Key> terminal::takeKeys(QByteArray& bytes, bool complete) {
    static const QHash<QByteArray, Key::Code> sequences{
        {"[A", Key::Up}, {"OA", Key::Up}, {"[B", Key::Down}, {"OB", Key::Down}, {"[5~", Key::PageUp}, {"[6~", Key::PageDown},
        {"[H", Key::Home}, {"OH", Key::Home}, {"[1~", Key::Home}, {"[7~", Key::Home},
        {"[F", Key::End}, {"OF", Key::End}, {"[4~", Key::End}, {"[8~", Key::End},
    };
    static const QHash<char, Key::Code> controls{
        {'\r', Key::Enter}, {'\n', Key::Enter}, {'\t', Key::Tab}, {'\x7f', Key::Backspace}, {'\b', Key::Backspace},
        {'\x15', Key::Clear}, {'\x17', Key::Clear}, {'\x01', Key::All}, {'\x03', Key::Escape}, {'\x04', Key::Escape},
        {'\x10', Key::Up}, {'\x0e', Key::Down},
    };
    QList<Key> keys;
    while (!bytes.isEmpty()) {
        const char first = bytes.front();
        if (first == '\x1b') {
            if (bytes.size() == 1) {
                if (!complete) {
                    break;
                }
                keys << Key{Key::Escape, {}};
                bytes.clear();
                break;
            }
            if (bytes.at(1) != '[' && bytes.at(1) != 'O') {
                keys << Key{Key::Escape, {}};
                bytes.remove(0, 1);
                continue;
            }
            // up to the letter or ~ that ends it
            qsizetype end = 2;
            while (end < bytes.size() && (bytes.at(end) < '@' || bytes.at(end) > '~')) {
                ++end;
            }
            if (end == bytes.size()) {
                if (complete) {
                    bytes.clear();
                }
                break;
            }
            if (const auto code = sequences.constFind(bytes.sliced(1, end)); code != sequences.cend()) {
                keys << Key{*code, {}};
            }
            bytes.remove(0, end + 1);
            continue;
        }
        if (static_cast<unsigned char>(first) < 0x20 || first == '\x7f') {
            if (const auto code = controls.constFind(first); code != controls.cend()) {
                keys << Key{*code, {}};
            }
            bytes.remove(0, 1);
            continue;
        }
        // text, of which the last character may not have come as a whole
        qsizetype end = 0;
        while (end < bytes.size() && (static_cast<unsigned char>(bytes.at(end)) >= 0x20 && bytes.at(end) != '\x7f')) {
            ++end;
        }
        if (end == bytes.size() && !complete) {
            qsizetype start = end - 1;
            while (start > 0 && (static_cast<unsigned char>(bytes.at(start)) & 0xC0) == 0x80) {
                --start;
            }
            const auto lead   = static_cast<unsigned char>(bytes.at(start));
            const int expects = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
            if (end - start < expects) {
                end = start;
            }
        }
        if (end == 0) {
            break;
        }
        keys << Key{Key::Text, QString::fromUtf8(bytes.first(end))};
        bytes.remove(0, end);
    }
    return keys;
}

int terminal::columnsOf(const QString& text) {
    int columns = 0;
    for (const char32_t character : text.toUcs4()) {
        columns += columnsOfCharacter(character);
    }
    return columns;
}

QString terminal::fitted(const QString& text, int columns) {
    if (columns <= 0) {
        return {};
    }
    const int needed = columnsOf(text);
    if (needed <= columns) {
        return text + QString(columns - needed, u' ');
    }
    QString cut;
    int used = 0;
    for (const char32_t character : text.toUcs4()) {
        const int width = columnsOfCharacter(character);
        if (used + width > columns - 1) {
            break;
        }
        cut += QChar::fromUcs4(character);
        used += width;
    }
    return cut + u'…' + QString(columns - 1 - used, u' ');
}

QStringList terminal::wrapped(const QString& text, int columns) {
    QStringList lines;
    for (const auto& paragraph : text.split(u'\n')) {
        QString line;
        for (const auto& word : paragraph.split(u' ', Qt::SkipEmptyParts)) {
            if (!line.isEmpty() && columnsOf(line) + 1 + columnsOf(word) > columns) {
                lines << std::exchange(line, {});
            }
            line += (line.isEmpty() ? QString() : u" "_s) + word;
        }
        lines << line;
    }
    return lines;
}

// ---- the list

void terminal::PickList::setRows(const QList<Row>& rows) {
    const auto before = m_moved && current() != nullptr ? current()->key : QString();
    m_rows            = rows;
    qsizetype at      = 0;
    if (!before.isEmpty()) {
        const auto found = std::ranges::find(std::as_const(m_rows), before, &Row::key);
        at               = found == m_rows.cend() ? 0 : found - m_rows.cbegin();
    }
    m_moved = at > 0;
    m_current = at;
}

void terminal::PickList::move(qsizetype to) {
    m_current = std::clamp<qsizetype>(to, 0, std::max<qsizetype>(0, m_rows.size() - 1));
    m_moved   = true;
}

terminal::PickList::Outcome terminal::PickList::press(const Key& key) {
    const auto typed = [this](const QString& query) {
        if (m_kind == Kind::Menu || query == m_query) {
            return Outcome::None;
        }
        m_query = query;
        m_moved = false;  // the best match is the one to be on
        return Outcome::Typed;
    };
    switch (key.code) {
    case Key::Up: move(m_current - 1); break;
    case Key::Down: move(m_current + 1); break;
    case Key::PageUp: move(m_current - m_page); break;
    case Key::PageDown: move(m_current + m_page); break;
    case Key::Home: move(0); break;
    case Key::End: move(m_rows.size() - 1); break;
    case Key::Enter: return picked().isEmpty() ? Outcome::None : Outcome::Picked;
    case Key::Escape: return Outcome::Left;
    case Key::Backspace: return typed(m_query.chopped(m_query.isEmpty() ? 0 : m_query.back().isLowSurrogate() ? 2 : 1));
    case Key::Clear: return typed({});
    case Key::Tab:
        if (m_kind == Kind::Many && current() != nullptr) {
            if (const auto ticked = current()->key; !m_ticked.removeOne(ticked)) {
                m_ticked << ticked;
            }
            move(m_current + 1);
        }
        break;
    case Key::All:
        if (m_kind == Kind::Many) {
            const bool all = std::ranges::all_of(m_rows, [this](const Row& row) { return m_ticked.contains(row.key); });
            for (const auto& row : std::as_const(m_rows)) {
                if (all) {
                    m_ticked.removeOne(row.key);
                } else if (!m_ticked.contains(row.key)) {
                    m_ticked << row.key;
                }
            }
        }
        break;
    case Key::Text:
        if (m_kind == Kind::Menu) {
            const auto found = std::ranges::find_if(std::as_const(m_rows), [&](const Row& row) { return row.key.compare(key.text, Qt::CaseInsensitive) == 0; });
            if (found != m_rows.cend()) {
                move(found - m_rows.cbegin());
                return Outcome::Picked;
            }
            break;
        }
        return typed(m_query + harmless(key.text));
    }
    return Outcome::None;
}

QStringList terminal::PickList::picked() const {
    if (!m_ticked.isEmpty()) {
        return m_ticked;
    }
    return current() == nullptr ? QStringList{} : QStringList{current()->key};
}

QString terminal::PickList::drawRow(const Console& console, qsizetype index, int columns) const {
    const auto& row  = m_rows.at(index);
    const bool here  = index == m_current;
    QString line;
    int left = columns;
    const auto add = [&](const QString& text, Tone tone) {
        const auto shown = singleLine(text);
        if (left <= 0 || shown.isEmpty()) {
            return;
        }
        const auto part = columnsOf(shown) > left ? fitted(shown, left) : shown;
        line += console.paint(part, tone);
        left -= columnsOf(part);
    };
    const auto space = [&](int count = 1) {
        const int spaces = std::min(left, count);
        line += QString(spaces, u' ');
        left -= spaces;
    };
    add(here ? u"❯"_s : QString(), Tone::Warning);
    space(here ? 1 : 2);
    if (m_kind == Kind::Many) {
        const bool ticked = m_ticked.contains(row.key);
        add(ticked ? u"[x]"_s : u"[ ]"_s, ticked ? Tone::Good : Tone::Muted);
        space();
    } else if (m_kind == Kind::Menu) {
        add(row.key, Tone::Warning);
        space(2);
    }
    if (!row.source.isEmpty()) {
        add(row.source + u'/', Tone::Accent);
    }
    add(row.name, here || m_kind != Kind::Menu ? Tone::Bold : Tone::Plain);
    if (m_kind == Kind::Menu) {
        // what they do stands in a column of its own
        const auto widths = m_rows | std::views::transform([](const Row& each) { return columnsOf(each.name); });
        space(std::ranges::max(widths) - columnsOf(row.name));
    }
    for (const auto& [text, tone] : {std::pair(row.version, Tone::Good), std::pair(row.note, Tone::Warning), std::pair(row.summary, Tone::Muted)}) {
        if (!text.isEmpty()) {
            space(tone == Tone::Muted ? 2 : 1);
            add(text, tone);
        }
    }
    space(left);
    return line;
}

QStringList terminal::PickList::draw(const Console& console, int columns, int lines, const QStringList& details, const QString& status) {
    QStringList screen;
    screen << console.paint(fitted(m_ticked.isEmpty() ? m_title : Text::tr("%1: %2 ticked").arg(m_title).arg(m_ticked.size()), columns), Tone::Bold);
    if (m_kind == Kind::Menu) {
        screen << QString();
    } else {
        // the end of a long query is what is being typed
        auto shown = m_query;
        while (columnsOf(shown) > columns - 4 && !shown.isEmpty()) {
            shown.remove(0, 1);
        }
        screen << console.paint(u"> "_s, Tone::Accent) + console.paint(shown, Tone::Bold) + u"▏"_s;
    }
    const int room    = std::max(1, lines - static_cast<int>(screen.size()) - 1);
    const bool beside = !details.isEmpty() && columns >= WIDE;
    const bool below  = !details.isEmpty() && !beside && lines >= TALL;
    const int tall    = below ? std::max(3, room * 3 / 5) : room;
    const int width   = beside ? columns / 2 : columns;

    m_page = tall;
    m_top  = std::clamp(m_top, std::max<qsizetype>(0, m_current - tall + 1), m_current);
    m_top  = std::min(m_top, std::max<qsizetype>(0, m_rows.size() - tall));

    const int detailWidth = beside ? columns - width - 3 : columns;
    QStringList about;
    if (beside || below) {
        for (const auto& paragraph : details) {
            about << wrapped(harmless(paragraph).replace(u'\t', u' '), detailWidth);
        }
    }
    for (int i = 0; i < tall; ++i) {
        const auto index = m_top + i;
        auto line        = index < m_rows.size() ? drawRow(console, index, width)
            : i == 0                             ? console.paint(fitted(status.isEmpty() ? Text::tr("Nothing found.") : status, width), Tone::Muted)
                                                 : QString(beside ? width : 0, u' ');
        if (beside) {
            line += console.paint(u" │ "_s, Tone::Muted) + console.paint(fitted(about.value(i), detailWidth), i == 0 ? Tone::Bold : Tone::Plain);
        }
        screen << line;
    }
    if (below) {
        screen << console.paint(QString(columns, u'─'), Tone::Muted);
        for (int i = 0; i < room - tall - 1; ++i) {
            screen << console.paint(fitted(about.value(i), columns), i == 0 ? Tone::Bold : Tone::Plain);
        }
    }
    auto hint = m_kind == Kind::Menu ? Text::tr("↑↓ or a letter, Enter: %1, Esc: leave").arg(m_verb)
        : m_kind == Kind::Many       ? Text::tr("Type to search, ↑↓, Tab: tick, Ctrl+A: all, Enter: %1, Esc: back").arg(m_verb)
                                     : Text::tr("Type to search, ↑↓, Enter: %1, Esc: back").arg(m_verb);
    if (!status.isEmpty()) {
        hint.prepend(status + u"  "_s);
    }
    screen << console.paint(fitted(hint, columns), Tone::Muted);
    return screen;
}

// ---- the terminal

QStringList terminal::Picker::run() {
    const FullScreen screen;
    QEventLoop loop;
    QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
    QTimer tick;
    QByteArray bytes;
    QElapsedTimer last;    // since something came from the terminal
    QElapsedTimer typing;  // since the query changed
    QStringList result;
    QSize size;
    QString status;
    bool changed = true;
    typing.start();

    const auto handle = [&](bool complete) {
        for (const auto& key : takeKeys(bytes, complete)) {
            changed = true;
            switch (m_list.press(key)) {
            case PickList::Outcome::None: break;
            case PickList::Outcome::Typed:
                m_stale = true;
                typing.restart();
                break;
            case PickList::Outcome::Picked: result = m_list.picked(); [[fallthrough]];
            case PickList::Outcome::Left: loop.quit(); return;
            }
            if (m_stale) {
                // the next key is about what this one left
                m_list.setRows(m_source.rows(m_list.query()));
                m_stale = false;
            }
        }
    };
    const auto read = [&] {
        char buffer[4096];
        const auto got = ::read(STDIN_FILENO, buffer, sizeof buffer);
        if (got <= 0) {
            if (got == 0 || errno != EINTR) {
                loop.quit();  // the terminal is gone
            }
            return;
        }
        bytes.append(buffer, got);
        last.start();
        handle(false);
    };
    const auto update = [&] {
        if (!bytes.isEmpty() && last.hasExpired(ESCAPE_MS)) {
            handle(true);
        }
        if (typing.isValid() && typing.hasExpired(SETTLED_MS)) {
            typing.invalidate();
            if (m_source.settled) {
                m_source.settled(m_list.query());
            }
        }
        if (std::exchange(m_stale, false)) {
            m_list.setRows(m_source.rows(m_list.query()));
            changed = true;
        }
        const auto now = m_source.status ? m_source.status() : QString();
        changed        = changed || now != status || FullScreen::size() != size;
        if (!changed) {
            return;
        }
        changed = false;
        status  = now;
        size    = FullScreen::size();
        const auto* row    = m_list.current();
        const auto details = row != nullptr && m_source.details ? m_source.details(*row) : QStringList{};
        const auto lines   = m_list.draw(m_console, size.width(), size.height(), details, status);
        // over what is there, which doesn't flicker as clearing it first would
        FullScreen::send("\x1b[H" + lines.first(std::min<qsizetype>(lines.size(), size.height())).join("\x1b[K\r\n"_L1).toLocal8Bit() + "\x1b[K\x1b[J");
    };
    QObject::connect(&input, &QSocketNotifier::activated, &loop, read);
    QObject::connect(&tick, &QTimer::timeout, &loop, update);
    tick.start(TICK_MS);
    loop.exec();
    return result;
}
