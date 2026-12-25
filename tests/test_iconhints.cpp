// SPDX-License-Identifier: GPL-3.0-or-later
#include "packagekind.hpp"
#include "projectpictures.hpp"

#include <QBuffer>
#include <QTest>

using namespace Qt::StringLiterals;
using packagekind::Kind;

class TestIconHints : public QObject {
    Q_OBJECT

 private slots:
    void kinds_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("description");
        QTest::addColumn<int>("kind");
        const auto row = [](const char* name, const char* description, Kind kind) {
            QTest::newRow(name) << QString::fromLatin1(name) << QString::fromLatin1(description) << static_cast<int>(kind);
        };
        row("qt6-jpegxl-image-plugin", "Qt6 plug-in to allow Qt6 and KDE based applications to read/write JXL images", Kind::Plugin);
        row("ttf-dejavu", "Font family based on the Bitstream Vera Fonts", Kind::Font);
        row("noto-fonts", "Google Noto TTF fonts", Kind::Font);
        row("nvidia-utils", "NVIDIA drivers utilities and libraries", Kind::Driver);
        row("linux-firmware", "Firmware files for Linux", Kind::Driver);
        row("lib32-glibc", "GNU C Library (32-bit)", Kind::Library);
        row("zlib", "Compression library implementing the deflate compression method", Kind::Library);
        row("python-requests", "Python HTTP for Humans", Kind::Library);
        row("libreoffice-fresh", "LibreOffice branch", Kind::Unknown);
        row("ripgrep", "A search tool that combines the usability of ag with the raw speed of grep", Kind::CommandLine);
        row("python312", "Major release 3.12 of the Python high-level programming language", Kind::CommandLine);
        row("filesystem", "Base Arch Linux files", Kind::Unknown);
    }
    void kinds() {
        QFETCH(QString, name);
        QFETCH(QString, description);
        QTEST(static_cast<int>(packagekind::of(name, description)), "kind");
    }

    void versions() {
        QCOMPARE(packagekind::withoutVersion(u"python312"_s), u"python"_s);
        QCOMPARE(packagekind::withoutVersion(u"python3.12"_s), u"python"_s);
        QCOMPARE(packagekind::withoutVersion(u"openssl-1.1"_s), u"openssl"_s);
        QCOMPARE(packagekind::withoutVersion(u"python"_s), QString());
        QCOMPARE(packagekind::withoutVersion(u"x264"_s), QString());
        QCOMPARE(packagekind::withoutVersion(u"1234"_s), QString());
    }

    void questions() {
        const auto ask = [](const QString& link) { return ProjectPictures::question(*appimage::parseSource(link)).toString(QUrl::FullyEncoded); };
        QCOMPARE(ask(u"https://github.com/owner/repo"_s), u"https://github.com/owner.png?size=256"_s);
        QCOMPARE(ask(u"https://gitlab.com/group/sub/repo"_s), u"https://gitlab.com/api/v4/projects/group%2Fsub%2Frepo"_s);
        QCOMPARE(ask(u"https://codeberg.org/owner/repo"_s), u"https://codeberg.org/api/v1/repos/owner/repo"_s);
    }

    void answers() {
        using appimage::Forge;
        const auto in = [](const QByteArray& answer, Forge forge) { return ProjectPictures::pictureIn(QByteArray(answer).replace('\'', '"'), forge).toString(); };
        const auto own   = in("{'avatar_url':'https://gitlab.com/uploads/a.png','namespace':{'avatar_url':'/b.png'}}", Forge::GitLab);
        const auto group = in("{'avatar_url':null,'namespace':{'avatar_url':'/uploads/b.png'}}", Forge::GitLab);
        const auto owner = in("{'avatar_url':'','owner':{'avatar_url':'https://codeberg.org/avatars/c'}}", Forge::Codeberg);
        const auto local = in("{'avatar_url':'file:///etc/passwd'}", Forge::Codeberg);
        QCOMPARE(own, u"https://gitlab.com/uploads/a.png"_s);
        QCOMPARE(group, u"https://gitlab.com/uploads/b.png"_s);
        QCOMPARE(owner, u"https://codeberg.org/avatars/c"_s);
        QCOMPARE(local, QString());
        QCOMPARE(in("no json", Forge::GitLab), QString());
    }

    void pictures() {
        QImage large(600, 300, QImage::Format_ARGB32);
        large.fill(Qt::red);
        QByteArray data;
        QBuffer buffer(&data);
        buffer.open(QIODevice::WriteOnly);
        QVERIFY(large.save(&buffer, "PNG"));
        const auto image = ProjectPictures::decode(data);
        QVERIFY(image);
        QCOMPARE(image->size(), QSize(256, 128));
        QVERIFY(!ProjectPictures::decode("<svg xmlns='http://www.w3.org/2000/svg' width='9' height='9'/>"));
        QVERIFY(!ProjectPictures::decode("<html>Sign in</html>"));
        QVERIFY(!ProjectPictures::decode({}));
    }
};

QTEST_GUILESS_MAIN(TestIconHints)
#include "test_iconhints.moc"
