// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

#include <cstdint>
#include <optional>

namespace terminal {

/// Ctrl+C was pressed: unwinds to Session::perform().
struct Interrupted { };

/// Text that goes to the terminal and answers that come from it.
///
/// What is printed may come from anywhere, such as descriptions in the AUR, so all of it goes
/// through harmless(). Colours are only put around it here.
class Console {
 public:
    enum class Tone : std::uint8_t { Plain, Bold, Muted, Good, Warning, Danger, Accent };

    /// With `yes`, questions are answered with their default.
    explicit Console(bool yes);

    /// Input and output are both a terminal.
    [[nodiscard]] static bool interactive();
    [[nodiscard]] bool yes() const { return m_yes; }

    /// `text`, without control characters, in a colour if the terminal takes them.
    [[nodiscard]] QString paint(const QString& text, Tone tone) const;
    /// Prints `text` as it is, which may hold what paint() returned.
    void print(const QString& text = {}) const;
    void say(const QString& text, Tone tone = Tone::Plain) const { print(paint(text, tone)); }
    /// What goes on, which is no result: to the standard error stream, and only in a terminal.
    void status(const QString& text) const;
    void warn(const QString& text) const;
    void fail(const QString& text) const;

    /// The answer to `question` without spaces around it. None once there is no more input.
    [[nodiscard]] std::optional<QString> read(const QString& question) const;
    [[nodiscard]] bool ask(const QString& question, bool byDefault) const;
    /// Shows a long text, made with paint(), in less.
    void page(const QString& text) const;

    /// From now on Ctrl+C is noticed here instead of ending the program.
    static void catchInterrupts();
    /// Ctrl+C was pressed since the last call.
    [[nodiscard]] static bool takeInterrupt();

 private:
    bool m_yes;
    bool m_colored;
};

}  // namespace terminal
