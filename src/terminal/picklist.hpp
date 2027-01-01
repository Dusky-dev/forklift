// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "console.hpp"

#include <QList>
#include <QString>
#include <QStringList>

#include <functional>

namespace terminal {

/// One thing in a list to pick from.
struct Row {
    QString key;     ///< what it is known by; in a menu the letter that picks it
    QString source;  ///< shown before the name: "extra"
    QString name;
    QString version;
    QString note;  ///< such as "installed"
    QString summary;
};

/// A key press: one of the special keys, or text that was typed.
struct Key {
    enum Code : std::uint8_t { Text, Up, Down, PageUp, PageDown, Home, End, Enter, Tab, Backspace, Clear, All, Escape };
    Code code = Text;
    QString text;

    bool operator==(const Key&) const = default;
};

/// Takes the key presses from the start of `bytes`, which came from the terminal. What could be
/// the start of a longer one stays there, unless nothing more came and it is `complete`.
[[nodiscard]] QList<Key> takeKeys(QByteArray& bytes, bool complete);

/// How many columns `text` takes in the terminal.
[[nodiscard]] int columnsOf(const QString& text);
/// `text` in exactly `columns`: cut off with an ellipsis, or filled up with spaces.
[[nodiscard]] QString fitted(const QString& text, int columns);
/// `text` in lines of at most `columns`.
[[nodiscard]] QStringList wrapped(const QString& text, int columns);

/// A list that is narrowed down by typing and picked from with the keyboard. It only knows which
/// keys were pressed and what the screen looks like then, and nothing of a terminal.
class PickList {
 public:
    enum class Kind : std::uint8_t {
        Menu,  ///< a letter picks its row
        One,
        Many,  ///< Tab ticks rows
    };
    enum class Outcome : std::uint8_t { None, Typed, Picked, Left };

    PickList(Kind kind, QString title, QString verb) : m_kind(kind), m_title(std::move(title)), m_verb(std::move(verb)) { }

    [[nodiscard]] const QString& query() const { return m_query; }
    [[nodiscard]] const QList<Row>& rows() const { return m_rows; }
    /// Stays on the same row if it is still there and the user moved to it.
    void setRows(const QList<Row>& rows);
    [[nodiscard]] const Row* current() const { return m_current < m_rows.size() ? &m_rows.at(m_current) : nullptr; }

    Outcome press(const Key& key);
    /// The keys of the ticked rows, in the order they were ticked, or else of the current one.
    [[nodiscard]] QStringList picked() const;

    /// The lines of a screen of that size. `details` tells about the current row, and `status`
    /// what goes on.
    [[nodiscard]] QStringList draw(const Console& console, int columns, int lines, const QStringList& details, const QString& status);

 private:
    void move(qsizetype to);
    [[nodiscard]] QString drawRow(const Console& console, qsizetype index, int columns) const;

    Kind m_kind;
    QString m_title;
    QString m_verb;  ///< what Enter does
    QString m_query;
    QList<Row> m_rows;
    QStringList m_ticked;
    qsizetype m_current = 0;
    qsizetype m_top     = 0;
    qsizetype m_page    = 1;  ///< rows that fitted the last time
    bool m_moved        = false;
};

/// Shows a PickList on the whole terminal until something is picked.
class Picker {
 public:
    struct Source {
        std::function<QList<Row>(const QString& query)> rows;
        std::function<QStringList(const Row& row)> details = {};
        std::function<void(const QString& query)> settled  = {};  ///< the typing paused
        std::function<QString()> status                    = {};  ///< what goes on
    };

    Picker(const Console& console, PickList list, Source source) : m_console(console), m_list(std::move(list)), m_source(std::move(source)) { }

    /// The keys of what was picked; none when the user left.
    [[nodiscard]] QStringList run();
    /// The rows are to be asked for again, as there may be others now.
    void refresh() { m_stale = true; }

 private:
    const Console& m_console;
    PickList m_list;
    Source m_source;
    bool m_stale = true;
};

}  // namespace terminal
