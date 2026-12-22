// SPDX-License-Identifier: GPL-3.0-or-later
#include "launcher.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class TestLauncher : public QObject {
    Q_OBJECT

 private slots:
    void init() {
        QVERIFY(QDir(m_dir.path()).mkpath(u"share/applications"_s));
        QVERIFY(QDir(m_dir.path()).mkpath(u"bin"_s));
        qputenv("PATH", m_dir.filePath(u"bin"_s).toUtf8());
    }

    void picksTheEntryOfThePackage() {
        const auto helper = entry(u"a-handler"_s, "Exec=handler %U\nNoDisplay=true\n");
        const auto writer = entry(u"b-writer"_s, "Exec=suite --writer\n");
        const auto suite  = entry(u"org.example.Suite"_s, "Exec=suite\n");
        const auto link   = entry(u"c-link"_s, "URL=https://example.org\n", "Link");
        const QStringList files{u"/usr/bin/suite"_s, helper, link, writer, suite};
        QCOMPARE(launcher::menuEntry(files, u"suite"_s), suite);
        QCOMPARE(launcher::menuEntry(files, u"other"_s), writer);
        QCOMPARE(launcher::menuEntry({u"/usr/bin/suite"_s, helper, link}, u"suite"_s), QString());
        QCOMPARE(launcher::menuEntry({m_dir.filePath(u"share/applications/gone.desktop"_s)}, u"gone"_s), QString());
    }

    void readsTheCommand() {
        QCOMPARE(launcher::commandOf(entry(u"plain"_s, "Exec=\"/opt/my app/run\" --new %U\n")),
            (QStringList{u"/opt/my app/run"_s, u"--new"_s}));
        const auto monitor = entry(u"monitor"_s, "Exec=monitor\nTerminal=true\n");
        QVERIFY(launcher::commandOf(monitor).isEmpty());
        const auto konsole = program(u"konsole"_s, "");
        QCOMPARE(launcher::commandOf(monitor), (QStringList{konsole, u"-e"_s, u"monitor"_s}));
    }

    void starts() {
        const auto mark = m_dir.filePath(u"started"_s);
        QVERIFY(launcher::start({program(u"app"_s, "echo \"$1\" > \"$2\""), u"two words"_s, mark}));
        QFile file(mark);
        QTRY_VERIFY(file.exists() && file.size() > 0);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("two words\n"));
        QVERIFY(!launcher::start({m_dir.filePath(u"bin/missing"_s)}));
        QVERIFY(!launcher::start({}));
    }

 private:
    QString write(const QString& name, const QByteArray& text) const {
        QFile file(m_dir.filePath(name));
        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size()) {
            qFatal("cannot write the test file");
        }
        return file.fileName();
    }
    QString entry(const QString& id, const QByteArray& keys, const QByteArray& type = "Application") const {
        return write(u"share/applications/"_s + id + u".desktop"_s, "[Desktop Entry]\nType=" + type + "\nName=Test\n" + keys);
    }
    QString program(const QString& name, const QByteArray& script) const {
        const auto path = write(u"bin/"_s + name, "#!/bin/sh\n" + script + "\n");
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        return path;
    }

    QTemporaryDir m_dir;
};

QTEST_GUILESS_MAIN(TestLauncher)
#include "test_launcher.moc"
