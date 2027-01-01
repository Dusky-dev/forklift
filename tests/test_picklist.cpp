// SPDX-License-Identifier: GPL-3.0-or-later
#include "terminal/picklist.hpp"

#include <QTest>

using namespace Qt::StringLiterals;
using terminal::Key;
using terminal::PickList;

namespace {

QList<terminal::Row> rows(const QStringList& names) {
    QList<terminal::Row> rows;
    for (const auto& name : names) {
        rows.append({name, u"extra"_s, name, u"1.0"_s, {}, u"Something about "_s + name});
    }
    return rows;
}

}  // namespace

class TestPickList : public QObject {
    Q_OBJECT

 private slots:
    void readsKeys() {
        QByteArray bytes = "\x1b[A\x1bOB\x1b[6~\t\rgi\x7f\x01\x1b[99z";
        const QList<Key> expected{{Key::Up, {}}, {Key::Down, {}}, {Key::PageDown, {}}, {Key::Tab, {}}, {Key::Enter, {}}, {Key::Text, u"gi"_s},
            {Key::Backspace, {}}, {Key::All, {}}};
        QCOMPARE(terminal::takeKeys(bytes, false), expected);
        QVERIFY(bytes.isEmpty());
    }

    void waitsForTheRestOfAKey() {
        for (const QByteArray whole : {"\x1b[B", "ü", "日"}) {
            auto bytes = whole.first(whole.size() - 1);
            QVERIFY(terminal::takeKeys(bytes, false).isEmpty());
            bytes += whole.back();
            QCOMPARE(terminal::takeKeys(bytes, false).size(), 1);
        }
        QByteArray escape = "\x1b";
        QVERIFY(terminal::takeKeys(escape, false).isEmpty());
        QCOMPARE(terminal::takeKeys(escape, true), (QList<Key>{{Key::Escape, {}}}));
    }

    void fitsText() {
        QCOMPARE(terminal::fitted(u"gimp"_s, 6), u"gimp  "_s);
        QCOMPARE(terminal::fitted(u"libreoffice"_s, 6), u"libre…"_s);
        QCOMPARE(terminal::columnsOf(u"日本"_s), 4);
        QCOMPARE(terminal::columnsOf(terminal::fitted(u"日本語の"_s, 6)), 6);
        QCOMPARE(terminal::wrapped(u"one two three\nfour"_s, 8), (QStringList{u"one two"_s, u"three"_s, u"four"_s}));
    }

    void picksTheCurrentOrTheTicked() {
        PickList list(PickList::Kind::Many, u"Install"_s, u"install"_s);
        QCOMPARE(list.press({Key::Enter, {}}), PickList::Outcome::None);  // nothing there
        list.setRows(rows({u"a"_s, u"b"_s, u"c"_s}));
        QCOMPARE(list.picked(), QStringList{u"a"_s});
        list.press({Key::Down, {}});
        list.press({Key::Down, {}});
        list.press({Key::Tab, {}});
        // ticks stay when the rows are others
        QCOMPARE(list.press({Key::Text, u"x"_s}), PickList::Outcome::Typed);
        list.setRows(rows({u"x"_s, u"y"_s}));
        list.press({Key::Tab, {}});
        QCOMPARE(list.press({Key::Enter, {}}), PickList::Outcome::Picked);
        QCOMPARE(list.picked(), (QStringList{u"c"_s, u"x"_s}));
        list.press({Key::All, {}});
        QCOMPARE(list.picked(), (QStringList{u"c"_s, u"x"_s, u"y"_s}));
        list.press({Key::All, {}});
        QCOMPARE(list.picked(), QStringList{u"c"_s});
    }

    void staysOnTheRowWhenMoreAreFound() {
        PickList list(PickList::Kind::One, u"List"_s, u"open"_s);
        list.setRows(rows({u"a"_s, u"b"_s}));
        list.press({Key::Down, {}});
        list.setRows(rows({u"z"_s, u"a"_s, u"b"_s}));
        QCOMPARE(list.current()->key, u"b"_s);
        // a new query starts at the best match
        list.press({Key::Text, u"q"_s});
        list.setRows(rows({u"z"_s, u"b"_s}));
        QCOMPARE(list.current()->key, u"z"_s);
    }

    void letterPicksInAMenu() {
        PickList list(PickList::Kind::Menu, u"Menu"_s, u"open"_s);
        list.setRows(rows({u"u"_s, u"i"_s}));
        QCOMPARE(list.press({Key::Text, u"x"_s}), PickList::Outcome::None);
        QCOMPARE(list.press({Key::Text, u"I"_s}), PickList::Outcome::Picked);
        QCOMPARE(list.picked(), QStringList{u"i"_s});
    }

    void fillsTheScreenAndNoMore() {
        qputenv("NO_COLOR", "1");
        const terminal::Console console(false);
        QStringList names;
        for (int i = 0; i < 60; ++i) {
            names << u"package-with-a-long-name-%1"_s.arg(i);
        }
        names[2] = u"evil\x1b[2J\nname"_s;
        PickList list(PickList::Kind::Many, u"Install"_s, u"install"_s);
        list.setRows(rows(names));
        const QStringList details{u"title"_s, QString(200, u'x'), u"many words "_s.repeated(40)};
        for (const auto& [columns, lines] : {std::pair(140, 40), std::pair(80, 24), std::pair(30, 8), std::pair(5, 4)}) {
            const auto screen = list.draw(console, columns, lines, details, u"Searching…"_s);
            QCOMPARE(screen.size(), lines);
            for (const auto& line : screen) {
                QVERIFY2(terminal::columnsOf(line) <= columns, qPrintable(line));
                QVERIFY(!line.contains(u'\x1b') && !line.contains(u'\n'));
            }
        }
        // the current row is always on it
        list.press({Key::End, {}});
        QVERIFY(list.draw(console, 80, 10, {}, {}).join(u'\n').contains(u"❯ [ ] extra/package-with-a-long-name-59"_s));
    }
};

QTEST_GUILESS_MAIN(TestPickList)
#include "test_picklist.moc"
