// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <utility>

/// One query of a search field. Dashes, underscores and dots count as spaces, spaces may be left
/// out, the words may come in any order, and on request a name may differ by a typo.
class TextSearch {
 public:
    /// What is searched, each through fold().
    struct Key {
        QString name;
        QString title;
        QString summary;
        QString description;  ///< and whatever else describes it
    };

    /// How good a match is; lower is better. Typos come after WHOLE_TYPO, the closest ones first.
    enum Rank { None = 0, Exact, NameStart, InName, WordsInName, InText, WordsInText, WHOLE_TYPO = 10, WORD_TYPO = 20 };

    TextSearch() = default;
    explicit TextSearch(const QString& query);

    /// Lower case, and with single spaces for whatever separates words in names.
    [[nodiscard]] static QString fold(const QString& text);

    /// Nothing to look for: everything matches.
    [[nodiscard]] bool isEmpty() const { return m_words.isEmpty(); }

    /// How well the name or title matches, without typos; None if they don't.
    [[nodiscard]] int rankName(const Key& key) const;
    [[nodiscard]] int rank(const Key& key, bool typos) const;

    /// The matching items, the best first and otherwise in their order. Typos are only
    /// considered when no name matches as it was typed.
    template <typename T, typename KeyOf>
    [[nodiscard]] QList<const T*> find(const QList<T>& items, KeyOf keyOf) const {
        const bool typos = std::ranges::none_of(items, [&](const T& item) { return rankName(keyOf(item)) != None; });
        QList<std::pair<int, const T*>> ranked;
        for (const auto& item : items) {
            if (const int found = rank(keyOf(item), typos); found != None) {
                ranked.emplace_back(found, &item);
            }
        }
        std::ranges::stable_sort(ranked, {}, &std::pair<int, const T*>::first);
        QList<const T*> result;
        result.reserve(ranked.size());
        for (const auto& entry : std::as_const(ranked)) {
            result << entry.second;
        }
        return result;
    }

 private:
    [[nodiscard]] int rankTypos(const Key& key) const;

    QString m_text;      ///< the whole query
    QString m_squeezed;  ///< without spaces
    QStringList m_words;
};
