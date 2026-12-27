// SPDX-License-Identifier: GPL-3.0-or-later
#include "textsearch.hpp"

#include <QVarLengthArray>

#include <array>
#include <numeric>

namespace {

constexpr int TOO_FAR = 1000;

bool startsWord(QStringView text, qsizetype position) {
    return position == 0 || !text.at(position - 1).isLetterOrNumber();
}

bool containsWordStart(QStringView text, QStringView word) {
    for (auto at = text.indexOf(word); at >= 0; at = text.indexOf(word, at + 1)) {
        if (startsWord(text, at)) {
            return true;
        }
    }
    return false;
}

/// One or two letters are inside nearly every name, so they have to start a word.
bool hasWord(QStringView name, QStringView word) {
    return word.size() < 3 ? containsWordStart(name, word) : name.contains(word);
}

/// Whether `squeezed` is in the text from the start of a word on, when the spaces of the text are ignored.
int rankSqueezed(QStringView text, QStringView squeezed) {
    int best = TextSearch::None;
    for (qsizetype start = 0; start < text.size(); ++start) {
        if (!startsWord(text, start) || text.at(start) != squeezed.front()) {
            continue;
        }
        qsizetype matched = 0;
        auto at           = start;
        for (; at < text.size() && matched < squeezed.size(); ++at) {
            if (text.at(at) == squeezed.at(matched)) {
                ++matched;
            } else if (text.at(at) != u' ') {
                break;
            }
        }
        if (matched == squeezed.size()) {
            if (start == 0 && at == text.size()) {
                return TextSearch::Exact;
            }
            best = TextSearch::WordsInName;
        }
    }
    return best;
}

/// How many letters may be wrong in a word.
int tolerance(qsizetype length) {
    return length < 4 ? 0 : length < 8 ? 1 : 2;
}

/// The letters to add, drop, replace or swap with their neighbour to get from `typed` to `word`,
/// or, with `unfinished`, to the start of it. TOO_FAR when that is more than its length allows.
int typoDistance(QStringView typed, QStringView word, bool unfinished) {
    const int allowed = tolerance(typed.size());
    if (allowed == 0 || word.size() < 2 || word.size() + allowed < typed.size() || (!unfinished && word.size() > typed.size() + allowed)) {
        return TOO_FAR;
    }
    // people get the first letter right, and going by it leaves out most of the unrelated words
    const bool swapped = typed.at(0) == word.at(1) && typed.at(1) == word.at(0);
    if (typed.front() != word.front() && !swapped) {
        return TOO_FAR;
    }
    const auto width = std::min(word.size(), typed.size() + allowed);
    std::array<QVarLengthArray<int, 64>, 3> rows;  // two back, the last one and the current one
    for (auto& row : rows) {
        row.resize(width + 1);
    }
    std::iota(rows[1].begin(), rows[1].end(), 0);
    for (qsizetype i = 1; i <= typed.size(); ++i) {
        rows[2][0] = static_cast<int>(i);
        for (qsizetype j = 1; j <= width; ++j) {
            const bool same = typed.at(i - 1) == word.at(j - 1);
            int distance    = std::min({rows[1][j] + 1, rows[2][j - 1] + 1, rows[1][j - 1] + (same ? 0 : 1)});
            if (i > 1 && j > 1 && typed.at(i - 1) == word.at(j - 2) && typed.at(i - 2) == word.at(j - 1)) {
                distance = std::min(distance, rows[0][j - 2] + 1);
            }
            rows[2][j] = distance;
        }
        std::ranges::rotate(rows, rows.begin() + 1);
    }
    const int distance = unfinished ? *std::ranges::min_element(rows[1]) : rows[1].back();
    return distance <= allowed ? distance : TOO_FAR;
}

int closestWord(QStringView name, QStringView typed) {
    int best = TOO_FAR;
    for (const auto word : name.tokenize(u' ')) {
        // the start of a long word is enough, results should not vanish while one is being typed
        best = std::min(best, typoDistance(typed, word, typed.size() >= 5));
    }
    return best;
}

}  // namespace

QString TextSearch::fold(const QString& text) {
    auto folded = text.toLower();
    for (auto& c : folded) {
        if (c == u'-' || c == u'_' || c == u'.') {
            c = u' ';
        }
    }
    return std::move(folded).simplified();
}

TextSearch::TextSearch(const QString& query)
  : m_text(fold(query)), m_squeezed(QString(m_text).remove(u' ')), m_words(m_text.split(u' ', Qt::SkipEmptyParts)) { }

int TextSearch::rankName(const Key& key) const {
    if (isEmpty() || key.name == m_text || key.title == m_text) {
        return Exact;
    }
    const int squeezedName  = rankSqueezed(key.name, m_squeezed);
    const int squeezedTitle = rankSqueezed(key.title, m_squeezed);
    if (squeezedName == Exact || squeezedTitle == Exact) {
        return Exact;
    }
    if (key.name.startsWith(m_text) || key.title.startsWith(m_text)) {
        return NameStart;
    }
    if (key.name.contains(m_text) || key.title.contains(m_text)) {
        return InName;
    }
    const auto inName = [&key](const QString& word) { return hasWord(key.name, word) || hasWord(key.title, word); };
    return squeezedName != None || squeezedTitle != None || (m_words.size() > 1 && std::ranges::all_of(m_words, inName)) ? WordsInName : None;
}

int TextSearch::rank(const Key& key, bool typos) const {
    if (const int found = rankName(key); found != None) {
        return found;
    }
    if (key.summary.contains(m_text) || key.description.contains(m_text)) {
        return InText;
    }
    const auto anywhere = [&key](const QString& word) {
        return hasWord(key.name, word) || hasWord(key.title, word) || containsWordStart(key.summary, word) || containsWordStart(key.description, word);
    };
    if (m_words.size() > 1 && std::ranges::all_of(m_words, anywhere)) {
        return WordsInText;
    }
    return typos ? rankTypos(key) : None;
}

int TextSearch::rankTypos(const Key& key) const {
    int whole = TOO_FAR;
    for (const auto& name : {key.name, key.title}) {
        whole = std::min(whole, typoDistance(m_squeezed, QString(name).remove(u' '), false));
    }
    if (whole != TOO_FAR) {
        return WHOLE_TYPO + whole;
    }
    int total = 0;
    for (const auto& word : m_words) {
        if (hasWord(key.name, word) || hasWord(key.title, word)) {
            continue;
        }
        const int distance = std::min(closestWord(key.name, word), closestWord(key.title, word));
        if (distance == TOO_FAR) {
            return None;
        }
        total += distance;
    }
    return WORD_TYPO + total;
}
