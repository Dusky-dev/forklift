// SPDX-License-Identifier: GPL-3.0-or-later
#include "originaldata.hpp"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace Qt::StringLiterals;

class TestOriginalData : public QObject {
    Q_OBJECT

 private slots:
    void init() { m_dir = std::make_unique<QTemporaryDir>(); }

    void copiesEverythingOnce() {
        write(u"config/CachyOS/cachyos-pi.conf"_s, "[appearance]\ntheme=nord\n");
        write(u"config/CachyOS/cachyos-pi/tags.json"_s, "tags");
        write(u"config/CachyOS/cachyos-pi/mine/theme.json"_s, "theme");
        write(u"data/cachyos-pi/git-projects.json"_s, "projects");
        write(u"data/cachyos-pi/recipes/tool/PKGBUILD"_s, "recipe");
        write(u"data/cachyos-pi/appimage-icons/tool.png"_s, "icon");
        copyOnce();
        QCOMPARE(read(u"config/Forklift/forklift.conf"_s), "[appearance]\ntheme=nord\n");
        QCOMPARE(read(u"config/Forklift/forklift/tags.json"_s), "tags");
        QCOMPARE(read(u"config/Forklift/forklift/mine/theme.json"_s), "theme");
        QCOMPARE(read(u"data/forklift/git-projects.json"_s), "projects");
        QCOMPARE(read(u"data/forklift/recipes/tool/PKGBUILD"_s), "recipe");
        QVERIFY(!QFile::exists(path(u"data/forklift/appimage-icons"_s)));
        // the original keeps its own
        QCOMPARE(read(u"config/CachyOS/cachyos-pi/tags.json"_s), "tags");
        QCOMPARE(read(u"data/cachyos-pi/appimage-icons/tool.png"_s), "icon");

        // what was changed or deleted since does not come back
        write(u"config/Forklift/forklift.conf"_s, "new");
        QVERIFY(QFile::remove(path(u"config/Forklift/forklift/tags.json"_s)));
        QVERIFY(QFile::remove(path(u"data/forklift/git-projects.json"_s)));
        copyOnce();
        QCOMPARE(read(u"config/Forklift/forklift.conf"_s), "new");
        QVERIFY(!QFile::exists(path(u"config/Forklift/forklift/tags.json"_s)));
        QVERIFY(!QFile::exists(path(u"data/forklift/git-projects.json"_s)));
    }

    void copiesWhatALinkPointsTo() {
        write(u"dotfiles/tags.json"_s, "tags");
        QVERIFY(QDir().mkpath(path(u"config/CachyOS/cachyos-pi"_s)));
        QVERIFY(QFile::link(path(u"dotfiles/tags.json"_s), path(u"config/CachyOS/cachyos-pi/tags.json"_s)));
        copyOnce();
        const QFileInfo copied(path(u"config/Forklift/forklift/tags.json"_s));
        QVERIFY(copied.isFile());
        QVERIFY(!copied.isSymLink());
    }

    void triesAgainAfterAFailure() {
        write(u"config/CachyOS/cachyos-pi/tags.json"_s, "tags");
        const auto broken = path(u"config/CachyOS/cachyos-pi/broken"_s);
        QVERIFY(QFile::link(path(u"nowhere"_s), broken));
        write(u"config/Forklift/forklift.importing/half"_s, "left by a crash");
        copyOnce();
        QVERIFY(!QFile::exists(path(u"config/Forklift/forklift.importing"_s)));
        QCOMPARE(read(u"config/Forklift/forklift/tags.json"_s), "tags");
        QVERIFY(!QFile::exists(path(u"config/Forklift/forklift/half"_s)));
    }

    void nothingToCopy() {
        copyOnce();
        QVERIFY(QDir(m_dir->path()).isEmpty());
    }

 private:
    [[nodiscard]] QString path(const QString& name) const { return m_dir->filePath(name); }
    void copyOnce() const { originaldata::copyOnce(path(u"config"_s).toStdString(), path(u"data"_s).toStdString()); }
    void write(const QString& name, const QByteArray& text) const {
        QVERIFY(QDir().mkpath(QFileInfo(path(name)).path()));
        QFile file(path(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(text), text.size());
    }
    [[nodiscard]] QByteArray read(const QString& name) const {
        QFile file(path(name));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    std::unique_ptr<QTemporaryDir> m_dir;
};

QTEST_GUILESS_MAIN(TestOriginalData)
#include "test_originaldata.moc"
