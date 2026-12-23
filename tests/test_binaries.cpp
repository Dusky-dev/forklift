// SPDX-License-Identifier: GPL-3.0-or-later
#include "binaries.hpp"
#include "strays.hpp"
#include "wrapper.hpp"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

#include <archive.h>
#include <archive_entry.h>
#include <sys/stat.h>

using namespace Qt::StringLiterals;

namespace {

/// The start of a program for `machine`; 62 is x86-64.
QByteArray elf(char machine = 62, const QByteArray& rest = "rest") {
    QByteArray head("\x7f" "ELF\2\1\1", 7);
    head.resize(20, '\0');
    head[16] = 3;
    head[18] = machine;
    return head + rest;
}

struct Entry {
    const char* path;
    QByteArray data;
    unsigned mode    = 0755;
    const char* link = nullptr;
};

bool pack(const QString& file, const QList<Entry>& entries, bool zip = false) {
    auto* out = archive_write_new();
    if (zip) {
        archive_write_set_format_zip(out);
    } else {
        archive_write_add_filter_gzip(out);
        archive_write_set_format_pax_restricted(out);
    }
    bool good = archive_write_open_filename(out, QFile::encodeName(file).constData()) == ARCHIVE_OK;
    for (const auto& [path, data, mode, link] : entries) {
        auto* entry = archive_entry_new();
        archive_entry_set_pathname(entry, path);
        archive_entry_set_perm(entry, mode);
        archive_entry_set_filetype(entry, link != nullptr ? AE_IFLNK : AE_IFREG);
        if (link != nullptr) {
            archive_entry_set_symlink(entry, link);
        }
        archive_entry_set_size(entry, data.size());
        good = good && archive_write_header(out, entry) == ARCHIVE_OK && archive_write_data(out, data.constData(), static_cast<std::size_t>(data.size())) == data.size();
        archive_entry_free(entry);
    }
    good = archive_write_close(out) == ARCHIVE_OK && good;
    archive_write_free(out);
    return good;
}

bool write(const QString& path, const QByteArray& data) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

QByteArray read(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

QStringList names(const binaries::Contents& contents) {
    QStringList list;
    for (const auto& program : contents.programs) {
        list << program.name;
    }
    return list;
}

}  // namespace

class TestBinaries : public QObject {
    Q_OBJECT

 private slots:
    void fileNames_data() {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("name");  // empty: not a program
        const auto row = [](const char* file, const char* name) { QTest::newRow(file) << QString::fromLatin1(file) << QString::fromLatin1(name); };
        row("ripgrep-14.1.0-x86_64-unknown-linux-musl.tar.gz", "ripgrep");
        row("uv-x86_64-unknown-linux-gnu.tar.gz", "uv");
        row("lazygit_0.44.1_Linux_x86_64.tar.gz", "lazygit");
        row("helix-24.07-x86_64-linux.tar.xz", "helix");
        row("rust-analyzer-x86_64-unknown-linux-gnu.gz", "rust-analyzer");
        row("deno-x86_64-unknown-linux-gnu.zip", "deno");
        row("jq-linux-amd64", "jq");
        row("jq-linux64", "jq");
        row("yt-dlp", "yt-dlp");
        row("yt-dlp_linux", "yt-dlp");
        row("tool.linux-amd64", "tool");
        row("tool-linux-amd64-v1.2.3", "tool");
        row("kind-linux-amd64", "kind");
        row("yt-dlp.exe", "");
        row("yt-dlp_macos", "");
        row("tool-darwin-x86_64.tar.gz", "");
        row("tool-x86_64-pc-windows-msvc.zip", "");
        row("tool-win64.zip", "");
        row("tool-linux-amd64.sha256", "");
        row("tool-linux-amd64.tar.gz.asc", "");
        row("tool-linux-amd64.deb", "");
        row("tool-1.2.tar.gz", "");
        row("tool-linux-src.tar.gz", "");
        row("SHA2-256SUMS", "");
        row("checksums", "");
        row("LICENSE", "");
        row("install", "");
    }

    void fileNames() {
        QFETCH(QString, file);
        QFETCH(QString, name);
        QCOMPARE(binaries::isProgram(file), !name.isEmpty());
        if (!name.isEmpty()) {
            QCOMPARE(binaries::programName(file), name);
        }
    }

