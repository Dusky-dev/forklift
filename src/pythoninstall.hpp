// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pythonenvironments.hpp"

namespace python {

/// Puts packages into the environment of a project that has no list of uv. uv installs all of them
/// or none, so what can't be resolved or built is left out, and the others are tried again.
class Install final : public Attempts {
 public:
    explicit Install(ProjectChange change);

    bool begin() override;
    [[nodiscard]] QStringList arguments() const override;
    [[nodiscard]] bool looking() const override { return m_search != Search::None; }
    bool next(bool success, const QString& output) override;
    [[nodiscard]] bool succeeded() const override { return m_done; }
    [[nodiscard]] bool nothingLeft() const override { return m_items.isEmpty(); }
    [[nodiscard]] QList<Skipped> skipped() const override { return m_skipped; }

 private:
    struct Item {
        QString id;
        QString name;
        QString version;
        QString request;  ///< as uv takes it
    };
    void collect();
    /// Leaves out what does not go with the packages that stay, and writes down what these ask for.
    bool prepare();
    void drop(qsizetype index, const QString& reason);
    /// Halves what is left to search. Whether there is something to try for that.
    bool halve();

    ProjectChange m_change;
    QList<Item> m_items;
    QList<Skipped> m_skipped;
    bool m_done = false;

    /// uv names a conflict in its own words, often without what was asked for. So the first item
    /// with which it finds no solution is looked for, and then the one that it does not go with.
    enum class Search : std::uint8_t { None, Culprit, Partner } m_search = Search::None;
    qsizetype m_works   = 0;  ///< with so many of the first items there is a solution
    qsizetype m_fails   = 0;  ///< and with so many there is none
    qsizetype m_tried   = 0;
    qsizetype m_culprit = 0;
};

}  // namespace python
