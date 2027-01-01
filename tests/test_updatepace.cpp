// SPDX-License-Identifier: GPL-3.0-or-later
#include "updatepace.hpp"

#include <QDateTime>
#include <QHash>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class TestUpdatePace : public QObject {
    Q_OBJECT

 private slots:
    void dueDate() {
        const QDate last(2026, 12, 28);
        QCOMPARE(UpdatePace::dueDate(last, 7, last), QDate(2027, 1, 4));
        QCOMPARE(UpdatePace::dueDate(last, 7, QDate(2027, 1, 3)), QDate(2027, 1, 4));
        QVERIFY(!UpdatePace::dueDate(last, 7, QDate(2027, 1, 4)).isValid());
        QVERIFY(!UpdatePace::dueDate(last, 0, last).isValid());
        QVERIFY(!UpdatePace::dueDate({}, 7, last).isValid());
        QVERIFY(!UpdatePace::dueDate(last.addDays(1), 7, last).isValid());  // a wrong clock
    }

    void waitsUntilItIsDue() {
        const QTemporaryDir folder;
        QSettings settings(folder.filePath(u"settings"_s), QSettings::IniFormat);
        const auto now = QDateTime::currentDateTime();
        QHash<QString, qint64> last{{u"pacman:new"_s, now.addDays(-2).toSecsSinceEpoch()}, {u"pacman:old"_s, now.addDays(-20).toSecsSinceEpoch()}};
        UpdatePace pace(settings, [&last](const QString& key) { return last.value(key); });
        QSignalSpy waiting(&pace, &UpdatePace::waitingChanged);

        pace.setDays(u"pacman:new"_s, 7);
        QVERIFY(pace.isWaiting(u"pacman:new"_s));
        QCOMPARE(waiting.size(), 1);
        pace.setDays(u"pacman:old"_s, 7);
        pace.setDays(u"pacman:unknown"_s, 7);
        QVERIFY(!pace.isWaiting(u"pacman:old"_s));
        QVERIFY(!pace.isWaiting(u"pacman:unknown"_s));
        QCOMPARE(waiting.size(), 1);

        // it was updated, so the days start again
        last[u"pacman:old"_s] = now.toSecsSinceEpoch();
        pace.refresh();
        QVERIFY(pace.isWaiting(u"pacman:old"_s));

        pace.setDays(u"pacman:new"_s, 2);
        QVERIFY(!pace.isWaiting(u"pacman:new"_s));
        pace.setDays(u"pacman:old"_s, 0);
        QVERIFY(pace.waiting().isEmpty());
    }

    void isRemembered() {
        const QTemporaryDir folder;
        QSettings settings(folder.filePath(u"settings"_s), QSettings::IniFormat);
        const auto never = [](const QString&) { return qint64{0}; };
        const auto path  = u"clone:/home/user/My Projects/a, b"_s;
        {
            UpdatePace pace(settings, never);
            pace.setDays(path, 14);
            pace.setDays(u"pacman:gone"_s, 3);
            pace.setDays(u"pacman:gone"_s, 0);
            pace.setDays(u"pacman:long"_s, 100000);
        }
        const UpdatePace pace(settings, never);
        QCOMPARE(pace.days(), (QVariantMap{{path, 14}, {u"pacman:long"_s, UpdatePace::maxDays()}}));
    }
};

QTEST_GUILESS_MAIN(TestUpdatePace)
#include "test_updatepace.moc"
