// SPDX-License-Identifier: GPL-3.0-or-later
#include "filescan.hpp"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class TestFilescan : public QObject {
    Q_OBJECT

 private slots:
    void initTestCase() {
        // the rules and signatures of the user play no part
        QVERIFY(m_home.isValid());
        qputenv("XDG_CONFIG_HOME", QFile::encodeName(m_home.filePath(u"config"_s)));
        qputenv("XDG_CACHE_HOME", QFile::encodeName(m_home.filePath(u"cache"_s)));
    }

    void output() {
        const auto read = filescan::readOutput("/tmp/a b: c/x: Win.Test.EICAR_HDB-1 FOUND\n/tmp/y: YARA.AUR_2026_rootkit.UNOFFICIAL FOUND\n"
                                               "/tmp/z: YARA.AUR_2026_rootkit.UNOFFICIAL FOUND\n/tmp/big: Heuristics.Limits.Exceeded.MaxFileSize FOUND\n/tmp/q: OK\n");
        QCOMPARE(read.hits, (QStringList{u"Win.Test.EICAR_HDB-1"_s, u"YARA.AUR_2026_rootkit"_s}));
        QVERIFY(read.limited);
        QVERIFY(filescan::readOutput({}).hits.isEmpty());
    }

    void images() {
        QByteArray header(64, '\0');
        header.replace(0, 6, QByteArray("\x7f" "ELF\x02\x01"));
        header[0x29] = 0x10;  // the table starts at 0x1000
        header[0x3a] = 64;
        header[0x3c] = 3;
        QCOMPARE(filescan::imageOffset(header), 0x1000 + 3 * 64);
        QCOMPARE(filescan::imageOffset("#!/bin/sh"), 0);
    }

    void insidePackage() {
        if (!filescan::available() || QStandardPaths::findExecutable(u"bsdtar"_s).isEmpty()) {
            QSKIP("needs clamav");
        }
        QTemporaryDir dir;
        // the maps of the rootkit, put together here so that this file is no finding itself
        const auto write = [&dir](const QString& name, const QByteArray& text) {
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(text);
        };
        const QByteArray stem = "hidden_";
        write(u"bad"_s, "x" + stem + "pids y" + stem + "names z" + stem + "inodes");
        write(u"good"_s, "x" + stem + "pids");
        for (const auto* name : {"bad", "good"}) {
            const auto package = dir.filePath(QLatin1StringView(name) + ".pkg.tar.zst"_L1);
            QCOMPARE(QProcess::execute(u"bsdtar"_s, {u"--zstd"_s, u"-cf"_s, package, u"-C"_s, dir.path(), QLatin1StringView(name)}), 0);
            const auto report = filescan::scan(package);
            QVERIFY2(report.scanned, qPrintable(report.note));
            QCOMPARE(report.hits, name == "bad"_L1 ? QStringList{u"YARA.AUR_2026_rootkit"_s} : QStringList());
        }
    }

 private:
    QTemporaryDir m_home;
};

QTEST_GUILESS_MAIN(TestFilescan)
#include "test_filescan.moc"