    void archives() {
        const QTemporaryDir folder;
        const auto file = folder.filePath(u"download"_s);
        QVERIFY(pack(file, {{"tool-1.0/README.md", "text", 0644}, {"tool-1.0/tool", elf()}, {"tool-1.0/bin/helper", elf(62, "x")},
                               {"tool-1.0/arm", elf(-73)}, {"tool-1.0/install", "#!/bin/sh\n"}, {"tool-1.0/share/man/man1/tool.1", "text", 0644}}));
        const auto contents = binaries::unpack(file, u"tool-1.0-linux-amd64.tar.gz"_s, folder.path());
        QCOMPARE(names(contents), (QStringList{u"tool"_s, u"helper"_s}));
        QCOMPARE(read(contents.programs.first().path), elf());
        QVERIFY(!contents.extras);
        QVERIFY(contents.foreign);
    }

    void hostileArchive() {
        const QTemporaryDir folder;
        QVERIFY(QDir(folder.path()).mkpath(u"a/b"_s));
        const auto file = folder.filePath(u"download"_s);
        QVERIFY(pack(file, {{"../../evil", elf()}, {"/tmp/pi-test-absolute", elf()}, {"link", {}, 0777, "/etc/passwd"}, {".hidden", elf()}, {"..", elf()}}));
        const auto contents = binaries::unpack(file, u"tool-linux.tar.gz"_s, folder.filePath(u"a/b"_s));
        for (const auto& program : contents.programs) {
            QCOMPARE(QFileInfo(program.path).path(), folder.filePath(u"a/b"_s));
            QVERIFY(!program.name.contains(u'/') && !program.name.startsWith(u'.'));
        }
        QVERIFY(!names(contents).contains(u"link"_s));
        QVERIFY(!QFileInfo::exists(folder.filePath(u"evil"_s)));
        QVERIFY(!QFileInfo::exists(u"/tmp/pi-test-absolute"_s));
    }

    void librariesAndScripts() {
        const QTemporaryDir folder;
        const auto file = folder.filePath(u"download"_s);
        QVERIFY(pack(file, {{"tool/lib/libx.so.1", elf()}, {"tool/run", "#!/bin/sh\n"}, {"tool/notes", "#!text", 0644}}));
        const auto contents = binaries::unpack(file, u"tool-linux.tar.gz"_s, folder.path());
        QCOMPARE(names(contents), QStringList{u"run"_s});
        QVERIFY(contents.extras);
    }

    void otherKindsOfFile() {
        const QTemporaryDir folder;
        const auto file = folder.filePath(u"download"_s);
        const auto work = [&folder](const QString& name) {
            QDir(folder.path()).mkpath(name);
            return folder.filePath(name);
        };
        QVERIFY(pack(file, {{"tool", elf()}}, true));
        QCOMPARE(names(binaries::unpack(file, u"tool-linux-x64.zip"_s, work(u"zip"_s))), QStringList{u"tool"_s});
        // a script that ends in an archive, as Python programs do, is one program
        const auto zipped = read(file);
        QVERIFY(write(file, "#!/usr/bin/env python3\n" + zipped));
        const auto bare = binaries::unpack(file, u"tool"_s, work(u"bare"_s));
        QCOMPARE(names(bare), QStringList{u"tool"_s});
        QCOMPARE(bare.programs.first().path, file);
        QVERIFY(write(file, elf(-73)));
        QVERIFY(binaries::unpack(file, u"tool-linux"_s, work(u"arm"_s)).foreign);
        QVERIFY(write(file, "<html>"));
        QVERIFY(binaries::unpack(file, u"tool-linux"_s, work(u"html"_s)).programs.isEmpty());
        QVERIFY(binaries::unpack(file, u"tool-linux.tar.gz"_s, work(u"broken"_s)).programs.isEmpty());
    }

