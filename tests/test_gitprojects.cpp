// SPDX-License-Identifier: GPL-3.0-or-later
#include "gitprojects.hpp"

#include <QTest>

using namespace Qt::StringLiterals;
using gitprojects::Package;
using gitprojects::Project;
using gitprojects::Record;

class TestGitProjects : public QObject {
    Q_OBJECT

 private slots:
    void roundTrip() {
        const Record record{
            .projects = {{.source = u"github:owner/repo"_s, .preReleases = true, .seen = u"v1.0-\"é\""_s},
                {.source = u"gitlab:group/sub/repo"_s, .preReleases = false, .seen = {}}},
            .packages = {{.name = u"app"_s, .version = u"1:2.0-1"_s, .source = u"github:owner/repo"_s, .preReleases = true, .release = u"v2.0"_s,
                .asset = 9007199254740993, .variant = u"app-#-#-x86_64.pkg.tar.zst"_s},
            {.name = u"built"_s, .version = u"1-1"_s, .source = u"github:owner/built"_s, .preReleases = false, .release = u"v1"_s,
                .asset = 0, .variant = {}, .recipe = u"arch/PKGBUILD"_s},
            {.name = u"tool-forklift"_s, .version = u"3-1"_s, .source = u"github:owner/tool"_s, .preReleases = false, .release = u"v3"_s,
                .asset = 7, .variant = u"tool-linux"_s, .recipe = {}, .programs = {{.name = u"mytool"_s, .program = u"tool"_s}}}},
            .binaries = {{.path = u"/home/u/.local/bin/tool"_s, .program = u"tool"_s, .source = u"github:owner/tool"_s, .preReleases = true, .release = u"v3"_s,
                .asset = 7, .variant = u"tool-linux"_s, .stamp = u"1:2"_s}},
            .clones = {{.path = u"/home/u/Projects/tool"_s, .url = u"https://github.com/owner/tool.git"_s, .made = true}},
        };
        QCOMPARE(gitprojects::parse(gitprojects::serialize(record)), record);
        QCOMPARE(gitprojects::parse(gitprojects::serialize({})), Record());
    }

    void damagedRecord() {
        QVERIFY(!gitprojects::parse("").has_value());
        QVERIFY(!gitprojects::parse("[]").has_value());
        QVERIFY(!gitprojects::parse("{\"projects\": [").has_value());
        QVERIFY(!gitprojects::parse("{\"projects\": 3}").has_value());
    }

    void recordWithoutPackages() {
        const auto record = gitprojects::parse("{\"projects\": [{\"source\": \"github:o/r\"}]}");
        QVERIFY(record.has_value());
        QCOMPARE(record->projects.size(), 1);
        QVERIFY(record->packages.isEmpty());
        QVERIFY(!gitprojects::parse("{\"projects\": [], \"packages\": {}}").has_value());
    }

    void unusablePackages() {
        const auto record = gitprojects::parse("{\"projects\": [], \"packages\": ["
                                               "{\"name\": \"a\", \"version\": \"1-1\", \"source\": \"github:o/r\"},"
                                               "{\"name\": \"a\", \"version\": \"2-1\", \"source\": \"github:o/r\"},"
                                               "{\"name\": \"b\", \"source\": \"github:o/r\"}, {\"version\": \"1-1\", \"source\": \"github:o/r\"},"
                                               "{\"name\": \"c\", \"version\": \"1-1\", \"source\": \"file:///etc\"}, 3]}");
        QVERIFY(record.has_value());
        QCOMPARE(record->packages.size(), 1);
        QCOMPARE(record->packages.constFirst().version, u"1-1"_s);
    }

    void unusableBinaries() {
        const auto record = gitprojects::parse("{\"projects\": [], \"binaries\": [{\"path\": \"/b/a\", \"source\": \"github:o/r\"},"
                                               "{\"path\": \"/b/a\", \"source\": \"github:o/other\"}, {\"path\": \"b\", \"source\": \"github:o/r\"},"
                                               "{\"path\": \"/b/c\"}, 3]}");
        QVERIFY(record.has_value());
        QCOMPARE(record->binaries.size(), 1);
        QCOMPARE(record->binaries.constFirst().source, u"github:o/r"_s);
        QVERIFY(!gitprojects::parse("{\"projects\": [], \"binaries\": {}}").has_value());
    }

    void unusableEntries() {
        const auto record = gitprojects::parse(
            "{\"projects\": ["
            "{\"source\": \"github:o/r\", \"seen\": \"v1\"},"
            "{\"source\": \"github:O/R\", \"seen\": \"v2\"},"
            "{\"source\": \"github:../r\"}, {\"source\": \"https://example.org/o/r\"}, {\"seen\": \"v1\"}, 7]}");
        QVERIFY(record.has_value());
        QCOMPARE(record->projects, (QList<Project>{{.source = u"github:o/r"_s, .preReleases = false, .seen = u"v1"_s}}));
    }

    void news_data() {
        QTest::addColumn<QString>("seen");
        QTest::addColumn<QString>("offered");
        QTest::addColumn<bool>("news");
        QTest::newRow("newer") << u"v1.9"_s << u"v1.10"_s << true;
        QTest::newRow("same") << u"v1.2"_s << u"v1.2"_s << false;
        QTest::newRow("same, spelled differently") << u"v1.2"_s << u"1.2.0"_s << false;
        QTest::newRow("older") << u"v2.0"_s << u"v1.9.9"_s << false;
        QTest::newRow("older than the pre-release") << u"v2.1-beta1"_s << u"v2.0"_s << false;
        QTest::newRow("release after its pre-release") << u"v2.1-beta1"_s << u"v2.1"_s << true;
        QTest::newRow("next pre-release") << u"v2.1-beta1"_s << u"v2.1-beta2"_s << true;
        QTest::newRow("names without a version") << u"spring"_s << u"summer"_s << true;
        QTest::newRow("one name for all") << u"nightly"_s << u"nightly"_s << false;
        QTest::newRow("first release") << QString() << u"v1"_s << true;
        QTest::newRow("no release") << u"v1"_s << QString() << false;
    }

    void news() {
        QFETCH(QString, seen);
        QFETCH(QString, offered);
        QFETCH(bool, news);
        QCOMPARE(gitprojects::isNews(seen, offered), news);
    }
};

QTEST_APPLESS_MAIN(TestGitProjects)
#include "test_gitprojects.moc"
