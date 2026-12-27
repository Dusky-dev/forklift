// SPDX-License-Identifier: GPL-3.0-or-later
#include "appimageclient.hpp"
#include "binaryclient.hpp"
#include "cloneclient.hpp"
#include "gitclient.hpp"
#include "gitupdates.hpp"
#include "sourceclient.hpp"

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

/// With clones of a repository on this disk, as those need no network.
class TestGitUpdates : public QObject {
    Q_OBJECT

    struct All {
        PackageList packages;
        AppImageClient appImages;
        BinaryClient binaries;
        CloneClient clones;
        GitClient git{&packages};
        SourceClient source{&packages};
        GitUpdates updates{{.appImages = appImages, .binaries = binaries, .clones = clones, .git = git, .source = source}};
    };

    std::unique_ptr<QTemporaryDir> m_folder;
    std::unique_ptr<All> m_all;

    [[nodiscard]] QString at(const QString& name) const { return QDir(m_folder->path()).canonicalPath() + u'/' + name; }

    static void git(const QString& directory, const QStringList& arguments) {
        QProcess process;
        process.setWorkingDirectory(directory);
        process.start(u"git"_s, arguments);
        QVERIFY(process.waitForFinished());
        QVERIFY2(process.exitCode() == 0, process.readAllStandardError().constData());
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

    void publish(const QByteArray& text) const {
        write(at(u"origin/a"_s), text);
        git(at(u"origin"_s), {u"add"_s, u"-A"_s});
        git(at(u"origin"_s), {u"commit"_s, u"-qm"_s, u"change"_s});
    }

    [[nodiscard]] QString key(const QString& name) const { return u"clone:"_s + at(name + u"/tool"_s); }

 private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"forklift-test"_s);
        QCoreApplication::setApplicationName(u"test-gitupdates"_s);
    }

    /// Two clones that are one commit behind.
    void init() {
        QSettings().setValue(u"git/trackClones"_s, true);
        QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/forklift"_s).removeRecursively();
        m_folder = std::make_unique<QTemporaryDir>();
        QVERIFY(QDir().mkpath(at(u"origin"_s)));
        write(at(u"config"_s), "[user]\nname = t\nemail = t@example.org\n[init]\ndefaultBranch = main\n[url \"" + at(u"origin"_s).toUtf8()
                + "\"]\ninsteadOf = https://example.org/owner/tool\n");
        qputenv("GIT_CONFIG_GLOBAL", at(u"config"_s).toUtf8());
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
        git(at(u"origin"_s), {u"init"_s, u"-q"_s});
        publish("one\n");
        m_all         = std::make_unique<All>();
        auto& clones  = m_all->clones;
        auto& updates = m_all->updates;
        for (const auto& name : {u"x"_s, u"y"_s}) {
            clones.clone(u"https://example.org/owner/tool"_s, at(name));
            QTRY_VERIFY(clones.subject().isEmpty());
        }
        QCOMPARE(clones.clones().size(), 2);
        publish("two\n");
        updates.check();
        QVERIFY(!updates.checking());  // it is off
        updates.setEnabled(true);
        QVERIFY(updates.items().isEmpty());
        updates.check();
        QVERIFY(updates.checking());
        QTRY_VERIFY(!updates.checking());
        QTRY_COMPARE(updates.items().size(), 2);
        QVERIFY(updates.checkFailures().isEmpty());
        // right after the last look, which only a check the user asks for does
        publish("three\n");
        updates.check();
        QTRY_VERIFY(!updates.checking());
        QTRY_COMPARE(updates.items().constFirst().commits, 2);
    }

    void cleanup() { m_all.reset(); }

    void nothingIsTickedAtFirst() {
        auto& updates = m_all->updates;
        QVERIFY(updates.chosen().isEmpty());
        QSignalSpy finished(&updates, &GitUpdates::finished);
        updates.updateChosen();
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(updates.items().size(), 2);
        QCOMPARE(read(at(u"x/tool/a"_s)), "one\n");
    }

    void onlyWhatIsTicked() {
        auto& updates = m_all->updates;
        updates.choose({key(u"y"_s), u"clone:/gone"_s}, true);
        QCOMPARE(updates.chosen(), QStringList{key(u"y"_s)});
        QSignalSpy finished(&updates, &GitUpdates::finished);
        updates.updateChosen();
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(read(at(u"x/tool/a"_s)), "one\n");
        QCOMPARE(read(at(u"y/tool/a"_s)), "three\n");
        QCOMPARE(updates.items().size(), 1);
        // the next update of it is not ticked
        QVERIFY(updates.chosen().isEmpty());
    }

    void oneAfterTheOther() {
        auto& updates = m_all->updates;
        write(at(u"x/tool/a"_s), "mine\n");
        updates.choose({key(u"x"_s), key(u"y"_s)}, true);
        QSignalSpy finished(&updates, &GitUpdates::finished);
        updates.updateChosen();
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.constFirst().constFirst().toBool(), false);
        QCOMPARE(updates.total(), 2);
        // the first one failed, which is told and does not keep the second one from being updated
        QCOMPARE(updates.failures().size(), 1);
        QCOMPARE(read(at(u"x/tool/a"_s)), "mine\n");
        QCOMPARE(read(at(u"y/tool/a"_s)), "three\n");
        QCOMPARE(updates.chosen(), QStringList{key(u"x"_s)});
    }

    void waitsAndStops() {
        auto& updates = m_all->updates;
        updates.choose({key(u"x"_s), key(u"y"_s)}, true);
        updates.setHeld(true);
        QSignalSpy finished(&updates, &GitUpdates::finished);
        updates.updateChosen();
        QTest::qWait(200);
        QVERIFY(updates.running());
        QVERIFY(updates.subject().isEmpty());
        updates.stop();
        updates.setHeld(false);
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.constFirst().constFirst().toBool(), true);
        QCOMPARE(read(at(u"x/tool/a"_s)), "one\n");
        QCOMPARE(updates.items().size(), 2);
    }

    void turnedOff() {
        auto& updates = m_all->updates;
        updates.choose({key(u"x"_s)}, true);
        updates.setEnabled(false);
        QVERIFY(updates.items().isEmpty());
        QVERIFY(updates.chosen().isEmpty());
    }

    // the AppImage page alone asks about AppImages only
    void appImagesAlone() {
        auto& updates = m_all->updates;
        updates.setEnabled(false);
        updates.setAppImagesEnabled(true);
        QVERIFY(updates.items().isEmpty());  // the clones belong to the Git page
        updates.check();
        QVERIFY(!updates.checking());
        QVERIFY(updates.items().isEmpty());
    }

    // the window can be used while a package is installed: another one must not delete its file
    void heldReviewStays() {
        write(at(u"first"_s), "1");
        write(at(u"second"_s), "2");
        auto& client = m_all->git;
        client.reviewBuilt(at(u"first"_s), "1", {});
        QCOMPARE(client.reviewedPath(), at(u"first"_s));
        QTRY_VERIFY(client.subject().isEmpty());  // it is no package, which ends the review
        QVERIFY(!QFile::exists(at(u"first"_s)));

        client.clearError();
        client.setHeld(true);
        client.reviewBuilt(at(u"second"_s), "2", {});
        QVERIFY(client.reviewedPath().isEmpty());
        QVERIFY(!client.error().isEmpty());

        auto& source = m_all->source;
        source.setHeld(true);
        source.fetch({.source = {}, .release = u"1"_s, .asset = {}, .recipe = {}, .package = {}, .version = {}});
        QVERIFY(source.subject().isEmpty());
        QVERIFY(!source.error().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestGitUpdates)
#include "test_gitupdates.moc"
