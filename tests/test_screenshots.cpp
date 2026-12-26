// SPDX-License-Identifier: GPL-3.0-or-later
#include "screenshots.hpp"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

namespace {

screenshots::Index index() {
    return screenshots::Index({
        {.id = u"org.gimp.gimp"_s, .name = u"GIMP"_s, .desktopIds = {u"gimp"_s}, .pages = {u"gimp.org"_s}, .urls = {u"gimp"_s}},
        {.id = u"com.example.notes"_s, .name = u"Notes"_s, .desktopIds = {}, .pages = {u"github.com/a/notes"_s}, .urls = {u"notes"_s}},
    });
}

appimage::Source github() {
    return *appimage::parseSource(u"https://github.com/owner/app"_s);
}

}  // namespace

class ScreenshotsTest : public QObject {
    Q_OBJECT

 private slots:
    void findsOnlyTheSameApp() {
        const auto apps = index();
        QCOMPARE(apps.find({.package = u"x"_s, .title = u"x"_s, .appId = u"org.gimp.GIMP.desktop"_s, .url = {}}), QStringList{u"gimp"_s});
        QCOMPARE(apps.find({.package = u"gimp"_s, .title = u"GIMP"_s, .appId = u"gimp.desktop"_s, .url = {}}), QStringList{u"gimp"_s});
        QCOMPARE(apps.find({.package = u"notes-bin"_s, .title = u"notes-bin"_s, .appId = {}, .url = u"https://github.com/a/Notes.git"_s}),
            QStringList{u"notes"_s});
        // the same name alone is another app
        QVERIFY(apps.find({.package = u"notes"_s, .title = u"Notes"_s, .appId = {}, .url = u"https://github.com/b/notes"_s}).isEmpty());
        // and so is the same project under another name
        QVERIFY(apps.find({.package = u"notes-cli"_s, .title = u"Notes CLI"_s, .appId = {}, .url = u"https://github.com/a/notes"_s}).isEmpty());
    }

    void readsACatalog() {
        QTemporaryDir folder;
        QFile file(folder.filePath(u"flathub.xml"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<components version=\"1.0\" origin=\"flathub\">\n"
            "  <component type=\"desktop-application\">\n"
            "    <id>org.example.App</id><name>App</name><summary>An app</summary>\n"
            "    <url type=\"homepage\">https://www.example.org/app/</url>\n"
            "    <launchable type=\"desktop-id\">app.desktop</launchable>\n"
            "    <screenshots><screenshot type=\"default\"><image type=\"source\">https://dl.flathub.org/media/a.png</image></screenshot></screenshots>\n"
            "  </component>\n"
            "  <component type=\"desktop-application\"><id>org.example.Bare</id><name>Bare</name><summary>No pictures</summary></component>\n"
            "</components>\n"
            "\n");
        file.close();
        const auto apps = screenshots::readIndex(file.fileName());
        QCOMPARE(apps.find({.package = u"app"_s, .title = u"App"_s, .appId = {}, .url = u"https://example.org/app"_s}),
            QStringList{u"https://dl.flathub.org/media/a.png"_s});
        QVERIFY(apps.find({.package = u"bare"_s, .title = u"Bare"_s, .appId = u"org.example.Bare"_s, .url = {}}).isEmpty());
    }

    void takesPicturesFromAReadme() {
        const auto markdown = QString::fromLatin1("\n"
            "![logo](assets/logo.png) ![build](https://img.shields.io/badge/a-b) ![CI](https://github.com/owner/app/actions/workflows/ci.yml/badge.svg)\n"
            "![The main window](docs/main.png \"Main\")\n"
            "<img src=\"https://github.com/owner/app/blob/main/shots/two.jpg\" width=\"600\">\n"
            "<img src='/shots/three.png'>\n"
            "<img src=\"https://github.com/user-attachments/assets/0000-1111\" alt=\"settings\">\n"
            "<img src=\"small.png\" width=\"32\">\n"
            "![elsewhere](https://tracker.example.com/pixel.png) ![plain](http://raw.githubusercontent.com/o/r/a.png)\n"
            "## Our sponsors\n"
            "<img src=\"backer.png\">\n"
            "## More\n"
            "```\n"
            "![code](docs/code.png)\n"
            "```\n"
            "\n");
        QCOMPARE(screenshots::readmeImages(markdown, github()),
            (QStringList{u"https://raw.githubusercontent.com/owner/app/HEAD/docs/main.png"_s,
                u"https://raw.githubusercontent.com/owner/app/main/shots/two.jpg"_s,
                u"https://raw.githubusercontent.com/owner/app/HEAD/shots/three.png"_s,
                u"https://github.com/user-attachments/assets/0000-1111"_s}));
    }
};

QTEST_GUILESS_MAIN(ScreenshotsTest)
#include "test_screenshots.moc"
