// SPDX-License-Identifier: GPL-3.0-or-later
#include "cloneclient.hpp"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace Qt::StringLiterals;

/// Clones for real, from a repository on this disk that git finds under an https address.
class TestClones : public QObject {
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_folder;
    QString m_origin;

    [[nodiscard]] QString at(const QString& name) const { return QDir(m_folder->path()).canonicalPath() + u'/' + name; }

    static QString git(const QString& directory, const QStringList& arguments) {
        QProcess process;
        process.setWorkingDirectory(directory);
        process.start(u"git"_s, arguments);
        if (!process.waitForFinished() || process.exitCode() != 0) {
            qWarning() << arguments << process.readAllStandardError();
        }
        return QString::fromUtf8(process.readAllStandardOutput()).trimmed();
    }

    static void write(const QString& path, const QByteArray& text) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
    }

    static QByteArray read(const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("missing");
    }

    void publish(const QString& file, const QByteArray& text) const {
        write(m_origin + u'/' + file, text);
        git(m_origin, {u"add"_s, u"-A"_s, u"-f"_s});
        git(m_origin, {u"commit"_s, u"-qm"_s, u"change"_s});
    }

    static bool idle(const CloneClient& client) { return client.subject().isEmpty() && !client.checking(); }

    /// Clones the project and gives its folder.
    QString cloned(CloneClient& client) const {
        client.clone(u"https://example.org/owner/tool"_s, at(u"projects"_s));
        [&] { QTRY_VERIFY(idle(client) && client.clones().size() == 1 && client.clones().constFirst().known); }();
        return at(u"projects/tool"_s);
    }

    static void check(CloneClient& client, int behind) {
        client.checkUpdates();
        QTRY_VERIFY(idle(client));
        QTRY_COMPARE(client.clones().constFirst().behind, behind);
    }

 private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"forklift-test"_s);
        QCoreApplication::setApplicationName(u"test-clones"_s);
    }

    void init() {
        QSettings().setValue(u"git/trackClones"_s, true);
        QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/forklift"_s).removeRecursively();
        m_folder = std::make_unique<QTemporaryDir>();
        m_origin = at(u"origin"_s);
        QVERIFY(QDir().mkpath(m_origin));
        write(at(u"config"_s), "[user]\nname = t\nemail = t@example.org\n[init]\ndefaultBranch = main\n[url \"" + m_origin.toUtf8()
                + "\"]\ninsteadOf = https://example.org/owner/tool\n");
        qputenv("GIT_CONFIG_GLOBAL", at(u"config"_s).toUtf8());
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
        git(m_origin, {u"init"_s, u"-q"_s});
        publish(u"a"_s, "one\n");
        publish(u"b"_s, "one\n");
    }

    void links_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("url");
        QTest::addColumn<QString>("name");
        QTest::newRow("short") << u"owner/tool"_s << u"https://github.com/owner/tool.git"_s << u"tool"_s;
        QTest::newRow("page") << u" https://github.com/owner/tool/tree/main "_s << u"https://github.com/owner/tool.git"_s << u"tool"_s;
        QTest::newRow("looked up") << u"gitlab.com/group/sub/tool"_s << u"https://gitlab.com/group/sub/tool.git"_s << u"tool"_s;
        QTest::newRow("elsewhere") << u"https://git.example.org/x/tool.git"_s << u"https://git.example.org/x/tool.git"_s << u"tool"_s;
        QTest::newRow("scp") << u"git@github.com:owner/tool.git"_s << u"git@github.com:owner/tool.git"_s << u"tool"_s;
        QTest::newRow("ssh") << u"ssh://git@example.org:22/x/tool"_s << u"ssh://git@example.org:22/x/tool"_s << u"tool"_s;
        for (const auto* bad : {"", "tool", "/home/u/tool", "file:///home/u/tool", "http://example.org/x/tool", "ext::sh -c id", "--upload-pack=id",
                 "https://name:secret@example.org/x/tool", "https://token@example.org/x/tool", "ssh://-oProxyCommand=id/x", "-o@example.org:x/y",
                 "https://example.org/", "https://example.org/x/..", "git@example.org:x/.git"}) {
            QTest::newRow(qPrintable(u"bad: %1"_s.arg(QLatin1StringView(bad)))) << QString::fromLatin1(bad) << QString() << QString();
        }
    }

    void links() {
        QFETCH(QString, text);
        QFETCH(QString, url);
        QFETCH(QString, name);
        const auto link = clones::parseLink(text);
        QCOMPARE(link.has_value(), !url.isEmpty());
        QCOMPARE(link.value_or(clones::Link()), (clones::Link{.url = url, .name = name}));
    }

    void remotes() {
        QCOMPARE(clones::displayRemote(u"https://name:secret@github.com/o/r.git"_s), u"github.com/o/r"_s);
        QCOMPARE(clones::displayRemote(u"git@github.com:o/r.git"_s), u"github.com/o/r"_s);
        QCOMPARE(clones::displayRemote(u"github.com/o/r"_s), u"github.com/o/r"_s);
        QCOMPARE(clones::displayRemote(u"/srv/git/r.git"_s), u"/srv/git/r.git"_s);
    }

    void status() {
        const auto state = clones::parseStatus(u"# branch.oid 1\n# branch.head main\n# branch.upstream origin/main\n# branch.ab +2 -13\n"
                                               "1 .M N... 100644 100644 100644 1 1 a b\nu UU N... 1 1 1 1 1 1 1 c\n? new\n"_s);
        QCOMPARE(state, (clones::State{.branch = u"main"_s, .follows = true, .behind = 13, .ahead = 2, .changed = 2}));
        QCOMPARE(clones::parseStatus(u"# branch.oid 1\n# branch.head (detached)\n"_s), clones::State());
        // the branch is gone from the project
        QVERIFY(!clones::parseStatus(u"# branch.head x\n# branch.upstream origin/x\n"_s).follows);
    }

    void progress() {
        QCOMPARE(clones::downloadProgress(u"Cloning into 'x'...\nReceiving objects:   7% (1/9)\rReceiving objects:  45% (4/9)\r"_s), 45);
        QCOMPARE(clones::downloadProgress(u"Receiving objects:  45% (4/9)\rReceiving objects: 100% (9/9), done.\n"_s), -1);
        QCOMPARE(clones::downloadProgress(u"Receiving objects: 100% (9/9), done.\nResolving deltas:  10% (1/9)\r"_s), -1);
        QCOMPARE(clones::downloadProgress(QString()), -1);
    }

    void cloneAndUpdate() {
        CloneClient client;
        QSignalSpy done(&client, &CloneClient::done);
        const auto path = cloned(client);
        const auto item = client.clones().constFirst();
        QCOMPARE(item.path, path);
        QCOMPARE(item.page, u"example.org/owner/tool"_s);
        QCOMPARE(item.branch, u"main"_s);
        QVERIFY(item.follows && item.made);
        QCOMPARE(client.updateCount(), 0);

        publish(u"a"_s, "two\n");
        check(client, 1);
        QCOMPARE(client.updateCount(), 1);
        QCOMPARE(read(path + u"/a"_s), "one\n");  // a check changes no file

        client.update(path);
        QVERIFY(client.clones().constFirst().busy);
        QTRY_VERIFY(idle(client) && client.updateCount() == 0);
        QCOMPARE(client.error(), QString());
        QCOMPARE(read(path + u"/a"_s), "two\n");

        // the history is told about both
        QCOMPARE(done.size(), 2);
        const auto added   = done.at(0).at(0).value<HistoryRun>();
        const auto updated = done.at(1).at(0).value<HistoryRun>();
        QCOMPARE(added.added.size(), 1);
        QCOMPARE(added.added.constFirst().page, u"example.org/owner/tool"_s);
        QCOMPARE(updated.updated.size(), 1);
        QCOMPARE(updated.updated.constFirst().name, path);
        QVERIFY(!updated.failed());

        // another window reads the same record
        CloneClient other;
        other.refresh();
        QCOMPARE(other.clones().size(), 1);
    }

    void changesStay() {
        CloneClient client;
        const auto path = cloned(client);
        write(path + u"/b"_s, "mine\n");
        publish(u"a"_s, "two\n");
        client.update(path);
        QTRY_VERIFY(idle(client));
        QCOMPARE(client.error(), QString());
        QCOMPARE(read(path + u"/a"_s), "two\n");
        QCOMPARE(read(path + u"/b"_s), "mine\n");
        QTRY_COMPARE(client.clones().constFirst().changed, 1);

        // now the project changes the same file
        publish(u"b"_s, "theirs\n");
        client.update(path);
        QTRY_VERIFY(idle(client));
        QVERIFY2(client.error().contains(u"in the way: b"_s), qPrintable(client.error()));
        QCOMPARE(read(path + u"/b"_s), "mine\n");
        QCOMPARE(client.clones().constFirst().behind, 1);
    }

    void unknownFilesStay_data() {
        QTest::addColumn<bool>("ignored");
        QTest::newRow("untracked") << false;
        QTest::newRow("ignored") << true;
    }

    void unknownFilesStay() {
        QFETCH(bool, ignored);
        if (ignored) {
            publish(u".gitignore"_s, "settings\n");
        }
        CloneClient client;
        const auto path = cloned(client);
        write(path + u"/settings"_s, "mine\n");
        publish(u"settings"_s, "theirs\n");
        client.update(path);
        QTRY_VERIFY(idle(client));
        QCOMPARE(read(path + u"/settings"_s), "mine\n");
        QVERIFY2(client.error().contains(u"in the way: settings"_s), qPrintable(client.error()));
    }

    void commitsStay() {
        CloneClient client;
        const auto path = cloned(client);
        write(path + u"/b"_s, "mine\n");
        git(path, {u"commit"_s, u"-qam"_s, u"mine"_s});
        const auto mine = git(path, {u"rev-parse"_s, u"HEAD"_s});
        publish(u"a"_s, "two\n");
        client.update(path);
        QTRY_VERIFY(idle(client));
        QCOMPARE(git(path, {u"rev-parse"_s, u"HEAD"_s}), mine);
        QCOMPARE(client.clones().constFirst().ahead, 1);
        QCOMPARE(client.clones().constFirst().behind, 1);
        QCOMPARE(client.updateCount(), 0);
    }

    void hooksDoNotRun() {
        CloneClient client;
        const auto path = cloned(client);
        for (const auto& hook : {u"post-merge"_s, u"reference-transaction"_s}) {
            const auto file = path + u"/.git/hooks/"_s + hook;
            write(file, "#!/bin/sh\ntouch '" + at(u"ran"_s).toUtf8() + "'\n");
            QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        publish(u"a"_s, "two\n");
        client.update(path);
        QTRY_VERIFY(idle(client));
        QCOMPARE(read(path + u"/a"_s), "two\n");
        QVERIFY(!QFile::exists(at(u"ran"_s)));
    }

    void folderInUse() {
        CloneClient client;
        QVERIFY(QDir().mkpath(at(u"projects/tool"_s)));
        write(at(u"projects/tool/mine"_s), "mine\n");
        client.clone(u"https://example.org/owner/tool"_s, at(u"projects"_s));
        QVERIFY(client.subject().isEmpty());
        QVERIFY(!client.error().isEmpty());
        QCOMPARE(read(at(u"projects/tool/mine"_s)), "mine\n");
    }

    void failedClone() {
        CloneClient client;
        QSignalSpy done(&client, &CloneClient::done);
        qputenv("GIT_ALLOW_PROTOCOL", "none");  // stays off the network
        client.clone(u"https://example.org/owner/other"_s, at(u"projects"_s));
        QTRY_VERIFY(idle(client));
        qunsetenv("GIT_ALLOW_PROTOCOL");
        QVERIFY(!client.error().isEmpty());
        QVERIFY(client.clones().isEmpty());
        QVERIFY(!QFile::exists(at(u"projects/other"_s)));
        QCOMPARE(done.size(), 1);
        const auto run = done.at(0).at(0).value<HistoryRun>();
        QVERIFY(run.failed() && !run.effective());
        QCOMPARE(run.failures.constFirst().reason, client.error());
    }

    void addAndRemove() {
        CloneClient client;
        git(m_folder->path(), {u"clone"_s, u"-q"_s, m_origin, u"own"_s});
        QVERIFY(QDir().mkpath(at(u"own/sub"_s)));
        client.add(QUrl::fromLocalFile(at(u"own/sub"_s)));  // not the clone itself
        QVERIFY(!client.error().isEmpty());
        client.add(QUrl::fromLocalFile(m_origin));  // nothing to update from
        QTRY_VERIFY(idle(client));
        QVERIFY(!client.error().isEmpty());
        QVERIFY(client.clones().isEmpty());

        client.add(QUrl::fromLocalFile(at(u"own"_s)));
        QTRY_VERIFY(idle(client) && client.clones().size() == 1);
        QCOMPARE(client.error(), QString());
        QVERIFY(!client.clones().constFirst().made);
        publish(u"a"_s, "two\n");
        check(client, 1);

        // a folder of the user stays, whatever is asked
        client.remove(at(u"own"_s), true);
        QVERIFY(client.clones().isEmpty());
        QVERIFY(QFile::exists(at(u"own/a"_s)));
    }

    void brokenCloneInsideAnother() {
        // git would go on to the repository around it
        CloneClient client;
        git(m_folder->path(), {u"clone"_s, u"-q"_s, m_origin, u"outer"_s});
        client.clone(u"https://example.org/owner/tool"_s, at(u"outer"_s));
        QTRY_VERIFY(idle(client) && client.clones().size() == 1);
        QVERIFY(QFile::remove(at(u"outer/tool/.git/HEAD"_s)));
        publish(u"a"_s, "two\n");
        client.update(at(u"outer/tool"_s));
        QTRY_VERIFY(idle(client));
        QVERIFY(!client.error().isEmpty());
        QCOMPARE(read(at(u"outer/a"_s)), "one\n");

        QVERIFY(QDir(at(u"outer/tool"_s)).removeRecursively());
        client.refresh();
        QTRY_VERIFY(client.clones().constFirst().missing);
    }

    void switchedOff() {
        QSettings().remove(u"git/trackClones"_s);
        QVERIFY(!CloneClient().tracking());

        QSettings().setValue(u"git/trackClones"_s, true);
        QString path;
        {
            CloneClient client;
            path = cloned(client);
            client.setTracking(false);
            QVERIFY(client.clones().isEmpty());
            client.checkUpdates();
            QVERIFY(!client.checking());
            client.setTracking(true);
            QCOMPARE(client.clones().size(), 1);
            QTRY_VERIFY(idle(client));
        }
        // a clone from before there was a switch turns it on
        QSettings().remove(u"git/trackClones"_s);
        QVERIFY(CloneClient().tracking());
        QVERIFY(QFileInfo::exists(path));
    }

    void submodules() {
        const auto part = at(u"part"_s);
        QVERIFY(QDir().mkpath(part));
        git(part, {u"init"_s, u"-q"_s});
        write(part + u"/p"_s, "one\n");
        git(part, {u"add"_s, u"p"_s});
        git(part, {u"commit"_s, u"-qm"_s, u"p"_s});
        qputenv("GIT_CONFIG_COUNT", "1");
        qputenv("GIT_CONFIG_KEY_0", "protocol.file.allow");
        qputenv("GIT_CONFIG_VALUE_0", "always");
        git(m_origin, {u"submodule"_s, u"--quiet"_s, u"add"_s, part, u"part"_s});
        git(m_origin, {u"commit"_s, u"-qm"_s, u"part"_s});
        CloneClient client;
        const auto path = cloned(client);
        QCOMPARE(read(path + u"/part/p"_s), "one\n");

        const auto advance = [&](const QByteArray& text) {
            write(part + u"/p"_s, text);
            git(part, {u"commit"_s, u"-qam"_s, u"p"_s});
            git(m_origin + u"/part"_s, {u"pull"_s, u"-q"_s});
            git(m_origin, {u"commit"_s, u"-qam"_s, u"part"_s});
        };
        advance("two\n");
        client.update(path);
        QTRY_VERIFY(idle(client));
        QCOMPARE(client.error(), QString());
        QCOMPARE(read(path + u"/part/p"_s), "two\n");

        // work of the user in it is left alone
        write(path + u"/part/p"_s, "mine\n");
        git(path + u"/part"_s, {u"commit"_s, u"-qam"_s, u"mine"_s});
        advance("three\n");
        client.update(path);
        QTRY_VERIFY(idle(client));
        QCOMPARE(read(path + u"/part/p"_s), "mine\n");
        for (const auto* name : {"GIT_CONFIG_COUNT", "GIT_CONFIG_KEY_0", "GIT_CONFIG_VALUE_0"}) {
            qunsetenv(name);
        }
    }
};

QTEST_GUILESS_MAIN(TestClones)
#include "test_clones.moc"