    void cutOffArchive() {
        const QTemporaryDir folder;
        const auto file = folder.filePath(u"download"_s);
        QByteArray noise(300'000, '\0');
        for (qsizetype i = 0; i < noise.size(); ++i) {
            noise[i] = static_cast<char>((i * 2654435761U) >> 13U);
        }
        QVERIFY(pack(file, {{"tool", elf(62, noise)}, {"other", elf(62, noise)}}));
        const auto whole = read(file);
        QVERIFY(write(file, whole.first(whole.size() / 2)));
        QVERIFY(binaries::unpack(file, u"tool-linux.tar.gz"_s, folder.path()).programs.isEmpty());
    }

    void placing() {
        const QTemporaryDir folder;
        const auto from   = folder.filePath(u"new"_s);
        const auto target = folder.filePath(u"bin/tool"_s);
        QVERIFY(write(from, "new"));
        QVERIFY(binaries::place(from, target));
        QVERIFY(QFileInfo(target).isExecutable());
        // a link is replaced, what it points to stays
        const auto precious = folder.filePath(u"precious"_s);
        QVERIFY(write(precious, "keep") && QFile::remove(target) && QFile::link(precious, target));
        QVERIFY(binaries::place(from, target));
        QCOMPARE(read(precious), "keep");
        QCOMPARE(read(target), "new");
        QVERIFY(!QFileInfo(target).isSymLink());
        // a folder is not, and nothing is left behind
        QVERIFY(QDir(folder.path()).mkpath(u"bin/folder"_s));
        QVERIFY(!binaries::place(from, folder.filePath(u"bin/folder"_s)));
        QCOMPARE(QDir(folder.filePath(u"bin"_s)).entryList(QDir::Files | QDir::Hidden), QStringList{u"tool"_s});
    }

    void scanning() {
        const QTemporaryDir folder;
        const auto bin = folder.filePath(u"bin"_s);
        QVERIFY(write(folder.filePath(u"src"_s), "x"));
        for (const auto& name : {u"/b"_s, u"/A"_s}) {
            QVERIFY(binaries::place(folder.filePath(u"src"_s), bin + name));
        }
        QVERIFY(write(bin + u"/notes"_s, "text"));
        // a link belongs to whatever made it, and can't be linked to a project
        QVERIFY(QFile::link(bin + u"/A"_s, bin + u"/c"_s) && QFile::link(u"/nowhere"_s, bin + u"/dangling"_s));
        QVERIFY(QFile::link(bin, folder.filePath(u"same"_s)));
        const auto found = binaries::scan({bin, folder.filePath(u"same"_s), folder.filePath(u"missing"_s)});
        QCOMPARE(found, (QList<binaries::Found>{{bin + u"/A"_s, 1}, {bin + u"/b"_s, 1}}));
    }

    void secondCopies() {
        QCOMPARE(binaries::commandNames(u"hoard-bin"_s, {u"usr/bin/"_s, u"/usr/bin/hoard"_s, u"usr/bin/hoardd"_s, u"usr/share/x"_s}, {u"other"_s}),
            (QStringList{u"hoard"_s, u"hoardd"_s}));
        QCOMPARE(binaries::commandNames(u"hoard-bin"_s, {}, {u"hoard=1.0"_s}), (QStringList{u"hoard-bin"_s, u"hoard"_s}));

        const QTemporaryDir folder;
        const auto bin = folder.filePath(u"bin"_s);
        QVERIFY(write(folder.filePath(u"src"_s), "x"));
        QVERIFY(binaries::place(folder.filePath(u"src"_s), bin + u"/hoard"_s));
        // only starts the system's program, or leads to it: no copy
        QVERIFY(write(folder.filePath(u"src"_s), "#!/bin/sh\nexec /usr/bin/env \"$@\"\n"));
        QVERIFY(binaries::place(folder.filePath(u"src"_s), bin + u"/env"_s));
        QVERIFY(QFile::link(u"/usr/bin/env"_s, bin + u"/linked"_s));
        QVERIFY(write(bin + u"/notes"_s, "not a program"));
        QCOMPARE(binaries::copies({u"hoard"_s, u"env"_s, u"linked"_s, u"notes"_s, u"missing"_s}, {bin}), QStringList{bin + u"/hoard"_s});
    }

    void straysOfTheSystem() {
        const QTemporaryDir folder;
        const auto root = QFileInfo(folder.path()).canonicalFilePath();
        const auto bin  = root + u"/bin"_s;
        const auto opt  = root + u"/opt"_s;
        QVERIFY(QDir().mkpath(bin) && QDir().mkpath(opt) && QFile::link(bin, root + u"/sbin"_s));
        const auto program = [](const QString& path, const QByteArray& contents) {
            return write(path, contents) && QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        };
        QVERIFY(program(bin + u"/packaged"_s, "x"));
        QVERIFY(program(bin + u"/mine"_s, "x"));
        QVERIFY(program(bin + u"/wrapper"_s, "#!/bin/sh\nexec /usr/bin/true\n"));
        QVERIFY(write(bin + u"/notes"_s, "x"));  // not a program
        QVERIFY(program(opt + u"/app"_s, "x") && program(opt + u"/packagedApp"_s, "x"));
        QVERIFY(QFile::link(opt + u"/app"_s, bin + u"/app"_s));
        QVERIFY(QFile::link(opt + u"/packagedApp"_s, bin + u"/alias"_s));
        QVERIFY(QFile::link(opt + u"/gone"_s, bin + u"/dangling"_s));

        const QSet<QString> owned{bin + u"/packaged"_s, opt + u"/packagedApp"_s};
        // given through a link: what is asked for are the real paths
        const auto sbin  = root + u"/sbin"_s;
        const auto found = binaries::scanStrays({sbin, bin}, [&](const QSet<QString>& paths) { return paths & owned; });
        QCOMPARE(found, (QList<binaries::Found>{
                            {sbin + u"/app"_s, 0, opt + u"/app"_s},
                            {sbin + u"/dangling"_s, 0, opt + u"/gone"_s},
                            {sbin + u"/mine"_s, 1},
                            {sbin + u"/wrapper"_s, 29},
                        }));
    }

    void launchers_data() {
        QTest::addColumn<QByteArray>("contents");
        QTest::addColumn<bool>("listed");
        const auto row = [](const char* name, const QByteArray& contents, bool listed) { QTest::newRow(name) << contents << listed; };
        row("its own home folder", "#!/bin/sh\n\nREAL_HOME=\"$HOME\"\nmkdir -p \"$REAL_HOME/.config/steam\"\n\nexec env \\\n  HOME=\"$REAL_HOME/.config/steam\" \\\n  /usr/bin/steam \"$@\"\n", false);
        row("pip", "#!/home/u/venv/bin/python3\n# -*- coding: utf-8 -*-\nimport sys\nfrom accelerate.commands.accelerate_cli import main\nif __name__ == '__main__':\n    sys.exit(main())\n", false);
        row("pip, a class", "#!/usr/bin/python\nfrom tool.cli import App\nsys.exit(App.run())\n", false);
        row("a python script of its own", "#!/usr/bin/env python3\nimport sys\nfrom pathlib import Path\ndef main():\n    print(Path.home())\nsys.exit(main())\n", true);
        row("exec a system program", "#!/bin/sh\nexec /usr/bin/steam \"$@\"\n", false);
        row("exec by name", "#!/usr/bin/env bash\n# steam\nexport GDK_SCALE=2\n  exec steam \"$@\"\n", false);
        row("flatpak", "#!/bin/sh\nflatpak run com.valvesoftware.Steam \"$@\"\n", false);
        row("absolute path", "#!/bin/bash\n/usr/lib/steam/steam -silent \"$@\"\n", false);
        row("variables first", "#!/bin/sh\nSDL_VIDEODRIVER=x11 /opt/game/run \"$@\"\n", false);
        row("home path", "#!/bin/sh\n\"$HOME/Games/steam/steam.sh\" \"$@\"\n", false);
        row("a script of its own", "#!/bin/sh\necho hello\n", true);
        row("redirecting its output", "#!/bin/sh\nexec 2>/dev/null\necho hello\n", true);
        row("a long script", "#!/bin/sh\n" + QByteArray("echo hello\n").repeated(500) + "exec /usr/bin/true\n", true);
        row("not a script", "\x7f" "ELF\nexec /usr/bin/steam\n", true);
    }

    void launchers() {
        QFETCH(const QByteArray, contents);
        QFETCH(const bool, listed);
        const QTemporaryDir folder;
        const auto path = folder.filePath(u"tool"_s);
        QVERIFY(write(path, contents));
        QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        QCOMPARE(!binaries::scan({folder.path()}).isEmpty(), listed);
    }

    void stamps() {
        const QTemporaryDir folder;
        const auto file = folder.filePath(u"tool"_s);
        QVERIFY(binaries::stamp(file).isEmpty());
        QVERIFY(write(file, "one"));
        const auto before = binaries::stamp(file);
        QCOMPARE(binaries::stamp(file), before);
        QVERIFY(write(file, "three"));
        QVERIFY(binaries::stamp(file) != before);
    }

    void packageNames() {
        QCOMPARE(wrapper::packageName(u"Tool"_s), u"tool-forklift"_s);
        QCOMPARE(wrapper::packageVersion(u"tool"_s, u"v1.2.3"_s), u"1.2.3-1"_s);
        QCOMPARE(wrapper::packageVersion(u"tool"_s, u"tool-v1.2-rc.1"_s), u"1.2_rc.1-1"_s);
        QCOMPARE(wrapper::packageVersion(u"tool"_s, u"release/2:3 x"_s), u"release_2_3_x-1"_s);
        QCOMPARE(wrapper::packageVersion(u"tool"_s, u"nightly"_s), u"nightly-1"_s);
        QCOMPARE(wrapper::packageVersion(u"tool"_s, QString()), u"0-1"_s);
    }

    void packagesPrograms() {
        const QTemporaryDir folder;
        const auto tool = folder.filePath(u"program0"_s);
        QVERIFY(write(tool, elf()));
        // a mark for running as root is not taken over
        QVERIFY(::chmod(QFile::encodeName(tool).constData(), 04755) == 0);
        const auto path = folder.filePath(u"tool.pkg.tar.zst"_s);
        const auto sum  = wrapper::write({.name = u"tool-forklift"_s, .version = u"1-1"_s, .description = u"one\ndepend = evil"_s,
                                             .url = u"https://example.org"_s, .programs = {{.name = u"tool"_s, .file = tool}}}, path);
        QVERIFY(sum.has_value());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QCryptographicHash::hash(file.readAll(), QCryptographicHash::Sha256), *sum);

        auto* reader = archive_read_new();
        archive_read_support_filter_all(reader);
        archive_read_support_format_all(reader);
        QCOMPARE(archive_read_open_filename(reader, QFile::encodeName(path).constData(), 65536), ARCHIVE_OK);
        QStringList names;
        archive_entry* entry = nullptr;
        while (archive_read_next_header(reader, &entry) == ARCHIVE_OK) {
            names << QString::fromUtf8(archive_entry_pathname(entry));
            QCOMPARE(archive_entry_uid(entry), 0);
            QByteArray data(archive_entry_size(entry), '\0');
            QCOMPARE(archive_read_data(reader, data.data(), static_cast<std::size_t>(data.size())), data.size());
            if (names.last() == ".PKGINFO"_L1) {
                QVERIFY(data.contains("\npkgdesc = one depend = evil\n"));
            } else if (names.last() == "usr/bin/tool"_L1) {
                QCOMPARE(data, elf());
                QCOMPARE(archive_entry_perm(entry), 0755U);
            }
        }
        archive_read_free(reader);
        QCOMPARE(names, QStringList({u".PKGINFO"_s, u".MTREE"_s, u"usr/"_s, u"usr/bin/"_s, u"usr/bin/tool"_s}));

        QVERIFY(!wrapper::write({.name = u"a"_s, .version = u"1-1"_s, .description = {}, .url = {}, .programs = {{.name = u"a"_s, .file = u"/nowhere"_s}}},
            folder.filePath(u"none.pkg.tar.zst"_s)));
        QVERIFY(!QFile::exists(folder.filePath(u"none.pkg.tar.zst"_s)));
    }

