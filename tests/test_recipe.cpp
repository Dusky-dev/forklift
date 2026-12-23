// SPDX-License-Identifier: GPL-3.0-or-later
#include "cachefolder.hpp"
#include "gitrun.hpp"
#include "recipe.hpp"
#include "sandbox.hpp"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <cerrno>

#include <linux/keyctl.h>
#include <sys/syscall.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

bool write(const QString& path, const QByteArray& text) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
}

struct Ran {
    int code = -1;
    QString output;
};

Ran run(const QStringList& arguments) {
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    sandbox::apply(process);
    process.start(u"/usr/bin/bwrap"_s, arguments);
    if (!process.waitForFinished(60000) || process.exitStatus() != QProcess::NormalExit) {
        return {-1, process.errorString()};
    }
    return {process.exitCode(), QString::fromUtf8(process.readAll())};
}

}  // namespace

class TestRecipe : public QObject {
    Q_OBJECT

 private slots:
    void initTestCase() { QStandardPaths::setTestModeEnabled(true); }

    void outline() {
        const auto outline = recipe::parse(u"pkgbase = app\n\tpkgver = 1.5\n\tpkgrel = 2\n\tepoch = 1\n\tarch = x86_64\n\tmakedepends = cmake>=3\n"
                                           "\tdepends = glibc\n\tdepends_x86_64 = nasm\n\tdepends_aarch64 = other\n\tprovides = libapp.so=5\n"
                                           "\npkgname = app\n\tdepends = app-data=1\n\tdepends = glibc\n\npkgname = app-data\n\treplaces = old<2\n");
        QCOMPARE(outline.names, QStringList({u"app"_s, u"app-data"_s}));
        QCOMPARE(outline.version, u"1:1.5-2"_s);
        QCOMPARE(outline.claims, QStringList({u"libapp.so"_s, u"app"_s, u"app-data"_s, u"old"_s}));
        QCOMPARE(outline.depends, QStringList({u"cmake>=3"_s, u"glibc"_s, u"nasm"_s}));
        QVERIFY(outline.fits);
        QVERIFY(!recipe::parse(u"pkgbase = app\n\tarch = aarch64\n\npkgname = app\n").fits);
        QCOMPARE(recipe::parse(u""), recipe::Outline());
    }

    void recipesOfAProject() {
        const auto tree = QByteArrayList{"dist/linux/arch/PKGBUILD", "PKGBUILD", "src/main.c", "docs/PKGBUILD.md", "NOTPKGBUILD", "a\nb/PKGBUILD",
            "pkg/PKGBUILD", ""}.join('\0');
        QCOMPARE(recipe::find(tree), QStringList({u"PKGBUILD"_s, u"pkg/PKGBUILD"_s, u"dist/linux/arch/PKGBUILD"_s}));
        QVERIFY(recipe::find({}).isEmpty());
        QVERIFY(recipe::buildsNewest(u"# x\npkgname=app-git\npkgver=1\n"));
        QVERIFY(recipe::buildsNewest(u"pkgname=('app-git')\n"));
        QVERIFY(!recipe::buildsNewest(u"pkgname=app\nconflicts=('app-git')\n"));
    }

    void changesOfFiles() {
        const auto diff = git::textChanges({{u"PKGBUILD"_s, u"a\nb\n"_s}}, {{u"PKGBUILD"_s, u"a\nc\n"_s}, {u"app.install"_s, u"new\n"_s}});
        QVERIFY(diff.text.contains(u"PKGBUILD\n"_s));
        QVERIFY(diff.text.contains(u"-b\n+c"_s));
        QVERIFY(diff.text.contains(u"app.install\n"_s));
        QVERIFY(git::textChanges({{u"PKGBUILD"_s, u"a"_s}}, {{u"PKGBUILD"_s, u"a"_s}}).text.isEmpty());
        QVERIFY(git::textChanges({}, {{u"../x"_s, u"a"_s}}).text.isEmpty());
    }

    // build tools leave folders behind that nobody may write to
    void foldersAreRemoved() {
        QTemporaryDir other;
        QVERIFY(write(other.filePath(u"kept"_s), "x"));
        QString path;
        {
            const CacheFolder folder(u"test"_s);
            path = folder.path();
            QVERIFY(QDir(path).mkpath(u"a/b"_s));
            QVERIFY(write(path + u"/a/b/file"_s, "x"));
            QVERIFY(QFile::link(other.path(), path + u"/a/link"_s));
            QVERIFY(QFile::setPermissions(path + u"/a/b"_s, QFile::ReadOwner | QFile::ExeOwner));
            QVERIFY(QFile::setPermissions(path + u"/a"_s, QFile::ReadOwner | QFile::ExeOwner));
        }
        QVERIFY(!QFile::exists(path));
        QVERIFY(QFile::exists(other.filePath(u"kept"_s)));
    }

