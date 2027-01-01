// SPDX-License-Identifier: GPL-3.0-or-later
#include "filescan.hpp"

#include <QDir>
#include <QDirListing>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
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
        QCOMPARE(read.files.size(), 3);
        QCOMPARE(read.files.constFirst(), (filescan::Hit{u"/tmp/a b: c/x"_s, u"Win.Test.EICAR_HDB-1"_s}));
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

    void scriptsThatCannotStart() {
        QTemporaryDir folder;
        const auto script = [&folder](const char* name, const char* text, bool executable = true) {
            QFile file(folder.filePath(QString::fromLatin1(name)));
            if (file.open(QIODevice::WriteOnly)) {
                file.write(text);
                file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | (executable ? QFile::ExeOwner : QFile::Permission()));
            }
            return file.fileName();
        };
        QCOMPARE(filescan::startObstacle(script("fine", "#! /bin/sh -e\n")), QString());
        QCOMPARE(filescan::startObstacle(script("binary", "\x7f" "ELF")), QString());
        QVERIFY(filescan::startObstacle(folder.filePath(u"gone"_s)).contains(u"is missing"_s));
        QVERIFY(filescan::startObstacle(script("plain", "#!/bin/sh\n", false)).contains(u"may not be executed"_s));
        const auto broken = filescan::startObstacle(script("broken", "#!/gone/bash\n"));
        QVERIFY2(broken.contains(u"/gone/bash does not exist"_s) && !broken.contains(u"link"_s), qPrintable(broken));
    }

    // The app is scanned by its own rules when it updates itself, and by those of the version
    // that is installed. So what a rule looks for must not be in any file that is installed.
    void installedFilesAreNoFindings() {
        QList<QByteArray> sought;
        static const QRegularExpression string(u"^\\s*\\$\\w*\\s*=\\s*(.*)$"_s, QRegularExpression::MultilineOption);
        static const QRegularExpression bytes(u"^\\{((?:\\s*[0-9a-f]{2})+)\\s*\\}$"_s);
        for (const auto& match : string.globalMatch(QString::fromLatin1(filescan::rules()))) {
            const auto hex = bytes.match(match.captured(1));
            // anything else would be in the program as it is, or could not be looked for here
            QVERIFY2(hex.hasMatch(), qPrintable(u"not written as plain numbers: "_s + match.captured(1)));
            sought << QByteArray::fromHex(hex.captured(1).toLatin1());
        }
        QVERIFY(!sought.isEmpty());

        QTemporaryDir root;
        QProcess install;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"DESTDIR"_s, root.path());
        install.setProcessEnvironment(environment);
        install.start(u"" CMAKE_PROGRAM ""_s, {u"--install"_s, u"" BUILD_DIR ""_s});
        QVERIFY(install.waitForFinished(120000));
        QVERIFY2(install.exitCode() == 0, install.readAllStandardError().constData());

        int files = 0;
        for (const auto& entry : QDirListing(root.path(), QDirListing::IteratorFlag::Recursive | QDirListing::IteratorFlag::FilesOnly)) {
            QFile file(entry.filePath());
            QVERIFY(file.open(QIODevice::ReadOnly));
            const auto content = file.readAll();
            ++files;
            for (const auto& text : std::as_const(sought)) {
                QVERIFY2(!content.contains(text), qPrintable(entry.filePath().sliced(root.path().size()) + u" holds "_s + QString::fromLatin1(text)));
            }
        }
        QVERIFY(files > 0);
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

    void installedFiles() {
        if (!filescan::available()) {
            QSKIP("needs clamav");
        }
        QTemporaryDir dir;
        const auto write = [&dir](const QString& name, const QByteArray& text) {
            QFile file(dir.filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(text);
        };
        const QByteArray stem = "hidden_";
        write(u"a bad one: x"_s, "x" + stem + "pids y" + stem + "names z" + stem + "inodes");
        write(u"good"_s, "x");
        QVERIFY(QFile::link(dir.filePath(u"a bad one: x"_s), dir.filePath(u"link"_s)));
        const auto report = filescan::scanFiles({dir.filePath(u"good"_s), dir.filePath(u"gone"_s), dir.filePath(u"link"_s), dir.filePath(u"a bad one: x"_s)});
        QVERIFY2(report.scanned, qPrintable(report.note));
        QCOMPARE(report.hits, (QList<filescan::Hit>{{dir.filePath(u"a bad one: x"_s), u"YARA.AUR_2026_rootkit"_s}}));
        QVERIFY(filescan::scanFiles({}).scanned);
        QVERIFY(!filescan::scanFiles({dir.filePath(u"good"_s)}, [] { return true; }).scanned);
    }

 private:
    QTemporaryDir m_home;
};

QTEST_GUILESS_MAIN(TestFilescan)
#include "test_filescan.moc"
