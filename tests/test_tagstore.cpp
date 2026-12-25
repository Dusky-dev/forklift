// SPDX-License-Identifier: GPL-3.0-or-later
#include "tagstore.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace Qt::StringLiterals;

namespace {

QStringList names(const QList<Tag>& tags) {
    QStringList result;
    for (const auto& tag : tags) {
        result << tag.name;
    }
    return result;
}

}  // namespace

class TestTagStore : public QObject {
    Q_OBJECT

 private slots:
    void init() {
        m_dir = std::make_unique<QTemporaryDir>();
        // the directory is only made when there is something to save
        m_path = m_dir->filePath(u"config/tags.json"_s);
    }

    void startsEmpty() {
        const TagStore store(m_path);
        QVERIFY(store.tags().isEmpty());
        QVERIFY(store.error().isEmpty());
        QVERIFY(!QFile::exists(m_path));
    }

    void survivesRestart() {
        {
            TagStore store(m_path);
            QVERIFY(store.create(u"Work"_s, u"#3b82e0"_s));
            QVERIFY(store.create(u"  audio   tools "_s));
            QVERIFY(store.assign(u"Work"_s, {u"firefox"_s, u"gimp"_s}, true));
            QVERIFY(store.assign(u"audio tools"_s, {u"gimp"_s}, true));
        }
        const TagStore store(m_path);
        QCOMPARE(names(store.tags()), (QStringList{u"audio tools"_s, u"Work"_s}));
        QCOMPARE(store.tags().at(1).color, u"#3b82e0"_s);
        QCOMPARE(store.tags().at(0).color, TagStore::palette().at(1));
        QCOMPARE(names(store.of(u"gimp"_s)), (QStringList{u"audio tools"_s, u"Work"_s}));
        QVERIFY(store.has(u"pacman:firefox"_s, u"Work"_s));
        QVERIFY(!store.isTagged(u"pacman:vlc"_s));
        QCOMPARE(store.countOf(u"Work"_s, {u"firefox"_s, u"gimp"_s, u"vlc"_s}), 2);
    }

    void rejectsUnusableNames() {
        TagStore store(m_path);
        QVERIFY(store.create(u"Work"_s));
        QVERIFY(!store.create(u"work"_s));
        QVERIFY(!store.create(u"   "_s));
        QVERIFY(!store.create(QString(41, u'x')));
        QVERIFY(!store.isFree(u"WORK"_s));
        QVERIFY(store.isFree(u"WORK"_s, u"Work"_s));
        QVERIFY(store.isFree(u"Play"_s));
        QVERIFY(!store.assign(u"Play"_s, {u"gimp"_s}, true));
        QCOMPARE(store.tags().size(), 1);
        QVERIFY(store.error().isEmpty());
    }

    void renames() {
        TagStore store(m_path);
        QVERIFY(store.create(u"Work"_s));
        QVERIFY(store.create(u"Play"_s));
        QVERIFY(store.assign(u"Work"_s, {u"gimp"_s}, true));
        QVERIFY(!store.rename(u"Work"_s, u"play"_s));
        QVERIFY(store.rename(u"Work"_s, u"work"_s));
        QVERIFY(store.rename(u"work"_s, u"Zeta"_s));
        QCOMPARE(names(store.tags()), (QStringList{u"Play"_s, u"Zeta"_s}));
        QCOMPARE(names(store.of(u"gimp"_s)), QStringList{u"Zeta"_s});
        QVERIFY(store.recolor(u"Zeta"_s, u"#112233"_s));
        QVERIFY(!store.recolor(u"Zeta"_s, u"nonsense"_s));
        QCOMPARE(store.tags().at(1).color, u"#112233"_s);
    }

