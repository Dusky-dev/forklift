// SPDX-License-Identifier: GPL-3.0-or-later
#include "projectnotes.hpp"

#include <QColor>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

namespace {

ReleaseNote note(const QString& tag, bool preRelease = false) {
    return {.tag = tag, .date = {}, .text = {}, .preRelease = preRelease};
}

QStringList tags(const QList<ReleaseNote>& releases) {
    QStringList names;
    for (const auto& release : releases) {
        names << release.tag;
    }
    return names;
}

}  // namespace

class TestProjectNotes : public QObject {
    Q_OBJECT

 private slots:
    void addresses() {
        const auto source = appimage::parseSource(u"gitlab.com/group/sub/repo"_s);
        QVERIFY(source.has_value());
        QCOMPARE(ProjectNotes::releasesUrl(*source).toString(QUrl::FullyEncoded), u"https://gitlab.com/api/v4/projects/group%2Fsub%2Frepo/releases?per_page=30"_s);
        const auto codeberg = appimage::parseSource(u"codeberg.org/owner/repo"_s);
        QCOMPARE(ProjectNotes::releasesUrl(*codeberg).toString(), u"https://codeberg.org/api/v1/repos/owner/repo/releases?limit=30"_s);
    }

    void reading() {
        const auto releases = ProjectNotes::parseNotes(R"([{"tag_name":"v3","draft":true},
            {"tag_name":"v2","body":" Faster. ","published_at":"2026-12-24T10:00:00Z","prerelease":true},
            {"tag_name":"v1","body":null}])",
            appimage::Forge::GitHub);
        QVERIFY(releases.has_value());
        QCOMPARE(tags(*releases), (QStringList{u"v2"_s, u"v1"_s}));
        QCOMPARE(releases->first().text, u"Faster."_s);
        QCOMPARE(releases->first().date, u"2026-12-24"_s);
        QVERIFY(releases->first().preRelease);
        const auto gitlab = ProjectNotes::parseNotes(R"([{"tag_name":"1.0","description":"First","released_at":"2026-01-02T00:00:00Z"}])", appimage::Forge::GitLab);
        QCOMPARE(gitlab->first().text, u"First"_s);
        QVERIFY(!ProjectNotes::parseNotes(R"({"message":"rate limit"})", appimage::Forge::GitHub).has_value());
        QCOMPARE(ProjectNotes::parseDescription(R"({"description":"An image\n viewer"})"), u"An image viewer"_s);
        QCOMPARE(ProjectNotes::parseDescription(R"({"description":null})"), QString());
    }

    void skippedReleases() {
        const QList<ReleaseNote> releases{note(u"v2.1-rc1"_s, true), note(u"v2.0"_s), note(u"v1.2.1"_s), note(u"v1.9"_s),
            note(u"v1.9-beta"_s, true), note(u"v1.2"_s), note(u"v1.1"_s)};
        // everything after the installed one; not an older line's later fix, not pre-releases
        QCOMPARE(tags(ProjectNotes::newerThan(releases, u"1.2.5"_s, u"v2.0"_s)), (QStringList{u"v2.0"_s, u"v1.9"_s}));
        QCOMPARE(tags(ProjectNotes::newerThan(releases, u"v1.9"_s, u"v2.1-rc1"_s)), (QStringList{u"v2.1-rc1"_s, u"v2.0"_s}));
        // from a pre-release on: the pre-releases in between count too
        QCOMPARE(tags(ProjectNotes::newerThan({note(u"v3"_s), note(u"v2"_s, true), note(u"v1"_s, true)}, u"v1"_s, u"v3"_s)), (QStringList{u"v3"_s, u"v2"_s}));
        // the release a pre-release led up to is new as well
        QCOMPARE(tags(ProjectNotes::newerThan(releases, u"v1.9-beta"_s, u"v2.0"_s)), (QStringList{u"v2.0"_s, u"v1.9"_s}));
        // nothing installed: the newest alone
        QCOMPARE(tags(ProjectNotes::newerThan(releases, {}, u"v2.0"_s)), QStringList{u"v2.0"_s});
        // names that cannot be put in order
        const QList<ReleaseNote> named{note(u"nightly-c"_s), note(u"nightly-b"_s), note(u"nightly-a"_s)};
        QCOMPARE(tags(ProjectNotes::newerThan(named, u"nightly-a"_s, u"nightly-c"_s)), (QStringList{u"nightly-c"_s, u"nightly-b"_s}));
        QCOMPARE(tags(ProjectNotes::newerThan(named, u"gone"_s, u"nightly-c"_s)), QStringList{u"nightly-c"_s});
    }

    void nothingInNotesIsLoaded() {
        const auto html = ProjectNotes::html(u"# New\n![shot](https://example.org/a.png) <img src=\"https://example.org/b.png\">\n"
                                             "![ref][r] [site](https://example.org) [file](file:///etc/passwd)\n\n[r]: https://example.org/c.png"_s,
            QColor(Qt::red));
        QVERIFY(!html.contains(u"<img"_s));
        QVERIFY(!html.contains(u"file:///"_s));
        QVERIFY(html.contains(u"href=\"https://example.org\""_s));
        QVERIFY(html.contains(u"New"_s));
    }

    void keptCopyNeedsNoQuestion() {
        const QTemporaryDir folder;
        QFile file(folder.filePath(u"github.com%2Fowner%2Frepo.json"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"description":"A tool","tag":"v2","releases":[{"tag":"v2","text":"Two"},{"tag":"v1","text":"One"}]})");
        file.close();

        ProjectNotes notes(folder.path());
        notes.keep({{.page = u"github.com/owner/repo"_s, .tag = u"v2"_s}});
        QCOMPARE(notes.descriptions().value(u"github.com/owner/repo"_s).toString(), u"A tool"_s);
        notes.show(u"github.com/owner/repo"_s, u"v1"_s, u"v2"_s, true);
        QVERIFY(!notes.shown().loading);
        QCOMPARE(tags(notes.shown().releases), QStringList{u"v2"_s});
    }
};

QTEST_MAIN(TestProjectNotes)
#include "test_projectnotes.moc"
