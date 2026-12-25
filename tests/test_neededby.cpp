// SPDX-License-Identifier: GPL-3.0-or-later
#include "neededby.hpp"

#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

class NeededByTest : public QObject {
    Q_OBJECT

 private slots:
    void remembersWhatWasRemoved() {
        QTemporaryDir dir;
        const auto path = dir.filePath(u"sub/needed-by.json"_s);
        // studio needs libfoo, which needs libbar
        NeededBy(path).record({{u"libfoo"_s, {{u"studio"_s}}}, {u"libbar"_s, {{u"libfoo"_s}}}});

        NeededBy record(path);
        record.record({{u"libfoo"_s, {}}, {u"libbar"_s, {{u"libfoo"_s}}}});
        QCOMPARE(record.former(u"libfoo"_s), QStringList{u"studio"_s});
        // still needed by libfoo, but the app it came with is gone
        QCOMPARE(record.former(u"libbar"_s), QStringList{u"studio"_s});

        // the library in between goes too, and it stays on record
        NeededBy later(path);
        later.record({{u"libbar"_s, {}}});
        QCOMPARE(later.former(u"libbar"_s), (QStringList{u"studio"_s, u"libfoo"_s}));
        QVERIFY(later.former(u"libfoo"_s).isEmpty());
    }

    void listsNothingThatStillNeedsIt() {
        QTemporaryDir dir;
        NeededBy record(dir.filePath(u"needed-by.json"_s));
        record.record({{u"codec"_s, {{u"player"_s, true}, {u"editor"_s}}}});
        QVERIFY(record.former(u"codec"_s).isEmpty());
        record.record({{u"codec"_s, {{u"player"_s, true}}}});
        QCOMPARE(record.former(u"codec"_s), QStringList{u"editor"_s});
    }

    void ordersByRemoval() {
        QTemporaryDir dir;
        QFile log(dir.filePath(u"pacman.log"_s));
        QVERIFY(log.open(QIODevice::WriteOnly));
        log.write("[2026-12-01T10:00:00+0100] [ALPM] removed zeta (1.0-1)\n"
                  "[2026-12-02T10:00:00+0100] [ALPM] removed alpha (2.0-1)\n"
                  "[2026-12-02T10:00:00+0100] [PACMAN] Running 'pacman -R gamma'\n"
                  "[2026-12-03T10:00:00+0100] [ALPM] installed zeta (1.0-1)\n"
                  "[2026-12-04T10:00:00+0100] [ALPM] removed zeta (1.0-1)\n");
        log.close();
        const auto removals = NeededBy::removalsIn(log.fileName());
        QCOMPARE(removals.size(), 2);
        QVERIFY(removals.value(u"zeta"_s) > removals.value(u"alpha"_s));

        NeededBy record(dir.filePath(u"needed-by.json"_s));
        record.record({{u"lib"_s, {{u"alpha"_s}, {u"kept"_s}, {u"zeta"_s}}}});
        record.record({{u"lib"_s, {}}}, removals);
        QCOMPARE(record.former(u"lib"_s), (QStringList{u"alpha"_s, u"zeta"_s, u"kept"_s}));
    }

    void keepsTheListShort() {
        QTemporaryDir dir;
        NeededBy record(dir.filePath(u"needed-by.json"_s));
        QList<NeededBy::Needer> many;
        for (int i = 0; i < 40; ++i) {
            many.append({u"app%1"_s.arg(i)});
        }
        record.record({{u"base"_s, many}});
        record.record({{u"base"_s, {}}});
        QCOMPARE(record.former(u"base"_s).size(), NeededBy::MAX_NAMES);
    }
};

QTEST_GUILESS_MAIN(NeededByTest)
#include "test_neededby.moc"