    void keepsIcons() {
        TagStore store(m_path);
        QVERIFY(store.create(u"Work"_s));
        QVERIFY(store.tags().at(0).icon.isEmpty());
        QVERIFY(store.setIcon(u"Work"_s, u"star"_s));
        QVERIFY(!store.setIcon(u"Work"_s, u"../Nonsense"_s));
        QVERIFY(store.rename(u"Work"_s, u"Job"_s));
        QCOMPARE(TagStore(m_path).tags().at(0).icon, u"star"_s);
        QVERIFY(store.setIcon(u"Job"_s, {}));
        QVERIFY(TagStore(m_path).tags().at(0).icon.isEmpty());
    }

    void removes() {
        TagStore store(m_path);
        QSignalSpy changed(&store, &TagStore::changed);
        QVERIFY(store.create(u"Work"_s));
        QVERIFY(store.create(u"Play"_s));
        QVERIFY(store.assign(u"Work"_s, {u"gimp"_s, u"vlc"_s}, true));
        QVERIFY(store.assign(u"Play"_s, {u"vlc"_s}, true));
        QVERIFY(store.assign(u"Work"_s, {u"vlc"_s}, false));
        QCOMPARE(names(store.of(u"vlc"_s)), QStringList{u"Play"_s});
        QVERIFY(store.remove(u"Work"_s));
        QVERIFY(!store.isTagged(u"pacman:gimp"_s));
        QCOMPARE(names(TagStore(m_path).tags()), QStringList{u"Play"_s});
        QCOMPARE(changed.count(), 6);
        QCOMPARE(store.revision(), 6);
    }

    void keepsOtherSourcesAndOutsideEdits() {
        TagStore store(m_path);
        QVERIFY(store.create(u"Work"_s));
        // restored from a backup, or edited by hand, while the app runs
        write(QByteArray("{'version': 1, 'tags': [{'name': 'Work', 'color': '#112233'}, {'name': 'New', 'color': '?'}],"
                         "'apps': {'flatpak:org.gimp.GIMP': ['Work'], 'pacman:vlc': ['work', 'Unknown'], 'pacman:gone': []}}")
                  .replace('\'', '"'));
        QVERIFY(store.assign(u"New"_s, {u"gimp"_s}, true));
        QCOMPARE(names(store.tags()), (QStringList{u"New"_s, u"Work"_s}));
        const TagStore again(m_path);
        QVERIFY(again.has(u"flatpak:org.gimp.GIMP"_s, u"Work"_s));
        QCOMPARE(names(again.of(u"vlc"_s)), QStringList{u"Work"_s});
        QCOMPARE(names(again.of(u"gimp"_s)), QStringList{u"New"_s});
    }

    void neverOverwritesWhatItCannotRead_data() {
        QTest::addColumn<QByteArray>("content");
        QTest::newRow("damaged") << QByteArray("{\"version\": 1, \"tags\": [");
        QTest::newRow("later version") << QByteArray("{\"version\": 2, \"tags\": [], \"apps\": {}}");
        QTest::newRow("something else") << QByteArray("[1, 2]");
    }

    void neverOverwritesWhatItCannotRead() {
        QFETCH(QByteArray, content);
        QVERIFY(QDir().mkpath(QFileInfo(m_path).path()));
        write(content);
        TagStore store(m_path);
        QVERIFY(!store.error().isEmpty());
        QVERIFY(!store.create(u"Work"_s));
        QFile file(m_path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), content);

        // usable again as soon as the file is
        QVERIFY(file.remove());
        QVERIFY(store.create(u"Work"_s));
        QVERIFY(store.error().isEmpty());
    }

    void reportsWhatCannotBeSaved() {
        QFile blocker(m_dir->filePath(u"config"_s));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        TagStore store(m_path);
        QVERIFY(!store.create(u"Work"_s));
        QVERIFY(!store.error().isEmpty());
        QVERIFY(store.tags().isEmpty());
    }

 private:
    void write(const QByteArray& content) const {
        QFile file(m_path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(content), content.size());
    }

    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_path;
};

QTEST_GUILESS_MAIN(TestTagStore)
#include "test_tagstore.moc"
