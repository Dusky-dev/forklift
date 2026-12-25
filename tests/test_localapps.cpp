// SPDX-License-Identifier: GPL-3.0-or-later
#include "localapps.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class TestLocalApps : public QObject {
    Q_OBJECT

 private slots:
    void init() { QLocale::setDefault(QLocale::c()); }

    void namedUnlikeThePackage() {
        const QStringList files{
            write(u"applications/hydra.desktop"_s, "[Desktop Entry]\nType=Application\nExec=hydra\nName=Hydra\nIcon=hydra\nComment=Games & more\nCategories=Game;Network;\n"),
            write(u"icons/hicolor/64x64/apps/hydra.png"_s),
            write(u"icons/hicolor/1024x1024/apps/hydra.png"_s),
            write(u"icons/hicolor/2048x2048/apps/hydra-tray.png"_s),
        };
        const auto app = localapps::read(u"hydra-launcher-bin"_s, files);
        QCOMPARE(app.icon.name, u"hydra"_s);
        QCOMPARE(app.icon.file, files.at(2));
        QVERIFY(app.details.isApp);
        QCOMPARE(app.details.title, u"Hydra"_s);
        QCOMPARE(app.details.summary, u"Games & more"_s);
        QCOMPARE(app.details.longDescription, u"Games &amp; more"_s);
        QCOMPARE(app.details.categories, (QStringList{u"Game"_s, u"Network"_s}));

        QCOMPARE(localapps::imageOf(app.icon, {{u"hydra"_s, u"/theme/hydra.svg"_s}}), u"/theme/hydra.svg"_s);
        QCOMPARE(localapps::imageOf(app.icon, {}), files.at(2));
    }

    void inTheUsersLanguage() {
        const QStringList files{write(u"applications/note.desktop"_s,
            "[Desktop Entry]\nType=Application\nExec=note\nName=Notes\nName[de]=Notizen\nComment=Write\nComment[de_AT]=Schreiben\n")};
        QLocale::setDefault(QLocale(QLocale::German, QLocale::Germany));
        const auto app = localapps::read(u"note"_s, files);
        QCOMPARE(app.details.title, u"Notizen"_s);
        QCOMPARE(app.details.summary, u"Write"_s);
    }

    void metainfoComesFirst() {
        const QStringList files{
            write(u"applications/io.example.qtEog.desktop"_s, "[Desktop Entry]\nType=Application\nExec=qteog\nName=Entry\nComment=Entry comment\nIcon=io.example.qtEog\n"),
            write(u"metainfo/io.example.qtEog.metainfo.xml"_s, metainfo("io.example.qtEog", "qtEoG")),
        };
        const auto app = localapps::read(u"qteog"_s, files);
        QCOMPARE(app.icon.name, u"io.example.qtEog"_s);
        QCOMPARE(app.icon.file, QString());
        QCOMPARE(app.details.title, u"qtEoG"_s);
        QCOMPARE(app.details.summary, u"A summary"_s);
        QVERIFY(app.details.longDescription.contains(u"A longer text."_s));
        QCOMPARE(app.details.developer, u"Someone"_s);
        QCOMPARE(app.details.url, u"https://example.org"_s);
        QCOMPARE(app.details.screenshots, QStringList{u"https://example.org/shot.png"_s});
        QCOMPARE(localapps::imageOf(app.icon, {{u"io.example.qtEog"_s, u"/theme/eog.png"_s}}), u"/theme/eog.png"_s);
    }

    void sideProgramsDoNotNameThePackage() {
        const QStringList files{
            write(u"applications/avahi-discover.desktop"_s, "[Desktop Entry]\nType=Application\nExec=avahi-discover\nName=Zeroconf Browser\nIcon=network-wired.png\n"),
            write(u"metainfo/a.first.xml"_s, metainfo("a.first", "First")),
            write(u"metainfo/a.second.xml"_s, metainfo("a.second", "Second")),
        };
        const auto app = localapps::read(u"avahi"_s, files);
        QVERIFY(app.details.title.isEmpty());
        QVERIFY(!app.details.isApp);
        QCOMPARE(localapps::imageOf(app.icon, {{u"network-wired"_s, u"/theme/wired.svg"_s}}), u"/theme/wired.svg"_s);
    }

    void nothingToRead() {
        const auto app = localapps::read(u"hidden"_s,
            {write(u"applications/hidden.desktop"_s, "[Desktop Entry]\nType=Application\nExec=x\nNoDisplay=true\nName=Hidden\nIcon=x\n"),
                write(u"metainfo/broken.xml"_s, "<component"), m_dir.filePath(u"share/applications/gone.desktop"_s)});
        QVERIFY(app.icon.name.isEmpty());
        QVERIFY(app.details.title.isEmpty());
    }

    void iconByPath() {
        const auto image = write(u"opt/app/icon.png"_s);
        QCOMPARE(localapps::imageOf({.name = image, .file = {}}, {}), image);
        QCOMPARE(localapps::imageOf({.name = u"/gone/tool.png"_s, .file = {}}, {{u"tool"_s, u"/theme/tool.png"_s}}), u"/theme/tool.png"_s);
        QCOMPARE(localapps::imageOf({.name = u"/gone/tool.png"_s, .file = {}}, {}), QString());
    }

    void completesOnlyWhatIsMissing() {
        Package known;
        known.name = known.title = u"tool"_s;
        known.summary            = u"What pacman says"_s;
        known.url                = u"https://known.example"_s;
        Package details;
        details.isApp           = true;
        details.title           = u"The Tool"_s;
        details.summary         = u"Other"_s;
        details.longDescription = u"<p>Long</p>"_s;
        details.url             = u"https://other.example"_s;
        details.categories      = {u"Utility"_s};
        localapps::complete(known, details);
        QVERIFY(known.isApp);
        QCOMPARE(known.title, u"The Tool"_s);
        QCOMPARE(known.summary, u"What pacman says"_s);
        QCOMPARE(known.url, u"https://known.example"_s);
        QCOMPARE(known.longDescription, u"<p>Long</p>"_s);
        QCOMPARE(known.categories, QStringList{u"Utility"_s});
    }

 private:
    static QByteArray metainfo(const QByteArray& id, const QByteArray& name) {
        return "<?xml version=\"1.0\"?><component type=\"desktop-application\"><id>" + id + "</id><name>" + name
            + "</name><summary>A summary</summary><description><p>A longer text.</p></description>"
              "<developer id=\"org.example\"><name>Someone</name></developer><url type=\"homepage\">https://example.org</url>"
              "<screenshots><screenshot type=\"default\"><image>https://example.org/shot.png</image></screenshot></screenshots></component>";
    }
    QString write(const QString& name, const QByteArray& text = "x") const {
        const auto path = m_dir.filePath(u"share/"_s + name);
        QFile file(path);
        if (!QDir().mkpath(QFileInfo(path).absolutePath()) || !file.open(QIODevice::WriteOnly) || file.write(text) != text.size()) {
            qFatal("cannot write the test file");
        }
        return path;
    }

    QTemporaryDir m_dir;
};

QTEST_GUILESS_MAIN(TestLocalApps)
#include "test_localapps.moc"
