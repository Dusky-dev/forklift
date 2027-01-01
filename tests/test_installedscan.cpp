// SPDX-License-Identifier: GPL-3.0-or-later
#include "installedscan.hpp"

#include <QFile>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class TestInstalledScan : public QObject {
    Q_OBJECT

 private slots:
    void init() {
        QVERIFY(m_home.isValid());
        qputenv("XDG_CACHE_HOME", QFile::encodeName(m_home.filePath(u"cache"_s)));
        QCoreApplication::setOrganizationName(u"Test"_s);
        QCoreApplication::setApplicationName(u"installedscan"_s);
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, m_home.filePath(u"config"_s));
        QSettings().clear();
    }

    void findingsLast() {
        const auto path = m_home.filePath(u"program"_s);
        InstalledFinding finding;
        finding.kind    = u"program"_s;
        finding.id      = path;
        finding.name    = u"program"_s;
        finding.file    = path;
        finding.hits    = {u"One"_s, u"Two"_s};
        finding.sha256  = u"abc"_s;
        finding.changed = 1'000'000'000;
        write(path, finding.changed);
        QCOMPARE(InstalledScan::load(InstalledScan::save({finding})), QList<InstalledFinding>{finding});
        QVERIFY(InstalledScan::load("nonsense").isEmpty());
        QSettings().setValue(u"scan/installedFindings"_s, InstalledScan::save({finding}));

        {
            InstalledScan scan;
            QVERIFY(scan.isDue());  // never done
            scan.prune();
            QCOMPARE(scan.findings(), QList<InstalledFinding>{finding});
            auto one = finding;
            one.hits = {u"One"_s};
            scan.ignore(one);
            QCOMPARE(scan.findings().constFirst().hits, QStringList{u"Two"_s});
        }
        InstalledScan scan;  // after a restart
        QCOMPARE(scan.findings().constFirst().hits, QStringList{u"Two"_s});
        scan.ignore(scan.findings().constFirst());
        QVERIFY(scan.findings().isEmpty());

        // another version of the file is another matter
        write(path, finding.changed + 1);
        scan.prune();
        QVERIFY(InstalledScan::load(QSettings().value(u"scan/installedFindings"_s).toByteArray()).isEmpty());
    }

    void program() {
        if (!filescan::available()) {
            QSKIP("needs clamav");
        }
        const auto path = m_home.filePath(u"bad"_s);
        const QByteArray stem = "hidden_";
        write(path, 1'000'000'000, "x" + stem + "pids y" + stem + "names z" + stem + "inodes");
        InstalledScan scan;
        QSignalSpy changed(&scan, &InstalledScan::changed);
        scan.start({.packages = {}, .apps = {{.kind = u"program"_s, .name = u"Bad"_s, .file = path}, {.kind = u"appimage"_s, .name = u"Image"_s, .file = path}}});
        QVERIFY(scan.running());
        QTRY_VERIFY_WITH_TIMEOUT(!scan.running() && changed.count() > 1, 60000);
        QCOMPARE(scan.problem(), QString());
        QVERIFY(!scan.isDue());
        QCOMPARE(scan.findings().size(), 2);
        QCOMPARE(scan.findings().constFirst().name, u"Bad"_s);
        QCOMPARE(scan.findings().constFirst().sha256.size(), 64);
        QCOMPARE(scan.findings().constLast().kind, u"appimage"_s);
    }

 private:
    static void write(const QString& path, qint64 changed, const QByteArray& text = "x") {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
        file.flush();
        QVERIFY(file.setFileTime(QDateTime::fromSecsSinceEpoch(changed), QFileDevice::FileModificationTime));
    }

    QTemporaryDir m_home;
};

QTEST_GUILESS_MAIN(TestInstalledScan)
#include "test_installedscan.moc"