    void strayFacts() {
        const QTemporaryDir folder;
        const auto at = [&folder](const char* name) { return folder.filePath(QLatin1StringView(name)); };
        QVERIFY(QDir().mkpath(at("bin")) && QDir().mkpath(at("hooks/deeper")));
        const auto tool = at("bin/tool");
        const auto name = tool.toUtf8();
        QVERIFY(write(tool, "x"));
        QVERIFY(write(at("hooks/a.hook"), "[Action]\nExec = " + name + " --all\n"));
        QVERIFY(write(at("hooks/b.hook"), "Exec = " + name + "-other\nExec = /opt" + name + "\nExec = " + name + ".bak\n"));
        QVERIFY(write(at("hooks/c.hook"), "# Starts " + name + "."));
        QVERIFY(write(at("hooks/deeper/d.service"), "ExecStart=" + name));
        QVERIFY(QFile::link(tool, at("bin/alias")));

        auto facts = strays::inspect(tool, {{at("hooks")}}, {at("bin")});
        std::ranges::sort(facts.usedBy);
        QCOMPARE(facts.usedBy, QStringList({at("bin/alias"), at("hooks/a.hook"), at("hooks/c.hook")}));
        QVERIFY(facts.target.isEmpty() && !facts.rootRights);
        QVERIFY(strays::inspect(tool, {{at("hooks"), true}}, {}).usedBy.contains(at("hooks/deeper/d.service")));
        const auto link = strays::inspect(at("bin/alias"), {{at("hooks")}}, {at("bin")});
        QCOMPARE(link.target, tool);
        QVERIFY(link.usedBy.isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestBinaries)
#include "test_binaries.moc"
