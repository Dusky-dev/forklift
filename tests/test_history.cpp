// SPDX-License-Identifier: GPL-3.0-or-later
#include "history.hpp"

#include <QTemporaryDir>
#include <QtTest/QtTest>

using namespace Qt::StringLiterals;

namespace {

HistoryItem item(const QString& name, bool requested = true, const QString& kind = u"package"_s) {
    HistoryItem made;
    made.kind      = kind;
    made.name      = name;
    made.title     = name.toUpper();
    made.requested = requested;
    return made;
}

QStringList names(const QList<HistoryItem>& items) {
    QStringList result;
    for (const auto& entry : items) {
        result << entry.name;
    }
    return result;
}

}  // namespace

class HistoryTest : public QObject {
    Q_OBJECT

 private slots:
    void init() { m_dir = std::make_unique<QTemporaryDir>(); }

    void survivesARestart() {
        auto gimp    = item(u"gimp"_s);
        gimp.page    = u"github.com/a/b"_s;
        gimp.request = u"black[d]"_s;
        gimp.version = u"1-1"_s;
        gimp.place   = u"/a/site-packages"_s;
        gimp.kept    = u"/b\n/c"_s;
        History history(path());
        history.record({.time = 10, .added = {item(u"vlc"_s)}, .removed = {gimp, item(u"babl"_s, false)}});

        const History again(path());
        QCOMPARE(again.runs(), history.runs());
        QCOMPARE(again.runs().first().removed.first().page, gimp.page);
        QCOMPARE(again.runs().first().removed.last().requested, false);
    }

    void joinsTheStepsOfAQueue() {
        History history(path());
        history.record({.time = 1, .added = {item(u"vlc"_s)}, .removed = {item(u"gimp"_s)}, .id = 7});
        // what the first step removed is back, so it was not removed
        history.record({.time = 5, .added = {item(u"gimp"_s)}, .removed = {item(u"app"_s, true, u"flatpak"_s)}, .id = 7});
        QCOMPARE(history.runs().size(), 1);
        QCOMPARE(names(history.runs().first().added), QStringList{u"vlc"_s});
        QCOMPARE(names(history.runs().first().removed), QStringList{u"app"_s});
        QCOMPARE(history.runs().first().time, 1);
    }

    void keepsUpdatesAndFailures() {
        auto torch     = item(u"torch"_s);
        torch.previous = u"2.8"_s;
        torch.version  = u"2.9"_s;
        History history(path());
        history.record({.time = 3, .added = {}, .removed = {}, .actions = {u"Update"_s}, .id = 5});
        QVERIFY(!history.runs().first().failed());
        // something else in between does not get what the steps of the other one did
        history.record({.time = 4, .added = {item(u"vlc"_s)}, .removed = {}});
        history.record({.time = 9, .added = {}, .removed = {}, .updated = {torch}, .missed = {item(u"onnx"_s)},
            .failures = {{.title = u"Update"_s, .reason = u"No"_s, .output = u"a\nb"_s}}, .actions = {u"Update"_s}, .id = 5});

        const History again(path());
        QCOMPARE(again.runs(), history.runs());
        QCOMPARE(again.count(), 2);
        const auto run = again.runs().last();
        QCOMPARE(run.time, 3);
        QCOMPARE(run.actions, QStringList{u"Update"_s});
        QCOMPARE(run.updated.first().previous, u"2.8"_s);
        QCOMPARE(run.failures.first().output, u"a\nb"_s);
        QVERIFY(run.failed());
        QVERIFY(run.effective());
    }

    void finds() {
        History history(path());
        history.record({.time = 1, .added = {item(u"vlc"_s)}, .removed = {}});
        history.record({.time = 2, .added = {}, .removed = {}, .missed = {item(u"onnx"_s)}});
        QCOMPARE(history.find({}, {}).size(), 2);
        QCOMPARE(history.find({}, u"failed"_s).first().time, 2);
        QCOMPARE(history.find({}, u"successful"_s).first().time, 1);
        QCOMPARE(history.find(u"onnx"_s, {}).size(), 1);
        QVERIFY(history.find(u"onnx"_s, u"successful"_s).isEmpty());
    }

    void sharesTheFile() {
        History window(path());
        History terminal(path());
        window.record({.time = 1, .added = {item(u"vlc"_s)}, .removed = {}});
        terminal.record({.time = 2, .added = {item(u"gimp"_s)}, .removed = {}});
        window.record({.time = 3, .added = {item(u"krita"_s)}, .removed = {}});
        QCOMPARE(window.count(), 3);
    }

    void tellsCopiesApart() {
        auto pip   = item(u"six"_s, true, u"python"_s);
        pip.source = u"pip"_s;
        pip.place  = u"/h/.local/lib/python3.14/site-packages"_s;
        QVERIFY(pip.isCopy(u"pip"_s, pip.place));
        QVERIFY(!pip.isCopy(u"pip"_s, u"/h/.local/lib/python3.12/site-packages"_s));
        QVERIFY(!pip.isCopy(u"uv"_s, u"/h/.local/share/uv/tools/six"_s));

        // an app of pipx comes back as one of uv, unless that one was there all along
        auto app   = item(u"black"_s, true, u"python"_s);
        app.source = u"pipx"_s;
        app.place  = u"/h/.local/share/pipx/venvs/black"_s;
        QVERIFY(app.isCopy(u"uv"_s, u"/h/.local/share/uv/tools/black"_s));
        app.kept = u"/h/.local/share/uv/tools/black"_s;
        QVERIFY(!app.isCopy(u"uv"_s, u"/h/.local/share/uv/tools/black"_s));

        // nothing is known of the folder in what was recorded before
        pip.place.clear();
        QVERIFY(!pip.isCopy(u"pip"_s, u"/h/.local/lib/python3.14/site-packages"_s));
        app.place.clear();
        QVERIFY(app.isCopy(u"pipx"_s, u"/h/.local/share/pipx/venvs/black"_s));
    }

    void keepsNothingForNoChange() {
        History history(path());
        history.record({.time = 1, .added = {}, .removed = {}});
        QVERIFY(history.runs().isEmpty());
        QVERIFY(!QFile::exists(path()));
    }

    void forgets() {
        History history(path());
        for (int i = 0; i < History::MAX_RUNS + 5; ++i) {
            history.record({.time = i, .added = {}, .removed = {item(QString::number(i))}});
        }
        QCOMPARE(history.runs().size(), History::MAX_RUNS);
        QCOMPARE(history.runs().last().time, 5);
        history.clear();
        QVERIFY(History(path()).runs().isEmpty());
    }

    void ignoresABrokenFile() {
        QDir(m_dir->path()).mkpath(u"sub"_s);
        QFile file(path());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"runs": [{"time": 1, "removed": [{"title": "no name"}, 7]}, "x", {"time": 2)");
        file.close();
        QVERIFY(History(path()).runs().isEmpty());
    }

 private:
    [[nodiscard]] QString path() const { return m_dir->filePath(u"sub/history.json"_s); }
    std::unique_ptr<QTemporaryDir> m_dir;
};

QTEST_GUILESS_MAIN(HistoryTest)
#include "test_history.moc"
