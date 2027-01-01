// SPDX-License-Identifier: GPL-3.0-or-later
#include "terminal/arguments.hpp"

#include <QtTest/QtTest>

using namespace Qt::StringLiterals;
using terminal::Action;

class ArgumentsTest : public QObject {
    Q_OBJECT

 private slots:
    void readsCommands_data() {
        QTest::addColumn<QString>("line");
        QTest::addColumn<int>("action");
        QTest::addColumn<QString>("names");
        QTest::addColumn<bool>("yes");
        const auto row = [](const char* line, Action action, const char* names = "", bool yes = false) {
            QTest::newRow(line) << QString::fromLatin1(line) << static_cast<int>(action) << QString::fromLatin1(names) << yes;
        };
        row("search web browser", Action::Search, "web browser");
        row("-Ss web", Action::Search, "web");
        row("install aur/yay gimp", Action::Install, "aur/yay gimp");
        row("-S --noconfirm --needed gimp", Action::Install, "gimp", true);
        row("-y install gimp", Action::Install, "gimp", true);
        row("-Rns gimp", Action::Remove, "gimp");
        row("remove gimp", Action::Remove, "gimp");
        row("update", Action::Update);
        row("-Syu", Action::Update);
        row("-Syyu gimp", Action::Update, "gimp");
        row("-Qu", Action::Updates);
        row("--help", Action::Help);
        row("firefox", Action::Find, "firefox");
        row("web search", Action::Find, "web search");
        row("install search", Action::Install, "search");
        row("-- search", Action::Find, "search");
    }

    void readsCommands() {
        QFETCH(QString, line);
        const auto command = terminal::parse(line.split(u' '), true);
        QVERIFY(command);
        QCOMPARE(command->error, QString());
        QTEST(static_cast<int>(command->action), "action");
        QTEST(command->names.join(u' '), "names");
        QTEST(command->yes, "yes");
    }

    void leavesTheRestToTheWindow() {
        QVERIFY(!terminal::parse({}, true));
        QVERIFY(!terminal::parse({u"-platform"_s, u"offscreen"_s}, true));
        QVERIFY(!terminal::parse({u"/home/me/Some.AppImage"_s}, true));
        QVERIFY(!terminal::parse({QCoreApplication::applicationFilePath()}, true));
        QVERIFY(!terminal::parse({QString()}, true));
    }

    void onlyListsWhenNobodyCanPick() {
        QCOMPARE(terminal::parse({u"firefox"_s}, false)->action, Action::Search);
        QCOMPARE(terminal::parse({u"firefox"_s}, true)->action, Action::Find);
    }

    void refuses_data() {
        QTest::addColumn<QString>("line");
        for (const auto* line : {"-Sy gimp", "-Sc", "-Rdd gimp", "-Rc gimp", "-Q", "-S", "remove", "search", "install --force gimp", "-S -R gimp"}) {
            QTest::newRow(line) << QString::fromLatin1(line);
        }
    }

    void refuses() {
        QFETCH(QString, line);
        const auto command = terminal::parse(line.split(u' '), true);
        QVERIFY(command);
        QVERIFY(!command->error.isEmpty());
    }

    void readsTargets() {
        using terminal::Target;
        QCOMPARE(terminal::parseTarget(u"gimp"_s), (Target{{}, u"gimp"_s}));
        QCOMPARE(terminal::parseTarget(u"org.gimp.GIMP"_s), (Target{{}, u"org.gimp.GIMP"_s}));
        QCOMPARE(terminal::parseTarget(u"aur/yay"_s), (Target{u"aur"_s, u"yay"_s}));
        QCOMPARE(terminal::parseTarget(u"pypi/ruff"_s), (Target{u"python"_s, u"ruff"_s}));
        QCOMPARE(terminal::parseTarget(u"github.com/a/b"_s), (Target{u"git"_s, u"github.com/a/b"_s}));
        QCOMPARE(terminal::parseTarget(u"https://codeberg.org/a/b"_s), (Target{u"git"_s, u"https://codeberg.org/a/b"_s}));
    }

    void readsNumbers() {
        QCOMPARE(terminal::parseNumbers(u"1 3-5,2 3"_s, 5), (QList<int>{0, 2, 3, 4, 1}));
        QCOMPARE(terminal::parseNumbers(u""_s, 5), QList<int>());
        for (const auto& wrong : {u"0"_s, u"6"_s, u"3-9"_s, u"4-2"_s, u"x"_s, u"-1"_s}) {
            QVERIFY(!terminal::parseNumbers(wrong, 5));
        }
    }

    void cannotControlTheTerminal() {
        QCOMPARE(terminal::harmless(u"a\x1b[31mred\x1b[0m\tb\n"_s), u"ared\tb\n"_s);
        QCOMPARE(terminal::harmless(u"x\x1b]0;title\a\u202ey\r\b"_s), u"xy"_s);
        QCOMPARE(terminal::harmless(u"größe 日本"_s), u"größe 日本"_s);
    }
};

QTEST_GUILESS_MAIN(ArgumentsTest)
#include "test_arguments.moc"