    // Runs the real thing where user namespaces are allowed.
    void sandboxHidesTheUser() {
        const QTemporaryDir recipe;
        const QTemporaryDir work;
        const auto pkgbuild = [&recipe](const QByteArray& code) {
            return write(recipe.filePath(u"PKGBUILD"_s),
                "pkgname=app\npkgver=1\npkgrel=1\narch=(any)\n" + code + "\npackage() { mkdir -p \"$pkgdir/usr\"; echo x > \"$pkgdir/usr/app\"; }\n");
        };
        QVERIFY(pkgbuild({}));
        // makepkg refuses to run as root, which tests in a container often do
        if (::geteuid() == 0 || !sandbox::supported() || !QFile::exists(u"/usr/bin/bwrap"_s) || !QFile::exists(u"/usr/bin/makepkg"_s)
            || QProcess::execute(u"/usr/bin/bwrap"_s, {u"--unshare-all"_s, u"--ro-bind"_s, u"/"_s, u"/"_s, u"/usr/bin/true"_s}) != 0) {
            QSKIP("no sandbox here");
        }
        const sandbox::Job job{.recipe = recipe.path(), .directory = {}, .work = work.path()};
        const auto outline = run(sandbox::outlineArguments(job));
        QVERIFY2(outline.code == 0, qPrintable(outline.output));
        QCOMPARE(recipe::parse(outline.output).names, QStringList{u"app"_s});

        // what the recipe of a stranger would look for, each with a word when it is there
        qputenv("PI_TEST_SECRET", "secret");
        const QTemporaryDir home(QDir::homePath() + u"/.pi-test-XXXXXX"_s);
        QVERIFY(home.isValid() && write(home.filePath(u"key"_s), "x"));
        QVERIFY(pkgbuild("[ -e '" + home.filePath(u"key"_s).toUtf8() + "' ] && echo FOUND home\n"
            "grep -aq secret /proc/*/environ 2>/dev/null && echo FOUND environment\n"
            "[ -e /run/user ] && echo FOUND session\n"
            "[ -w /recipe/PKGBUILD ] && echo FOUND recipe\n"
            "[ -w /usr/bin ] && echo FOUND system\n"
            "[ \"$(ls -d /proc/[0-9]* | wc -l)\" -gt 12 ] && echo FOUND programs\ntrue"));
        const auto built = run(sandbox::buildArguments(job));
        QVERIFY2(!built.output.contains("FOUND"_L1), qPrintable(built.output));
        QVERIFY2(built.code == 0, qPrintable(built.output));
        QVERIFY(!QDir(work.filePath(u"out"_s)).entryList({u"app-1-1-any.pkg.tar*"_s}, QDir::Files).isEmpty());
    }

    // X11 listens on such a socket, which has no file that could be hidden
    void sandboxClosesNamelessSockets() {
        if (!sandbox::supported() || !QFile::exists(u"/usr/bin/python3"_s)) {
            QSKIP("no Landlock or python here");
        }
        // containers often forbid it, and nothing is built without it
        if (::syscall(SYS_keyctl, KEYCTL_GET_KEYRING_ID, KEY_SPEC_PROCESS_KEYRING, 0) < 0 && errno == EPERM) {
            QSKIP("no keyrings here");
        }
        QProcess server;
        server.start(u"/usr/bin/python3"_s, {u"-c"_s, u"import socket,sys,time\ns=socket.socket(socket.AF_UNIX)\ns.bind('\\0pi-test')\ns.listen()\nprint('up',flush=True)\ntime.sleep(30)"_s});
        QVERIFY(server.waitForReadyRead(10000));
        const QStringList client{u"-c"_s, u"import socket\nsocket.socket(socket.AF_UNIX).connect('\\0pi-test')"_s};
        QCOMPARE(QProcess::execute(u"/usr/bin/python3"_s, client), 0);
        QProcess confined;
        sandbox::apply(confined);
        confined.start(u"/usr/bin/python3"_s, client);
        QVERIFY(confined.waitForFinished(10000));
        QVERIFY(confined.readAllStandardError().contains("PermissionError"));
        server.kill();
        server.waitForFinished();
    }
};

QTEST_GUILESS_MAIN(TestRecipe)
#include "test_recipe.moc"
