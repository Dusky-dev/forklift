// SPDX-License-Identifier: GPL-3.0-or-later
#include "pythonimports.hpp"
#include "pythonpackages.hpp"
#include "pythonremoval.hpp"
#include "pythonchanges.hpp"
#include "pythonchecks.hpp"
#include "pythoninstall.hpp"
#include "pythonenvironments.hpp"
#include "pythonindex.hpp"
#include "pythonrules.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeZone>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace {

bool write(const QString& path, const QByteArray& data) {
    QFile file(path);
    return QDir().mkpath(QFileInfo(path).path()) && file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

/// A computer with Python 3.14, and packages as pip, pipx, uv and pacman leave them.
class Computer {
 public:
    Computer() {
        [[maybe_unused]] const bool made = write(path("usr/bin/python3.14"), "") && write(path("usr/include/python3.14/patchlevel.h"), "#define PY_VERSION  \"3.14.2\"\n");
    }

    QString path(const QString& below) const { return m_folder.path() + u'/' + below; }
    QString path(const char* below) const { return path(QString::fromUtf8(below)); }

    struct Package {
        QByteArray name;
        QList<QByteArray> needs = {};
        bool requested = true;
        QList<QByteArray> commands = {};
        QByteArray version   = "1.0";
        QByteArray installer = "pip";
        QByteArray directUrl = {};
        QList<QByteArray> files = {};  ///< instead of name/__init__.py
    };

    /// Puts it below `prefix`, for the Python `python`. Returns its record.
    QString add(const QString& prefix, const Package& package, const QString& python = u"3.14"_s) {
        const auto site   = path(prefix) + "/lib/python"_L1 + python + "/site-packages/"_L1;
        const auto folder = QString::fromUtf8(package.name + '-' + package.version + ".dist-info/");
        QByteArray metadata("Metadata-Version: 2.4\nName: " + package.name + "\nVersion: " + package.version + "\nSummary: About " + package.name + '\n');
        for (const auto& need : package.needs) {
            metadata += "Requires-Dist: " + need + '\n';
        }
        QByteArray record(package.files.isEmpty() ? package.name + "/__init__.py,sha256=x,100\n" : QByteArray());
        for (const auto& file : package.files) {
            record += file + ",sha256=x,100\n";
        }
        for (const auto& command : package.commands) {
            record += "../../../bin/" + command + ",sha256=x,20\n";
            write(path(prefix) + "/bin/"_L1 + QString::fromUtf8(command), "#!/usr/bin/python\n");
        }
        write(site + folder + "METADATA"_L1, metadata + "\nName: in the description\n");
        write(site + folder + "RECORD"_L1, record);
        write(site + folder + "INSTALLER"_L1, package.installer + '\n');
        if (package.requested) {
            write(site + folder + "REQUESTED"_L1, "");
        }
        if (!package.directUrl.isEmpty()) {
            write(site + folder + "direct_url.json"_L1, package.directUrl);
        }
        if (package.installer == "pacman") {
            m_owned << site + folder + "METADATA"_L1;
        }
        return site + folder.chopped(1);
    }

    void user(const Package& package) { add(u"home"_s, package); }
    void pacman(Package package) {
        package.installer = "pacman";
        add(u"usr"_s, package);
    }

    /// Puts a file of the user's own code into the folder "code".
    void code(const char* below, const QByteArray& text) { write(path("code/") + QString::fromUtf8(below), text); }
    python::Code readCode(const python::Code& before = {}) const { return python::readCode({path("code")}, before, [] { return false; }); }

    QList<PythonPackage> scan() const {
        const python::Places places{.user = path("home"), .system = path("usr"), .pipx = {path("pipx")}, .systemPipx = {}, .uv = {path("uv")}};
        return python::scan(places, [this](const QSet<QString>& files) { return files & m_owned; }, readCode());
    }

 private:
    QTemporaryDir m_folder;
    QSet<QString> m_owned;
};

PythonPackage named(const QList<PythonPackage>& packages, const QString& name) {
    const auto found = std::ranges::find(packages, name, &PythonPackage::name);
    return found != packages.end() ? *found : PythonPackage();
}

QStringList names(const QList<PythonLink>& links) {
    QStringList all;
    for (const auto& link : links) {
        all << link.name;
    }
    return all;
}

}  // namespace

class TestPython : public QObject {
    Q_OBJECT

 private slots:
    void commandFiles() {
        Computer computer;
        computer.add(u"home"_s, {.name = "tool", .commands = {"tool", "replaced"}});
        // a script or a program that the package ships itself, listed with its size
        computer.add(u"home"_s, {.name = "shipped", .files = {"../../../bin/uv"}});
        QVERIFY(write(computer.path("home/bin/uv"), QByteArray(100, 'x')));
        computer.add(u"home"_s, {.name = "old", .commands = {"linked", "gone"}}, u"3.12"_s);  // for a Python that is gone
        QVERIFY(write(computer.path("home/bin/tool"), QByteArray(20, 'x')));  // as its record says
        QVERIFY(write(computer.path("home/bin/own"), "#!/bin/sh\n"));
        QVERIFY(write(computer.path("home/bin/replaced"), "something else, of another size"));
        QVERIFY(QFile::remove(computer.path("home/bin/linked")));
        QVERIFY(QFile::link(computer.path("home/bin/own"), computer.path("home/bin/linked")));
        QVERIFY(QFile::remove(computer.path("home/bin/gone")));

        const auto bin = QFileInfo(computer.path("home/bin")).canonicalFilePath();
        QCOMPARE(python::commandFiles({computer.path("home"), computer.path("missing")}), (QSet<QString>{bin + u"/tool"_s, bin + u"/uv"_s}));
    }

    void versions_data() {
        QTest::addColumn<QString>("version");
        QTest::addColumn<QString>("specifier");
        QTest::addColumn<bool>("good");
        const auto row = [](const char* version, const char* specifier, bool good) {
            QTest::newRow(qPrintable(QLatin1StringView(version) + u' ' + QLatin1StringView(specifier))) << QString::fromUtf8(version) << QString::fromUtf8(specifier) << good;
        };
        row("1.0", "", true);
        row("1.10", ">1.9", true);
        row("1.0", "==1.0.0", true);
        row("2.5.1", ">=2,<3", true);
        row("3.0", ">=2,<3", false);
        row("3.0rc1", "<3", false);
        row("3.0rc1", ">=3", false);
        row("3.0rc1", ">=3.0b2", true);
        row("3.0.dev1", "<3.0a1", true);
        row("3.0.post1", ">3.0", false);
        row("3.0.post1", ">=3.0", true);
        row("3.0.post2", ">3.0.post1", true);
        row("2.4.7", "~=2.4", true);
        row("3.0", "~=2.4", false);
        row("2.4.9", "~=2.4.2", true);
        row("2.5", "~=2.4.2", false);
        row("2.4.9", "==2.4.*", true);
        row("2.40", "==2.4.*", false);
        row("2", "==2.0.*", true);
        row("2.4.9", "!=2.4.*", false);
        row("2.1+cu126", "==2.1", true);
        row("2.1+cu126", "==2.1+cpu", false);
        row("2.1+cu126", ">2.1", false);
        row("1!1.0", ">2025.1", true);
        row("2025.1", "===2025.1", true);
        row("1.0-1", "==1.0.post1", true);
        row("v1.0-Beta.2", "==1.0b2", true);
    }
    void versions() {
        QFETCH(QString, version);
        QFETCH(QString, specifier);
        QTEST(python::satisfies(version, specifier).value_or(false), "good");
        QVERIFY(python::satisfies(version, specifier).has_value());
    }

    void aboveVersions() {
        for (const auto& [version, specifier] : std::initializer_list<std::pair<QString, QString>>{{u"2"_s, u"<2"_s}, {u"3.1"_s, u">=2,<3"_s}, {u"8.1.7"_s, u"==8.1.0"_s}, {u"2.1"_s, u"==2.0.*"_s}, {u"3.0"_s, u"~=2.1"_s}, {u"2.1"_s, u"<=2"_s}}) {
            QVERIFY2(python::isAbove(version, specifier), qPrintable(version + specifier));
        }
        for (const auto& [version, specifier] : std::initializer_list<std::pair<QString, QString>>{{u"1"_s, u"<2"_s}, {u"1"_s, u">=2,<3"_s}, {u"8.0"_s, u"==8.1"_s}, {u"2.0.5"_s, u"==2.0.*"_s}, {u"2.0"_s, u"~=2.1"_s}, {u"2.2"_s, u"~=2.1"_s}, {u"2"_s, u"!=2"_s}, {u"2"_s, {}}, {u"x"_s, u"<2"_s}}) {
            QVERIFY2(!python::isAbove(version, specifier), qPrintable(version + specifier));
        }
    }

    void strangeVersions() {
        QVERIFY(!python::satisfies(u"unknown"_s, u">1"_s));
        QVERIFY(!python::satisfies(u"1.0"_s, u">=1.*"_s));
        QVERIFY(!python::satisfies(u"1.0"_s, u"1.0"_s));
        QVERIFY(!python::satisfies(u"99999999999999999999999"_s, u">1"_s));
    }

    void requirements() {
        const auto plain = python::parseRequirement(u"Foo.Bar"_s);
        QVERIFY(plain);
        QCOMPARE(plain->key, u"foo-bar"_s);
        QVERIFY(plain->specifier.isEmpty() && plain->marker.isEmpty() && plain->extras.isEmpty());

        const auto full = python::parseRequirement(u"requests[socks,Use_Chardet]>=2.22.0,<3 ; python_version < \"3.15\""_s);
        QVERIFY(full);
        QCOMPARE(full->name, u"requests"_s);
        QCOMPARE(full->extras, QStringList({u"socks"_s, u"use-chardet"_s}));
        QCOMPARE(full->specifier, u">=2.22.0,<3"_s);
        QCOMPARE(full->marker, u"python_version < \"3.15\""_s);

        const auto old = python::parseRequirement(u"six (>=1.9)"_s);
        QVERIFY(old);
        QCOMPARE(old->specifier, u">=1.9"_s);

        const auto link = python::parseRequirement(u"tool @ git+https://example.org/tool.git@main ; extra == 'dev'"_s);
        QVERIFY(link);
        QCOMPARE(link->key, u"tool"_s);
        QVERIFY(link->specifier.isEmpty());
        QCOMPARE(link->marker, u"extra == 'dev'"_s);

        QVERIFY(!python::parseRequirement(u"-e ."_s));
        QVERIFY(!python::parseRequirement(QString()));
    }

    void markers() {
        const auto here = python::environment(u"3.14.2"_s);
        QVERIFY(python::applies({}, here));
        QVERIFY(python::applies(u"python_version >= \"3.9\""_s, here));  // as versions, not as text
        QVERIFY(!python::applies(u"python_full_version < '3.14.2'"_s, here));
        QVERIFY(!python::applies(u"sys_platform == 'win32'"_s, here));
        QVERIFY(python::applies(u"platform_system != \"Windows\" and (os_name == 'nt' or implementation_name == 'cpython')"_s, here));
        QVERIFY(python::applies(u"sys_platform == 'win32' or 'linux' in sys_platform"_s, here));
        QVERIFY(python::applies(u"sys_platform not in 'win32 darwin'"_s, here));
        QVERIFY(!python::applies(u"extra == 'socks'"_s, here));
        QVERIFY(python::applies(u"extra == 'use_chardet'"_s, here, u"use-chardet"_s));
        QVERIFY(!python::applies(u"python_version < '3' and extra == 'socks'"_s, here, u"socks"_s));
        // better one dependency too many than one too few
        QVERIFY(python::applies(u"moon_phase == 'full'"_s, here));
        QVERIFY(python::applies(u"python_version >"_s, here));
        QVERIFY(python::applies(QString(200, u'('), here));
    }

    void labels() {
        Computer computer;
        computer.user({.name = "httpie", .needs = {"requests[socks]>=2", "rich", "colorama; sys_platform == 'win32'"}, .commands = {"http", "https"}});
        computer.user({.name = "requests", .needs = {"urllib3<3", "PySocks>=1.5; extra == 'socks'", "chardet; extra == 'use_chardet'"}, .requested = false});
        computer.user({.name = "urllib3", .requested = false});
        computer.user({.name = "PySocks", .requested = false, .version = "1.7"});
        computer.user({.name = "chardet", .requested = false});
        computer.user({.name = "rich", .requested = false});
        computer.user({.name = "numpy"});
        computer.user({.name = "old-parent", .needs = {"old_child"}, .requested = false});
        computer.user({.name = "old.child", .needs = {"old-parent"}, .requested = false});
        computer.user({.name = "black", .needs = {"aiohttp; extra == 'd'", "chardet; extra == 'dev'", "pytest; extra == 'dev'"}, .commands = {"black"}});
        computer.user({.name = "aiohttp", .needs = {"yarl"}, .requested = false});
        computer.user({.name = "yarl", .requested = false});
        const auto found = computer.scan();

        QCOMPARE(found.size(), 12);
        QCOMPARE(named(found, u"httpie"_s).status, u"wanted"_s);
        QCOMPARE(named(found, u"httpie"_s).commands, QStringList({u"http"_s, u"https"_s}));
        QCOMPARE(named(found, u"httpie"_s).size, 140);
        QCOMPARE(named(found, u"httpie"_s).summary, u"About httpie"_s);
        QCOMPARE(names(named(found, u"httpie"_s).needs), QStringList({u"requests"_s, u"rich"_s}));
        QCOMPARE(named(found, u"requests"_s).status, u"needed"_s);
        QCOMPARE(named(found, u"urllib3"_s).status, u"needed"_s);
        QCOMPARE(names(named(found, u"urllib3"_s).neededBy), QStringList{u"requests"_s});
        QCOMPARE(named(found, u"urllib3"_s).alsoAffected, QStringList{u"httpie"_s});
        QCOMPARE(named(found, u"PySocks"_s).status, u"needed"_s);
        // an optional part of requests that httpie does not ask for
        QCOMPARE(named(found, u"chardet"_s).status, u"leftover"_s);
        QCOMPARE(named(found, u"numpy"_s).status, u"unclear"_s);
        // two that only need each other
        QCOMPARE(named(found, u"old-parent"_s).status, u"leftover"_s);
        QCOMPARE(named(found, u"old.child"_s).status, u"leftover"_s);
        // could have been "pip install black[d]"
        QCOMPARE(named(found, u"aiohttp"_s).status, u"optional"_s);
        QCOMPARE(named(found, u"yarl"_s).status, u"needed"_s);
        for (const auto& package : found) {
            QCOMPARE(package.origin, u"pip"_s);
            QCOMPARE(package.python, u"3.14"_s);
        }
    }

    void whatDoesNotFit() {
        Computer computer;
        computer.user({.name = "pydantic", .needs = {"pydantic-core==2.41.5", "typing-extensions"}});
        computer.user({.name = "pydantic-core", .requested = false, .version = "2.46.0"});
        const auto needs = named(computer.scan(), u"pydantic"_s).needs;
        QCOMPARE(needs.size(), 2);
        QVERIFY(!needs.at(0).fits);
        QCOMPARE(needs.at(0).version, u"2.46.0"_s);
        QVERIFY(!needs.at(1).fits);
        QVERIFY(needs.at(1).version.isEmpty());
    }

    void pacmanPackages() {
        Computer computer;
        computer.pacman({.name = "requests", .needs = {"urllib3", "idna"}});
        computer.pacman({.name = "urllib3", .version = "2.6"});
        computer.user({.name = "urllib3", .requested = false, .version = "1.26"});
        computer.user({.name = "idna", .requested = false});
        computer.user({.name = "mine", .needs = {"requests"}});
        const auto sudo = computer.add(u"usr"_s, {.name = "sudoed"});
        const auto found = computer.scan();

        QCOMPARE(found.size(), 4);  // none of pacman's
        // pacman's requests has pacman's urllib3
        QCOMPARE(named(found, u"urllib3"_s).status, u"leftover"_s);
        QCOMPARE(named(found, u"urllib3"_s).hidden, u"2.6"_s);
        // but only the user's idna
        QCOMPARE(named(found, u"idna"_s).status, u"needed"_s);
        QVERIFY(named(found, u"idna"_s).neededBy.constFirst().packaged);
        QVERIFY(named(found, u"idna"_s).neededBy.constFirst().key.isEmpty());
        QVERIFY(named(found, u"mine"_s).needs.constFirst().packaged);
        QCOMPARE(named(found, u"sudoed"_s).origin, u"sudo"_s);
        QCOMPARE(named(found, u"sudoed"_s).key, sudo);
        QVERIFY(named(found, u"sudoed"_s).system);
    }

    void origins() {
        Computer computer;
        computer.user({.name = "fromgit", .requested = false, .directUrl = "{\"url\":\"https://me:secret@example.org/a.git\",\"vcs_info\":{\"vcs\":\"git\",\"commit_id\":\"abc123\"}}"});
        computer.user({.name = "fromfolder", .directUrl = "{\"url\":\"file:///home/me/my%20code\",\"dir_info\":{\"editable\":true}}"});
        computer.user({.name = "fromfile", .directUrl = "{\"url\":\"https://example.org/a.whl\",\"archive_info\":{}}"});
        computer.user({.name = "bypoetry", .requested = false, .installer = "poetry"});
        const auto found = computer.scan();

        QCOMPARE(named(found, u"fromgit"_s).origin, u"git"_s);
        QCOMPARE(named(found, u"fromgit"_s).address, u"https://example.org/a.git"_s);
        QCOMPARE(named(found, u"fromgit"_s).commit, u"abc123"_s);
        // nothing brings a git link along
        QCOMPARE(named(found, u"fromgit"_s).status, u"unclear"_s);
        QCOMPARE(named(found, u"fromfolder"_s).origin, u"folder"_s);
        QCOMPARE(named(found, u"fromfolder"_s).address, u"/home/me/my code"_s);
        QVERIFY(named(found, u"fromfolder"_s).editable);
        QCOMPARE(named(found, u"fromfile"_s).origin, u"file"_s);
        QCOMPARE(named(found, u"bypoetry"_s).origin, u"other"_s);
        QCOMPARE(named(found, u"bypoetry"_s).status, u"unclear"_s);
    }

    void oldPython() {
        Computer computer;
        computer.add(u"home"_s, {.name = "accelerate", .needs = {"numpy"}, .commands = {"accelerate"}}, u"3.13"_s);
        computer.user({.name = "numpy", .requested = false});
        const auto found = computer.scan();
        QCOMPARE(named(found, u"accelerate"_s).status, u"stranded"_s);
        QCOMPARE(named(found, u"accelerate"_s).python, u"3.13"_s);
        // the two Pythons do not see each other's packages
        QCOMPARE(named(found, u"numpy"_s).status, u"leftover"_s);
    }

    void environments() {
        Computer computer;
        const auto link = [&](const char* environment) {
            QDir().mkpath(computer.path(environment) + "/bin"_L1);
            return QFile::link(computer.path("usr/bin/python3.14"), computer.path(environment) + "/bin/python"_L1);
        };
        computer.add(u"pipx/black"_s, {.name = "black", .needs = {"click"}, .commands = {"black", "blackd"}});
        computer.add(u"pipx/black"_s, {.name = "click", .requested = false});
        QVERIFY(link("pipx/black"));
        QVERIFY(write(computer.path("pipx/black/pipx_metadata.json"), "{\"main_package\":{\"package\":\"black\",\"apps\":[\"black\",\"blackd\"],\"suffix\":\"\"},\"injected_packages\":{}}"));
        computer.add(u"uv/httpie"_s, {.name = "httpie", .commands = {"http", "httpie"}, .installer = "uv"});
        QVERIFY(link("uv/httpie"));
        QVERIFY(write(computer.path("uv/httpie/uv-receipt.toml"),
            "[tool]\nrequirements = [{ name = \"httpie\" }]\nentrypoints = [\n    { name = \"http\", install-path = \"/x/http\", from = \"httpie\" },\n]\n"));
        // made with a Python that was replaced since
        computer.add(u"uv/ruff"_s, {.name = "ruff", .commands = {"ruff"}, .installer = "uv"}, u"3.13"_s);
        QVERIFY(link("uv/ruff"));
        const auto found = computer.scan();

        QCOMPARE(found.size(), 3);
        QCOMPARE(named(found, u"black"_s).origin, u"pipx"_s);
        QCOMPARE(named(found, u"black"_s).commands, QStringList({u"black"_s, u"blackd"_s}));
        QCOMPARE(named(found, u"black"_s).size, 240);  // with click
        QCOMPARE(named(found, u"black"_s).status, u"wanted"_s);
        QCOMPARE(named(found, u"httpie"_s).origin, u"uv"_s);
        QCOMPARE(named(found, u"httpie"_s).commands, QStringList{u"http"_s});
        QCOMPARE(named(found, u"ruff"_s).status, u"stranded"_s);
        QCOMPARE(named(found, u"ruff"_s).commands, QStringList{u"ruff"_s});
    }

    void eggs() {
        Computer computer;
        const auto egg = computer.path("home/lib/python3.14/site-packages/Old_Tool-2.0-py3.14.egg-info/");
        QVERIFY(write(egg + "PKG-INFO"_L1, "Name: Old-Tool\nVersion: 2.0\nSummary: UNKNOWN\n"));
        QVERIFY(write(egg + "requires.txt"_L1, "six\n\n[fast]\nnumpy\n\n[:python_version < \"3\"]\nenum34\n"));
        QVERIFY(write(egg + "installed-files.txt"_L1, "../old_tool.py\n../../../../bin/old-tool\n"));
        QVERIFY(write(egg + "../old_tool.py"_L1, "12345"));
        QVERIFY(write(computer.path("home/bin/old-tool"), "123"));
        computer.user({.name = "six", .requested = false});
        const auto found = computer.scan();
        const auto tool  = named(found, u"Old-Tool"_s);
        QCOMPARE(tool.status, u"wanted"_s);
        QVERIFY(tool.summary.isEmpty());
        QCOMPARE(names(tool.needs), QStringList{u"six"_s});
        QCOMPARE(tool.commands, QStringList{u"old-tool"_s});
        QCOMPARE(tool.size, 8);
    }

    void damaged() {
        Computer computer;
        const auto site = computer.path("home/lib/python3.14/site-packages/");
        QVERIFY(QDir().mkpath(site + "empty-1.0.dist-info"_L1));
        QVERIFY(write(site + "noname-1.0.dist-info/METADATA"_L1, "Version: 1.0\n"));
        QVERIFY(write(site + "~umpy-1.0.dist-info/METADATA"_L1, "Name: numpy\nVersion: 1.0\n"));
        QVERIFY(computer.scan().isEmpty());
        QVERIFY(python::scan({.user = u"/nowhere"_s, .system = u"/nowhere"_s, .pipx = {}, .systemPipx = {}, .uv = {}}, {}).isEmpty());
    }

    void removing() {
        Computer computer;
        computer.user({.name = "httpie", .needs = {"requests[socks]>=2", "rich"}, .commands = {"http"}});
        computer.user({.name = "requests", .needs = {"urllib3>=2", "PySocks; extra == 'socks'"}, .requested = false, .version = "2.5"});
        computer.user({.name = "urllib3", .requested = false, .version = "2.1"});
        computer.user({.name = "PySocks", .requested = false});
        computer.user({.name = "rich", .requested = false});
        computer.user({.name = "notebook", .needs = {"rich"}});
        computer.pacman({.name = "system-tool", .needs = {"urllib3"}});
        const auto packages = computer.scan();
        const auto keyOf    = [&packages](const QString& name) { return named(packages, name).key; };

        // urllib3 is needed by something of pacman's, and rich by the notebook
        auto result = python::removal(packages, {keyOf(u"httpie"_s)});
        QVERIFY(result.breaks.isEmpty());
        QCOMPARE(result.commands, QStringList{u"http"_s});
        QCOMPARE(result.leftoverNames, (QStringList{u"PySocks"_s, u"requests"_s}));
        QCOMPARE(result.leftoverSize, 200);

        result = python::removal(packages, {keyOf(u"urllib3"_s)});
        QCOMPARE(names(result.breaks), (QStringList{u"requests"_s, u"system-tool"_s}));
        QCOMPARE(result.alsoBreaks, QStringList{u"httpie"_s});

        // what is removed as well does not count as broken
        result = python::removal(packages, {keyOf(u"httpie"_s), keyOf(u"requests"_s), keyOf(u"rich"_s)});
        QCOMPARE(names(result.breaks), QStringList{u"notebook"_s});
        QVERIFY(result.alsoBreaks.isEmpty());
        QCOMPARE(result.leftoverNames, QStringList{u"PySocks"_s});
    }

    void leftoversOfLeftovers() {
        Computer computer;
        computer.user({.name = "app", .needs = {"wheel", "tools"}});
        computer.user({.name = "wheel", .needs = {"deep"}, .requested = false});
        computer.user({.name = "deep", .requested = false});
        computer.user({.name = "tools", .requested = false});
        computer.user({.name = "forgotten", .needs = {"wheel"}, .requested = false});
        const auto packages = computer.scan();
        const auto app      = named(packages, u"app"_s).key;
        QCOMPARE(python::removal(packages, {app}).leftoverNames, QStringList{u"tools"_s});
        QCOMPARE(python::removal(packages, {app, named(packages, u"forgotten"_s).key}).leftoverNames, (QStringList{u"deep"_s, u"tools"_s, u"wheel"_s}));
    }

    void removingWithFallback() {
        Computer computer;
        computer.user({.name = "old-user", .needs = {"six<2"}});
        computer.user({.name = "new-user", .needs = {"six>=2"}});
        computer.user({.name = "six", .version = "2.0"});
        computer.pacman({.name = "six", .version = "1.0"});
        const auto packages = computer.scan();
        const auto six      = named(packages, u"six"_s);
        QCOMPARE(six.fallback, u"1.0"_s);
        QCOMPARE(names(python::removal(packages, {six.key}).breaks), QStringList{u"new-user"_s});
    }

    void sharedCommands() {
        // the same app from pip and from uv: both would delete the command, whoever's it is
        for (const bool pipHasIt : {true, false}) {
            Computer computer;
            computer.user({.name = "httpie", .commands = {"http"}});
            const auto tool     = computer.path("uv/httpie");
            const auto launcher = computer.path("home/bin/http");
            computer.add(u"uv/httpie"_s, {.name = "httpie", .commands = {"http"}, .installer = "uv"});
            QVERIFY(write(tool + "/uv-receipt.toml"_L1, "[tool]\nentrypoints = [{ name = \"http\", install-path = \"" + launcher.toUtf8() + "\" }]\n"));
            QVERIFY(QFile::link(computer.path("usr/bin/python3.14"), tool + "/bin/python"_L1));
            if (!pipHasIt) {
                QVERIFY(QFile::remove(launcher));
                QVERIFY(QFile::link(tool + "/bin/http"_L1, launcher));
            }
            const auto packages = computer.scan();
            const auto from     = [&packages](const QString& origin) { return *std::ranges::find(packages, origin, &PythonPackage::origin); };
            const auto owner    = from(pipHasIt ? u"pip"_s : u"uv"_s);
            const auto loser    = from(pipHasIt ? u"uv"_s : u"pip"_s);
            PythonPackage other;
            QCOMPARE(owner.commands, QStringList{u"http"_s});
            QCOMPARE(loser.lost, QStringList{u"http"_s});
            QCOMPARE(loser.status, u"wanted"_s);
            QCOMPARE(python::obstacle(owner, packages), python::Obstacle::None);
            QCOMPARE(python::obstacle(loser, packages, &other), python::Obstacle::Command);
            QCOMPARE(other.origin, owner.origin);
        }
    }

    void removalCommands() {
        Computer computer;
        computer.user({.name = "black", .commands = {"black"}});
        computer.add(u"home"_s, {.name = "black", .commands = {"black"}, .version = "0.9"}, u"3.13"_s);
        computer.add(u"home"_s, {.name = "click"}, u"3.13"_s);
        computer.add(u"usr"_s, {.name = "cowsay"});
        computer.add(u"home"_s, {.name = "-r"});
        const auto packages = computer.scan();
        const auto old      = std::ranges::find_if(packages, [](const PythonPackage& package) { return package.name == "black"_L1 && package.python == "3.13"_L1; });
        QVERIFY(old != packages.end());
        PythonPackage other;
        // pip would delete the launcher of the one that works
        QCOMPARE(python::obstacle(*old, packages, &other), python::Obstacle::Command);
        QCOMPARE(other.python, u"3.14"_s);
        const auto black = *std::ranges::find_if(packages, [](const PythonPackage& package) { return package.name == "black"_L1 && package.python == "3.14"_L1; });
        const auto click = named(packages, u"click"_s);
        QCOMPARE(python::obstacle(black, packages), python::Obstacle::None);
        QCOMPARE(python::obstacle(click, packages), python::Obstacle::None);
        QCOMPARE(python::obstacle(named(packages, u"cowsay"_s), packages), python::Obstacle::Root);
        QCOMPARE(python::obstacle(named(packages, u"-r"_s), packages), python::Obstacle::Name);

        PythonPackage uv;
        uv.origin = u"uv"_s;
        uv.key    = u"/data/uv/tools/ruff"_s;
        auto pipx   = uv;
        pipx.origin = u"pipx"_s;
        pipx.key    = u"/data/pipx/venvs/poetry"_s;
        const auto runs = python::removalRuns({black, click, uv, pipx}, u"3.14"_s);
        QCOMPARE(runs.size(), 4);
        QCOMPARE(runs.at(0), (python::Run{u"uv"_s, {u"tool"_s, u"uninstall"_s, u"ruff"_s}, {u"UV_TOOL_DIR=/data/uv/tools"_s}}));
        QCOMPARE(runs.at(1), (python::Run{u"pipx"_s, {u"uninstall"_s, u"poetry"_s}, {u"PIPX_HOME=/data/pipx"_s}}));
        QVERIFY(runs.at(2).arguments.contains(click.location));
        QCOMPARE(runs.at(2).arguments.last(), u"click"_s);
        QCOMPARE(runs.at(3).arguments, (QStringList{u"-m"_s, u"pip"_s, u"uninstall"_s, u"--yes"_s, u"--break-system-packages"_s, u"black"_s}));
    }

    /// pip deletes the commands of a package for another Python from the folder it takes for the
    /// user's, and else those in /usr/bin, which are pacman's.
    void removingForAnotherPython() {
        if (!QFileInfo(u"/usr/bin/python3"_s).isExecutable()) {
            QSKIP("Python is not installed");
        }
        Computer computer;
        computer.add(u"home"_s, {.name = "jsonschema", .commands = {"jsonschema"}}, u"3.12"_s);
        const auto package = named(computer.scan(), u"jsonschema"_s);
        const auto runs    = python::removalRuns({package}, u"3.14"_s);
        QCOMPARE(runs.size(), 1);

        // a pip that only says how it was called
        const auto pip = computer.path("fake/pip/_internal/");
        QVERIFY(write(pip + "../__init__.py"_L1, "") && write(pip + "__init__.py"_L1, "") && write(pip + "cli/__init__.py"_L1, ""));
        QVERIFY(write(pip + "cli/main.py"_L1, "import site, sys\nuser = site.getusersitepackages()\ndef main():\n    import uuid\n    print(user, sys.path[0], *sys.argv[1:], sep='\\n')\n"));
        // what is in the folder must not stand in for Python's own modules, or for pip
        QVERIFY(write(package.location + "/uuid.py"_L1, "1<<32L\n") && write(package.location + "/pip/__init__.py"_L1, "1<<32L\n"));
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(u"PYTHONPATH"_s, computer.path("fake"));
        QProcess process;
        process.setProcessEnvironment(environment);
        process.start(runs.constFirst().program, runs.constFirst().arguments);
        QVERIFY(process.waitForFinished());
        QVERIFY2(process.exitCode() == 0, process.readAllStandardError().constData());
        QCOMPARE(QString::fromUtf8(process.readAllStandardOutput()).trimmed().split(u'\n'),
            (QStringList{package.location, package.location, u"uninstall"_s, u"--yes"_s, u"--break-system-packages"_s, u"jsonschema"_s}));
    }

    void outdated() {
        QCOMPARE(python::parsePip("[{\"name\": \"Foo_Bar\", \"version\": \"1\", \"latest_version\": \"2\"}]").value(u"foo-bar"_s), u"2"_s);
        const auto pipx = python::parsePipx("{\"data\": {\"packages\": [{\"environment\": \"poetry\", \"injected\": false, \"latest_version\": \"2.5\"}, {\"environment\": \"poetry\", \"injected\": true, \"latest_version\": \"9\"}]}}");
        QCOMPARE(pipx, (QHash<QString, QString>{{u"poetry"_s, u"2.5"_s}}));
        const auto uv = python::parseUv("httpie v3.2.2 [required: ==3.2.2] [latest: 3.2.4]\n- http\nruff v0.9.0 [latest: 0.17.8]\n- ruff\nblack v26.1\n");
        QCOMPARE(uv, (QHash<QString, QString>{{u"httpie"_s, u"3.2.4"_s}, {u"ruff"_s, u"0.17.8"_s}}));
        QVERIFY(python::parsePip("no json").isEmpty());
    }

    void updating() {
        Computer computer;
        computer.user({.name = "click", .version = "8.1"});
        computer.user({.name = "black", .needs = {"click<8.2,>=8"}, .commands = {"black"}});
        computer.user({.name = "tool", .directUrl = "{\"url\": \"https://example.org/tool\", \"vcs_info\": {\"vcs\": \"git\", \"commit_id\": \"aaa\", \"requested_revision\": \"main\"}}"});
        computer.user({.name = "secret", .directUrl = "{\"url\": \"ssh://git@example.org/secret\", \"vcs_info\": {\"vcs\": \"git\", \"commit_id\": \"aaa\"}}"});
        computer.user({.name = "dependency", .requested = false});
        const auto packages = computer.scan();
        const auto keyOf    = [&packages](const QString& name) { return named(packages, name).key; };
        const auto tool     = named(packages, u"tool"_s);
        QCOMPARE(tool.revisionAddress, u"https://example.org/tool@main"_s);
        QVERIFY(python::isUpdatable(tool, u"3.14"_s));
        QVERIFY(!python::isUpdatable(named(packages, u"secret"_s), u"3.14"_s));
        QVERIFY(!python::isUpdatable(named(packages, u"dependency"_s), u"3.14"_s));
        QVERIFY(!python::isUpdatable(named(packages, u"click"_s), u"3.15"_s));

        const python::Latest latest{{keyOf(u"click"_s), u"8.3"_s}, {keyOf(u"black"_s), u"1.0"_s}, {tool.key, u"bbb"_s}};
        const auto updates = python::updates(packages, latest);
        QCOMPARE(updates.size(), 2);  // black has that version
        QCOMPARE(updates.at(0).name, u"click"_s);
        QCOMPARE(updates.at(0).refusedBy.name, u"black"_s);
        QVERIFY(!updates.at(0).safe);
        QCOMPARE(updates.at(1).name, u"tool"_s);
        QVERIFY(updates.at(1).latest.isEmpty());

        QCOMPARE(python::constraints(packages, {}, u"3.14"_s), QByteArray("click<8.2,>=8\n"));
        QCOMPARE(python::constraints(packages, {keyOf(u"black"_s)}, u"3.14"_s), QByteArray());

        const auto runs = python::updateRuns({named(packages, u"click"_s), tool}, latest, u"/c"_s);
        QCOMPARE(runs.size(), 3);
        QCOMPARE(runs.at(0).arguments.last(2), (QStringList{u"--upgrade"_s, u"click==8.3"_s}));
        QVERIFY(runs.at(0).arguments.contains(u"/c"_s));
        QCOMPARE(runs.at(2).arguments.last(3), (QStringList{u"--force-reinstall"_s, u"--no-deps"_s, u"tool @ git+https://example.org/tool@main"_s}));
    }

    void uvRequests() {
        const auto read = [](const QByteArray& receipt) {
            Computer computer;
            computer.add(u"uv/httpie"_s, {.name = "httpie", .installer = "uv"});
            write(computer.path("uv/httpie/uv-receipt.toml"), receipt);
            return computer.scan().value(0);
        };
        auto app = read("[tool]\nrequirements = [\n    { name = \"httpie\", extras = [\"socks\", \"b\"], specifier = \"==3.2.2\" },\n"
                        "    { name = \"rich\", specifier = \"<14\" },\n    { name = \"six\", git = \"https://example.org/six?rev=1.16.0\" },\n]\npython = \"3.13\"\nentrypoints = [\n    { name = \"http\", install-path = \"/x\", from = \"httpie\" },\n]\n");
        QCOMPARE(app.request, u"httpie[socks,b]"_s);
        QCOMPARE(app.pin, u"==3.2.2"_s);
        QCOMPARE(app.with, (QStringList{u"rich<14"_s, u"six @ git+https://example.org/six@1.16.0"_s}));
        QCOMPARE(app.wantedPython, u"3.13"_s);
        const auto run = python::updateRuns({app}, {}, {}).value(0);
        QCOMPARE(run.arguments, (QStringList{u"tool"_s, u"install"_s, u"httpie[socks,b]@latest"_s, u"--with"_s, u"rich<14"_s, u"--with"_s, u"six @ git+https://example.org/six@1.16.0"_s, u"--python"_s, u"3.13"_s}));

        app = read("[tool]\nrequirements = [{ name = \"httpie\" }]\nentrypoints = []\n");
        QCOMPARE(app.request, u"httpie"_s);
        QCOMPARE(python::updateRuns({app}, {}, {}).value(0).arguments, (QStringList{u"tool"_s, u"upgrade"_s, u"httpie"_s}));
        // things that can't be asked for again
        QVERIFY(read("[tool]\nrequirements = [{ name = \"httpie\", directory = \"/x\" }]\n").request.isEmpty());
        QVERIFY(read("[tool]\nrequirements = [{ name = \"httpie\" }]\nconstraints = [{ name = \"six\", specifier = \"<2\" }]\n").request.isEmpty());
    }

    void insideEnvironments() {
        Computer computer;
        const auto add = [&computer](const Computer::Package& package) { computer.add(u"uv/httpie"_s, package); };
        add({.name = "httpie", .needs = {"requests[socks]>=2", "gone>1"}, .requested = false, .commands = {"http"}});
        add({.name = "requests", .needs = {"pysocks; extra == 'socks'"}, .requested = false, .version = "2.3"});
        add({.name = "PySocks", .requested = false});
        add({.name = "Rich", .needs = {"requests>=3"}, .requested = false});
        add({.name = "cowsay", .requested = false});
        add({.name = "stray", .needs = {"cowsay", "nothing"}});
        QVERIFY(QFile::link(computer.path("usr/bin/python3.14"), computer.path("uv/httpie/bin/python")));
        const auto receipt = [&computer](const QByteArray& rest) {
            write(computer.path("uv/httpie/uv-receipt.toml"), "[tool]\nrequirements = [{ name = \"httpie\", specifier = \"==1.0\" }, { name = \"rich\", specifier = \"<14\" }, { name = \"cowsay\" }]\n" + rest);
            return computer.scan().value(0);
        };
        const auto app = receipt("entrypoints = [\n    { name = \"cowsay\", install-path = \"/x/cowsay\", from = \"cowsay\" },\n    { name = \"http\", install-path = \"/x/http\", from = \"httpie\" },\n]\n");
        QStringList roles;
        for (const auto& part : app.inside) {
            roles << part.name + u' ' + part.role;
        }
        QCOMPARE(roles, (QStringList{u"cowsay added"_s, u"httpie app"_s, u"PySocks needed"_s, u"requests needed"_s, u"Rich added"_s, u"stray stray"_s}));
        QCOMPARE(app.inside.at(3).neededBy.size(), 2);
        // what the stray one lacks does not matter
        auto missing = names(app.needs);
        missing.sort();
        QCOMPARE(missing, (QStringList{u"gone"_s, u"requests"_s}));
        QCOMPARE(python::fixedReason(app), python::Fixed::No);

        // everything else that was asked for is asked for again
        python::Changes changes;
        changes.environments = {{.app = app, .add = {u"black[d]"_s}, .remove = {u"rich"_s}}};
        const auto runs      = python::changeRuns(changes, u"3.14"_s, u"/tmp/s"_s, u"/tmp/c"_s);
        QCOMPARE(runs.size(), 1);
        QCOMPARE(runs.at(0).arguments, (QStringList{u"tool"_s, u"install"_s, u"httpie==1.0"_s, u"--with-executables-from"_s, u"cowsay"_s, u"--with"_s, u"black[d]"_s}));
        QCOMPARE(runs.at(0).environment, QStringList{"UV_TOOL_DIR="_L1 + computer.path("uv")});

        QCOMPARE(python::fixedReason(receipt("[tool.options]\nprerelease = \"allow\"\n")), python::Fixed::Request);
        const auto odd = receipt("constraints = [{ name = \"six\", specifier = \"<2\" }]\n");
        QCOMPARE(python::fixedReason(odd), python::Fixed::Request);
        QCOMPARE(odd.inside.at(0).role, u"added"_s);
        QVERIFY(QFile::remove(computer.path("uv/httpie/bin/python")));
        QCOMPARE(python::fixedReason(receipt({})), python::Fixed::Broken);
    }

    void declared() {
        const auto found = python::declaredIn("[project]\nname = \"x\"\ndependencies = [\n    \"Rich[jupyter]<14\", # \"six\"\n    'toolz',\n]\nkeywords = [\"cowsay\"]\n"
                                              "[project.optional-dependencies]\nfast = [\"numpy>=2; python_version >= '3'\"]\n"
                                              "[tool.uv]\ndev-dependencies = [\"mypy\"]\nindex = [{ url = \"https://x\" }]\n"
                                              "[dependency-groups]\ntest = [{ include-group = \"lint\" }, \"pytest\"]\n[tool.other]\ndependencies = [\"no\"]\n");
        QStringList lines;
        for (const auto& entry : found) {
            lines << QStringList{entry.id, entry.specifier, entry.where.join(u' ')}.join(u'|');
        }
        QCOMPARE(lines, (QStringList{u"rich|<14|"_s, u"toolz||"_s, u"numpy|>=2|--optional fast"_s, u"mypy||--dev"_s, u"pytest||--group test"_s}));
        QVERIFY(python::declaredIn("[project]\ndependencies = [\n    \"broken").isEmpty());
    }

    void findingProjects() {
        Computer computer;
        for (const auto* folder : {"home/code/app/.venv", "home/code/app/node_modules/x/venv", "home/.virtualenvs/old", "home/tools/ruff", "home/mess", "home/mess/bin/no", "home/mess/other/venv"}) {
            QVERIFY(write(computer.path(folder) + "/pyvenv.cfg"_L1, "home = /usr/bin\n"));
        }
        QVERIFY(QFile::link(computer.path("home/code"), computer.path("home/link")));
        const auto find = [&computer](bool everywhere) {
            auto found = python::findEnvironments({computer.path("home")}, everywhere, {QFileInfo(computer.path("home/tools")).canonicalFilePath()}, [] { return false; });
            for (auto& path : found) {
                path = path.section(u"/home/"_s, -1);
            }
            return found;
        };
        QCOMPARE(find(false), (QStringList{u"code/app/.venv"_s, u"mess"_s, u"mess/other/venv"_s}));
        QCOMPARE(find(true), (QStringList{u".virtualenvs/old"_s, u"code/app/.venv"_s, u"mess"_s, u"mess/other/venv"_s}));
        QVERIFY(python::findEnvironments({computer.path("home")}, true, {}, [] { return true; }).isEmpty());
    }

    void projectEnvironments() {
        Computer computer;
        const auto folder = computer.path("app/.venv");
        const auto add    = [&computer](const Computer::Package& package) { computer.add(u"app/.venv"_s, package); };
        add({.name = "app", .needs = {"rich<14"}, .directUrl = "{\"url\": \"file://" + computer.path("app").toUtf8() + "\", \"dir_info\": {\"editable\": true}}"});
        add({.name = "rich", .needs = {"pygments>=2"}, .version = "13.0"});
        add({.name = "pygments", .requested = false, .version = "2.1"});
        add({.name = "pytest"});
        add({.name = "byhand"});
        add({.name = "pip", .commands = {"pip"}});
        QVERIFY(QFile::link(computer.path("usr/bin/python3.14"), folder + "/bin/python"_L1));
        QVERIFY(write(folder + "/pyvenv.cfg"_L1, "home = /usr/bin\n"));
        const auto roles = [](const PythonEnvironment& environment) {
            QStringList all;
            for (const auto& part : environment.inside) {
                all << part.name + u' ' + part.role;
            }
            return all;
        };
        auto plain = python::readEnvironment(folder, true);
        QCOMPARE(plain.name, u"app"_s);
        QCOMPARE(plain.manager, u"pip"_s);
        QVERIFY(plain.working && plain.foreign.isEmpty() && plain.size > 0 && plain.used > 0);
        QCOMPARE(plain.count, 6);
        QCOMPARE(roles(plain), (QStringList{u"app app"_s, u"byhand added"_s, u"pip app"_s, u"pygments needed"_s, u"pytest added"_s, u"rich added"_s}));
        QVERIFY(python::readEnvironment(folder, false).inside.isEmpty());
        QCOMPARE(python::environmentConstraints(plain, {}), "pygments>=2\nrich<14\n");
        QCOMPARE(python::environmentConstraints(plain, {u"rich"_s}), "rich<14\n");
        const auto python = folder + "/bin/python"_L1;
        auto runs         = python::projectRuns({.environment = plain, .add = {u"black[d]"_s}, .remove = {u"byhand"_s}, .update = {{u"rich"_s, u"13.9"_s}}, .constraintsFile = u"/c"_s});
        QCOMPARE(runs.size(), 2);
        QCOMPARE(runs.at(0).arguments, (QStringList{u"pip"_s, u"uninstall"_s, u"--python"_s, python, u"byhand"_s}));
        QCOMPARE(runs.at(1).arguments, (QStringList{u"pip"_s, u"install"_s, u"--python"_s, python, u"--constraint"_s, u"/c"_s, u"black[d]"_s, u"rich==13.9"_s}));

        // a project of uv has its own list, which is what counts
        QVERIFY(write(computer.path("app/uv.lock"), "") && write(computer.path("app/pyproject.toml"), "[project]\ndependencies = [\"rich<14\"]\n[dependency-groups]\ndev = [\"pytest\"]\n"));
        const auto uv = python::readEnvironment(folder, true);
        QCOMPARE(uv.manager, u"uv"_s);
        QCOMPARE(roles(uv), (QStringList{u"app app"_s, u"byhand stray"_s, u"pip app"_s, u"pygments needed"_s, u"pytest added"_s, u"rich added"_s}));
        runs = python::projectRuns({.environment = uv, .add = {u"six"_s}, .remove = {u"rich"_s, u"pytest"_s}, .update = {{u"pygments"_s, u"3"_s}}, .constraintsFile = {}});
        const auto project = computer.path("app");
        QCOMPARE(runs.size(), 4);
        QCOMPARE(runs.at(0).arguments, (QStringList{u"remove"_s, u"--project"_s, project, u"rich"_s}));
        QCOMPARE(runs.at(1).arguments, (QStringList{u"remove"_s, u"--project"_s, project, u"--group"_s, u"dev"_s, u"pytest"_s}));
        QCOMPARE(runs.at(2).arguments, (QStringList{u"add"_s, u"--project"_s, project, u"six"_s}));
        QCOMPARE(runs.at(3).arguments, (QStringList{u"sync"_s, u"--project"_s, project, u"--inexact"_s, u"--upgrade-package"_s, u"pygments"_s}));

        // code in the same folder must not be deleted with it
        QVERIFY(write(folder + "/main.py"_L1, "") && write(folder + "/.git/config"_L1, ""));
        QCOMPARE(python::readEnvironment(folder, false).foreign, (QStringList{u".git"_s, u"main.py"_s}));
        QVERIFY(python::readEnvironment(computer.path("app"), false).gone);
    }

    void skippedUpdates() {
        Computer computer;
        const auto folder = computer.path("app/.venv");
        const auto add    = [&computer](const Computer::Package& package) { computer.add(u"app/.venv"_s, package); };
        // as PyTorch's own builds are: each brings the exact versions of its companions
        add({.name = "torch", .needs = {"toolkit==13.4"}, .version = "2.15.0+cu134"});
        add({.name = "toolkit", .needs = {"solver==12.3.*"}, .requested = false, .version = "13.4"});
        add({.name = "solver", .requested = false, .version = "12.3.2"});
        add({.name = "flash", .needs = {"torch"}, .version = "1"});
        add({.name = "vision", .needs = {"torch", "regex<3"}, .version = "1"});
        add({.name = "regex", .version = "1"});
        add({.name = "six", .version = "1"});
        QVERIFY(QDir().mkpath(folder + "/bin"_L1));
        QVERIFY(QFile::link(computer.path("usr/bin/python3.14"), folder + "/bin/python"_L1));
        QVERIFY(write(folder + "/pyvenv.cfg"_L1, "home = /usr/bin\n"));
        const auto environment = python::readEnvironment(folder, true);
        const auto limits      = [&environment](const QStringList& changing) { return QString::fromUtf8(python::environmentConstraints(environment, changing)).simplified(); };
        // uv would swap the special build when it is not told to keep it
        QCOMPARE(limits({u"six"_s}), "regex<3 solver==12.3.* toolkit==13.4 torch==2.15.0+cu134"_L1);
        // what the toolkit that goes with torch asks for is no limit for the next one
        QCOMPARE(limits({u"torch"_s}), "regex<3"_L1);
        QCOMPARE(python::standing(environment, u"torch"_s, u"2.16"_s).state, u"against"_s);
        QCOMPARE(python::standing(environment, u"torch"_s, u"2.16+cu134"_s).state, QString());
        QCOMPARE(python::standing(environment, u"six"_s, u"2"_s).state, QString());

        // a uv that answers like the real one: these don't go together, and these can't be built
        const auto run = [&](const QHash<QString, QString>& update, const QList<QStringList>& conflicts, const QString& unbuilt = {}, const QStringList& added = {}) {
            python::Install install({.environment = environment, .add = added, .remove = {}, .update = update, .constraintsFile = computer.path("limits.txt")});
            QStringList said;
            bool more = install.begin();
            int runs  = 0;
            for (; more && runs < 50; ++runs) {
                const auto arguments = install.arguments();
                const bool conflict  = std::ranges::any_of(conflicts, [&arguments](const QStringList& parts) {
                    return std::ranges::all_of(parts, [&arguments](const QString& part) { return arguments.contains(part); });
                });
                const bool fails = !conflict && !install.looking() && !unbuilt.isEmpty() && arguments.contains(unbuilt.section(u'|', 0, 0));
                more = install.next(!conflict && !fails, conflict ? u"  × No solution found when\n    resolving dependencies:"_s : fails ? unbuilt.section(u'|', 1) : u"Resolved"_s);
            }
            for (const auto& entry : install.skipped()) {
                said << entry.id + u": "_s + entry.reason;
            }
            said << (install.succeeded() ? install.arguments().mid(6).join(u' ') : u"failed"_s);
            return said.join(u'\n');
        };
        const QHash<QString, QString> four{{u"flash"_s, u"2"_s}, {u"regex"_s, u"2"_s}, {u"six"_s, u"2"_s}, {u"torch"_s, u"2.16"_s}};
        QCOMPARE(run(four, {}), u"flash==2 regex==2 six==2 torch==2.16"_s);
        for (const auto& bad : {u"flash==2"_s, u"regex==2"_s, u"six==2"_s, u"torch==2.16"_s}) {
            auto rest = QStringList{u"flash==2"_s, u"regex==2"_s, u"six==2"_s, u"torch==2.16"_s};
            rest.removeOne(bad);
            QCOMPARE(run(four, {{bad}}), bad.section(u'=', 0, 0) + u": it does not go together with what is in there.\n"_s + rest.join(u' '));
        }
        QCOMPARE(run(four, {{u"flash==2"_s, u"six==2"_s}}), u"six: it does not go together with flash 2.\nflash==2 regex==2 torch==2.16"_s);
        QCOMPARE(run({{u"six"_s, u"2"_s}}, {{u"six==2"_s}}), u"six: it does not go together with what is in there.\nfailed"_s);
        QCOMPARE(run({{u"six"_s, u"2"_s}}, {{u"new"_s}}, {}, {u"new"_s}), u"new: it does not go together with what is in there.\nsix==2"_s);
        // a limit of something that stays needs no search
        QCOMPARE(run({{u"regex"_s, u"3"_s}, {u"six"_s, u"2"_s}}, {}), u"regex: vision, which stays as it is, needs <3.\nsix==2"_s);
        QCOMPARE(run({{u"regex"_s, u"3"_s}, {u"vision"_s, u"2"_s}}, {}), u"regex==3 vision==2"_s);
        // and one that only becomes one because another is skipped
        QCOMPARE(run({{u"regex"_s, u"3"_s}, {u"vision"_s, u"2"_s}}, {{u"vision==2"_s}}), u"vision: it does not go together with what is in there.\nregex: vision, which stays as it is, needs <3.\nfailed"_s);
        // both conflict and build, with what uv 0.11 and 0.12 print
        QCOMPARE(run(four, {{u"torch==2.16"_s}}, u"flash==2|   Building flash==2\n  × Failed to build `flash==2`\n  ModuleNotFoundError: No module named 'torch'\n\nhint: This error likely indicates that `flash@2` depends on `torch`"_s),
            u"torch: it does not go together with what is in there.\nflash: there is no ready-made version for this computer, and building it failed because it did not find torch.\nregex==2 six==2"_s);
        QCOMPARE(run(four, {}, u"flash==2|error: Failed to build `bad-c==1.0`\n  cause: The build backend returned an error\n\nhint: `bad-c` (v1.0) was included because `flash` (v2) depends on `mid`\n  (v1) which depends on `bad-c`\nhint: `six` is fine"_s),
            u"flash: it needs bad-c, which can't be built on this computer.\nregex==2 six==2 torch==2.16"_s);
        // no network, so nothing is to blame
        QCOMPARE(run(four, {}, u"six==2|error: Failed to fetch: `https://pypi.org/simple/six/`"_s), u"failed"_s);
    }

    void requirementsFiles() {
        Computer computer;
        const auto read = [&computer](const QByteArray& text) {
            QStringList lines;
            if (write(computer.path("p/requirements.txt"), text)) {
                for (const auto& entry : python::requirementsIn(computer.path("p"), {u"requirements.txt"_s}, u"3.14"_s)) {
                    lines << entry.name + entry.wanted + u'|' + entry.file + (entry.limitOnly ? "|limit"_L1 : ""_L1);
                }
            }
            return lines;
        };
        QCOMPARE(read("# Rich==1\nRich[jupyter] >= 13, < 14  # not 15\r\nsix\n\nflask==3.0 \\\n    --hash=sha256:abc \\\n    --hash=sha256:def\n"
                      "old==1; python_version < '3.9'\nnew==2; python_version >= '3.9'\n--index-url https://x/simple\n-e .\n"
                      "https://x/y.zip\ngit+https://x/y#egg=z\nlocal @ file:///x\n./here\nthing-1.0-py3-none-any.whl\n"),
            (QStringList{u"Rich>=13,<14|requirements.txt"_s, u"six|requirements.txt"_s, u"flask==3.0|requirements.txt"_s, u"new==2|requirements.txt"_s, u"local|requirements.txt"_s}));
        // other files, also when they name each other
        QVERIFY(write(computer.path("p/requirements/base.txt"), "a==1\n-r ../requirements.txt\n-c limits.txt\n") && write(computer.path("p/requirements/limits.txt"), "b<2\n"));
        QCOMPARE(read("-r requirements/base.txt\n--constraint=missing.txt\nc\n"), (QStringList{u"c|requirements.txt"_s, u"a==1|requirements/base.txt"_s, u"b<2|requirements/limits.txt|limit"_s}));
        QCOMPARE(read("-rrequirements/limits.txt"), (QStringList{u"b<2|requirements/limits.txt"_s}));
        // as PowerShell writes it
        QCOMPARE(read(QByteArray("\xff\xfe" "s\0i\0x\0=\0=\0" "1\0\r\0\n\0", 18)), (QStringList{u"six==1|requirements.txt"_s}));
        QVERIFY(read({}).isEmpty());
    }

    void againstRequirements() {
        Computer computer;
        const auto folder = computer.path("app/.venv");
        const auto add    = [&computer](const Computer::Package& package) { computer.add(u"app/.venv"_s, package); };
        add({.name = "rich", .commands = {"rich"}, .version = "13.0"});
        add({.name = "flask", .version = "3.1"});
        add({.name = "six", .version = "1.17"});
        QVERIFY(QFile::link(computer.path("usr/bin/python3.14"), folder + "/bin/python"_L1));
        QVERIFY(write(folder + "/pyvenv.cfg"_L1, "home = /usr/bin\n"));
        QVERIFY(write(computer.path("app/requirements.txt"), "rich<14\nflask==3.0\nsix\nnumpy==2\n-c limits.txt\n") && write(computer.path("app/limits.txt"), "toolz<1\n"));
        QVERIFY(write(computer.path("app/requirements-old.txt"), "numpy==1\nrich!=13.5\n"));
        const auto environment = python::readEnvironment(folder, true);
        QStringList misfits;
        for (const auto& entry : environment.listed) {
            if (!entry.fits) {
                misfits << entry.id + u' ' + entry.version + entry.wanted + u' ' + entry.file;
            }
        }
        misfits.sort();
        QCOMPARE(misfits, (QStringList{u"flask 3.1==3.0 requirements.txt"_s, u"numpy ==1 requirements-old.txt"_s, u"numpy ==2 requirements.txt"_s}));
        QCOMPARE(python::askedInsteadOf(environment, u"rich"_s, u"15.0"_s), u"requirements.txt asks for <14"_s);
        QVERIFY(python::askedInsteadOf(environment, u"rich"_s, u"13.9"_s).isEmpty());
        QVERIFY(python::askedInsteadOf(environment, u"six"_s, u"2"_s).isEmpty());
        const auto standing = [&environment](const QString& id, const QString& newest) {
            const auto found = python::standing(environment, id, newest);
            return found.state + u'|' + found.text;
        };
        QCOMPARE(standing(u"rich"_s, u"13.9"_s), u"fits|fits requirements.txt (<14), requirements-old.txt (!=13.5)"_s);
        QCOMPARE(standing(u"rich"_s, u"15.0"_s), u"against|requirements.txt asks for <14"_s);
        QCOMPARE(standing(u"rich"_s, {}), u"|"_s);
        QCOMPARE(standing(u"six"_s, u"2"_s), u"fits|fits requirements.txt"_s);
        QCOMPARE(standing(u"flask"_s, u"3.2"_s), u"above|too new for requirements.txt (==3.0)"_s);
        QCOMPARE(standing(u"flask"_s, {}), u"above|too new for requirements.txt (==3.0)"_s);
        QCOMPARE(standing(u"numpy"_s, u"3"_s), u"|"_s);
        QCOMPARE(standing(u"unlisted"_s, u"3"_s), u"|"_s);
        // what does not fit already is left alone, and what is chosen may go against the file
        const auto lines = [&environment](const QStringList& changing) {
            auto all = QString::fromUtf8(python::environmentConstraints(environment, changing)).split(u'\n', Qt::SkipEmptyParts);
            all.sort();
            return all.join(u' ');
        };
        QCOMPARE(lines({}), "numpy==2 rich!=13.5 rich<14 toolz<1"_L1);
        QCOMPARE(lines({u"rich"_s}), "numpy==2 toolz<1"_L1);
        QVERIFY(python::readEnvironment(folder, false).listed.isEmpty());
    }

    void rememberedEnvironments() {
        Computer computer;
        const auto folder = computer.path("old/mess");
        computer.add(u"old/mess"_s, {.name = "rich"});
        QVERIFY(QDir().mkpath(folder + "/bin"_L1));
        QVERIFY(QFile::link(computer.path("usr/bin/python3.14"), folder + "/bin/python"_L1));
        QVERIFY(write(folder + "/pyvenv.cfg"_L1, "home = /usr/bin\n"));
        PythonEnvironments environments;
        environments.setFound({folder, computer.path("deleted")});
        environments.refresh({});
        QTRY_VERIFY(!environments.loading());
        QCOMPARE(environments.list().size(), 1);
        QCOMPARE(environments.environment(folder).count, 1);

        // every time one is opened it is read again
        environments.open(folder);
        QTRY_VERIFY(!environments.loading());
        computer.add(u"old/mess"_s, {.name = "six"});
        environments.open(folder);
        QTRY_VERIFY(!environments.loading());
        QCOMPARE(environments.environment(folder).inside.size(), 2);

        // turning the source off and on keeps them
        environments.clear();
        environments.refresh({});
        QTRY_VERIFY(!environments.loading());
        QCOMPARE(environments.list().size(), 1);

        // after a restart the details are there at once, and only an opened one is read again
        PythonEnvironments restarted;
        restarted.setFound({folder});
        restarted.setFound({folder});
        restarted.setSaved(environments.saved());
        QCOMPARE(restarted.environment(folder).count, 2);
        QVERIFY(restarted.environment(folder).size > 0 && restarted.environment(folder).inside.isEmpty());
        computer.add(u"old/mess"_s, {.name = "toml"});
        restarted.refresh({});
        QTRY_VERIFY(!restarted.loading());
        QCOMPARE(restarted.environment(folder).count, 2);
        restarted.open(folder);
        QTRY_VERIFY(!restarted.loading());
        QCOMPARE(restarted.environment(folder).count, 3);

        QVERIFY(QDir(folder).removeRecursively());
        environments.open(folder);
        QTRY_VERIFY(!environments.loading());
        QVERIFY(environments.list().isEmpty());
    }

    void insidePipx() {
        Computer computer;
        computer.add(u"pipx/black-old"_s, {.name = "black", .needs = {"click"}, .commands = {"black"}});
        computer.add(u"pipx/black-old"_s, {.name = "click", .requested = false});
        computer.add(u"pipx/black-old"_s, {.name = "six"});
        QVERIFY(QFile::link(computer.path("usr/bin/python3.14"), computer.path("pipx/black-old/bin/python")));
        QVERIFY(write(computer.path("pipx/black-old/pipx_metadata.json"),
            "{\"main_package\": {\"package\": \"black\", \"apps\": [\"black\"]}, \"injected_packages\": {\"six\": {\"package\": \"six\", \"package_or_url\": \"six<2\", \"apps\": []}}}"));
        const auto app = computer.scan().value(0);
        QCOMPARE(app.inside.size(), 3);
        QCOMPARE(app.inside.at(2).role, u"added"_s);
        QCOMPARE(app.with, QStringList{u"six<2"_s});
        QCOMPARE(python::fixedReason(app), python::Fixed::No);
        python::Changes changes;
        changes.environments = {{.app = app, .add = {u"rich"_s, u"toolz"_s}, .remove = {u"six"_s}}};
        const auto runs      = python::changeRuns(changes, u"3.14"_s, u"/tmp/s"_s, u"/tmp/c"_s);
        QCOMPARE(runs.size(), 2);
        QCOMPARE(runs.at(0).arguments, (QStringList{u"uninject"_s, u"black-old"_s, u"six"_s}));
        QCOMPARE(runs.at(1).arguments, (QStringList{u"inject"_s, u"black-old"_s, u"rich"_s, u"toolz"_s}));

        Computer other;
        other.user({.name = "black", .commands = {"black"}});
        QCOMPARE(python::fixedReason(other.scan().value(0)), python::Fixed::Broken);
        QCOMPARE(python::fixedReason({}), python::Fixed::Broken);
    }

    void moving() {
        Computer computer;
        computer.user({.name = "black", .needs = {"aiohttp; extra == 'd'", "colorama; extra == 'win' and sys_platform == 'win32'"}, .commands = {"black"}});
        computer.user({.name = "aiohttp", .requested = false});
        computer.user({.name = "library"});
        computer.add(u"home"_s, {.name = "old-app", .commands = {"old"}}, u"3.13"_s);
        computer.add(u"home"_s, {.name = "old-library"}, u"3.13"_s);
        computer.add(u"home"_s, {.name = "old-dependency", .requested = false}, u"3.13"_s);
        computer.add(u"home"_s, {.name = "library"}, u"3.13"_s);
        const auto packages = computer.scan();
        const auto black    = named(packages, u"black"_s);
        QVERIFY(python::canMove(black, packages));
        QVERIFY(!python::canMove(named(packages, u"library"_s), packages));
        QVERIFY(!python::canMove(named(packages, u"old-app"_s), packages));
        QVERIFY(python::canRepair(named(packages, u"old-app"_s), packages));
        QVERIFY(python::canRepair(named(packages, u"old-library"_s), packages));
        QVERIFY(!python::canRepair(named(packages, u"old-dependency"_s), packages));
        QVERIFY(!python::canRepair(black, packages));
        for (const auto& package : packages) {
            if (package.name == "library"_L1) {
                QVERIFY(!python::canRepair(package, packages));  // there is one that works
            }
        }

        python::Changes changes;
        changes.move    = {black};
        changes.repair  = {named(packages, u"old-app"_s), named(packages, u"old-library"_s)};
        changes.install = {u"ruff"_s};
        const auto runs = python::changeRuns(changes, u"3.14"_s, u"/scratch"_s, u"/c"_s);
        QStringList text;
        for (const auto& run : runs) {
            text << (run.trial ? u"try "_s : QString()) + run.program.section(u'/', -1) + u' ' + run.arguments.last();
        }
        // everything is tried before anything is removed
        QCOMPARE(text, (QStringList{u"try uv black[d]"_s, u"try uv old-app"_s, u"python3 old-library"_s, u"python3 old-library"_s, u"python3 black"_s, u"uv black[d]"_s, u"uv old-app"_s, u"uv ruff"_s}));
        QVERIFY(runs.at(0).environment.contains(u"UV_TOOL_DIR=/scratch/tools"_s));
        QVERIFY(runs.at(5).environment.isEmpty());
    }

    void imports_data() {
        QTest::addColumn<QByteArray>("source");
        QTest::addColumn<QStringList>("imports");
        const auto row = [](const char* name, const char* source, const QStringList& imports) { QTest::newRow(name) << QByteArray(source) << imports; };
        row("plain", "import os, numpy as np\nimport a.b.c\n", {u"os"_s, u"numpy"_s, u"a.b.c"_s});
        row("from", "from a.b import c as d, e\nfrom f import *\nfrom g import(h)", {u"a.b.c"_s, u"a.b.e"_s, u"f"_s, u"g.h"_s});
        row("relative", "from . import a\nfrom .b import c\nfrom ..d import e\n", {});
        row("several lines", "from a import (\n    b,  # import x\n    c,\n)\nimport d, \\\n    e\n", {u"a.b"_s, u"a.c"_s, u"d"_s, u"e"_s});
        row("below others", "try:\n    import a\nexcept ImportError: import b\nif x: y = 1; import c\r\n", {u"a"_s, u"b"_s, u"c"_s});
        row("lazy", "lazy import a\nlazy from b import c\n", {u"a"_s, u"b.c"_s});
        row("strings", "\"\"\"\nimport a\n\"\"\"\nx = 'import b'\ny = '\\'; import c'\nz = '''it's\nimport d'''\nimport e\n", {u"e"_s});
        row("comment", "# import a\nb = 1  # it's fine\nimport c\n", {u"c"_s});
        row("other words", "important = 1\nfoo.import_module(a)\nyield from a\nimport 5\n", {});
        row("open string", "x = 'abc\nimport a\n", {u"a"_s});
    }
    void imports() {
        QFETCH(QByteArray, source);
        QFETCH(QStringList, imports);
        QCOMPARE(python::importsIn(source), imports);
    }

    void notebooks() {
        QCOMPARE(python::importsInNotebook("{\"cells\": [{\"cell_type\": \"markdown\", \"source\": [\"import a\"]}, "
                                           "{\"cell_type\": \"code\", \"source\": [\"%matplotlib inline\\n\", \"!echo (\\n\", \"import b\\n\", \"import c\"]}, "
                                           "{\"cell_type\": \"code\", \"source\": \"from d import e\"}]}"),
            (QStringList{u"b"_s, u"c"_s, u"d.e"_s}));
        QVERIFY(python::importsInNotebook("damaged").isEmpty());
    }

    void codeFolders() {
        Computer computer;
        computer.code("a.py", "import x");
        computer.code("tool", "#!/usr/bin/env python3\nimport x\n");
        computer.code("README", "import x");
        computer.code("b/c/d.pyw", "import x");
        computer.code("b/.hidden/e.py", "import x");
        computer.code("b/node_modules/e.py", "import x");
        computer.code("project/.venv/pyvenv.cfg", "");
        computer.code("project/.venv/lib/e.py", "import x");
        computer.code("project/src/f.py", "import x");
        computer.code("inline.py", "# /// script\n# dependencies = [\"x\"]\n# ///\nimport x\n");
        QVERIFY(QFile::link(computer.path("code"), computer.path("code/b/loop")));
        const auto code = computer.readCode();
        QStringList found;
        for (const auto& [path, file] : code.files.asKeyValueRange()) {
            if (file.python) {
                found << path.section("/code/"_L1, 1) + (code.isApart(path) ? "*"_L1 : ""_L1);
            }
        }
        found.sort();
        QCOMPARE(found, (QStringList{u"a.py"_s, u"b/c/d.pyw"_s, u"inline.py*"_s, u"project/src/f.py*"_s, u"tool"_s}));
        QVERIFY(code.complete);

        computer.code("a.py", "import changed");
        const auto again = computer.readCode(code);
        QCOMPARE(again.files.value(computer.path("code/a.py")).imports, QStringList{u"changed"_s});
        QCOMPARE(again.files.size(), code.files.size());
        QVERIFY(python::readCode({computer.path("code"), computer.path("code/b"), computer.path("missing")}, {}, [] { return false; }).files.size() == code.files.size());
    }

    void usedByCode() {
        Computer computer;
        computer.user({.name = "unclear"});
        computer.user({.name = "leftover", .needs = {"below"}, .requested = false});
        computer.user({.name = "below", .requested = false});
        computer.user({.name = "unused", .requested = false});
        computer.user({.name = "Pillow", .files = {"PIL/__init__.py", "PIL/Image.py", "PIL/_imaging.cpython-314-x86_64-linux-gnu.so", "tests/__init__.py"}});
        computer.user({.name = "google-one", .files = {"google/one/__init__.py", "google/one/a.py"}});
        computer.user({.name = "google-two", .files = {"google/two/b.py"}});
        computer.user({.name = "single", .files = {"single_file.py"}});
        computer.user({.name = "typing"});
        computer.user({.name = "helpers"});
        computer.user({.name = "apart"});
        computer.user({.name = "app", .commands = {"app"}});
        computer.user({.name = "mine", .directUrl = QByteArray("{\"url\": \"file://") + computer.path("code/mine").toUtf8() + "\", \"dir_info\": {\"editable\": true}}", .files = {"__editable__.mine-1.0.py"}});
        QVERIFY(write(computer.path("usr/lib/python3.14/typing.py"), ""));
        computer.code("a.py", "import unclear, leftover, typing, tests\nfrom PIL import Image\nfrom google.one import a\nimport single_file\nimport helpers\n");
        computer.code("helpers.py", "from google import two\n");
        computer.code("mine/mine/__init__.py", "import mine\n");
        computer.code("mine/mine/below/x.py", "import mine.other\n");
        computer.code("b.py", "import mine\n");
        computer.code("project/venv/pyvenv.cfg", "");
        computer.code("project/c.py", "import apart\n");

        const auto packages = computer.scan();
        const auto users    = [&](const QString& name) {
            QStringList files;
            for (const auto& path : named(packages, name).usedBy) {
                files << path.section("/code/"_L1, 1);
            }
            return files.join(u' ');
        };
        QCOMPARE(users(u"unclear"_s), u"a.py"_s);
        QCOMPARE(named(packages, u"unclear"_s).status, u"used"_s);
        QCOMPARE(users(u"leftover"_s), u"a.py"_s);
        QCOMPARE(named(packages, u"leftover"_s).status, u"used"_s);
        // what that needs is needed as well
        QCOMPARE(named(packages, u"below"_s).status, u"needed"_s);
        QCOMPARE(named(packages, u"unused"_s).status, u"leftover"_s);
        QCOMPARE(users(u"Pillow"_s), u"a.py"_s);
        QCOMPARE(users(u"google-one"_s), u"a.py"_s);
        QCOMPARE(users(u"google-two"_s), u"helpers.py"_s);
        QCOMPARE(users(u"single"_s), u"a.py"_s);
        QCOMPARE(users(u"typing"_s), QString());   // Python has its own
        QCOMPARE(users(u"helpers"_s), QString());  // the file next to it
        QCOMPARE(users(u"mine"_s), u"b.py"_s);     // not its own code
        QCOMPARE(users(u"apart"_s), QString());
        QCOMPARE(named(packages, u"apart"_s).status, u"unclear"_s);
        QCOMPARE(named(packages, u"apart"_s).usedApart.size(), 1);

        const auto removal = python::removal(packages, {named(packages, u"app"_s).key});
        QVERIFY(removal.usedBy.isEmpty());
        QVERIFY(removal.leftovers.isEmpty());
        QCOMPARE(python::removal(packages, {named(packages, u"unclear"_s).key}).usedBy, QStringList{computer.path("code/a.py")});
    }

    void projects() {
        const auto project = PythonProject::read("{\"info\": {\"name\": \"Black\", \"version\": \"26.1\", \"summary\": \"Formatter\", \"author\": \"\", \"author_email\": \"Someone <a@example.org>\", \"home_page\": null, "
                                                 "\"project_urls\": {\"Changelog\": \"https://example.org/c\", \"Homepage\": \"https://example.org\"}}, \"urls\": [{\"upload_time\": \"2026-12-01T10:00:00\"}]}", u"black[d]"_s);
        QCOMPARE(project.name, u"Black"_s);
        QCOMPARE(project.request, u"Black[d]"_s);
        QCOMPARE(project.author, u"Someone"_s);
        QCOMPARE(project.homepage, u"https://example.org"_s);
        QCOMPARE(project.released, u"2026-12-01"_s);
        QVERIFY(PythonProject::read("{}", u"x"_s).name.isEmpty());
        const auto links = PythonProject::read("{\"info\": {\"name\": \"a\", \"project_urls\": {\"Changelog\": \"https://example.org/c\", \"Issues\": \"https://example.org/i\", \"Repository\": \"https://example.org/r\"}}}", u"a"_s);
        QCOMPARE(links.homepage, u"https://example.org/r"_s);
    }

    void reports() {
        const auto asked   = python::askForReports({{.release = {u"ultralytics"_s, u"8.3.41"_s}, .page = {}, .reports = {}}, {.release = {u"django"_s, u"5.0"_s}, .page = u"next"_s, .reports = {}}});
        const auto queries = QJsonDocument::fromJson(asked).object().value(u"queries"_s).toArray();
        QCOMPARE(queries.size(), 2);
        QCOMPARE(queries.at(0).toObject().value(u"package"_s).toObject(), (QJsonObject{{u"name"_s, u"ultralytics"_s}, {u"ecosystem"_s, u"PyPI"_s}}));
        QCOMPARE(queries.at(0).toObject().value(u"version"_s).toString(), u"8.3.41"_s);
        QVERIFY(!queries.at(0).toObject().contains(u"page_token"_s));
        QCOMPARE(queries.at(1).toObject().value(u"page_token"_s).toString(), u"next"_s);

        // a security hole is no malware
        const auto answers = python::readReports("{\"results\":[{\"vulns\":[{\"id\":\"GHSA-1\"},{\"id\":\"MAL-2024-1\",\"modified\":\"2024-12-05T00:00:00Z\"}]},{},{\"vulns\":[{\"id\":\"PYSEC-1\"}],\"next_page_token\":\"more\"}]}", 3);
        QVERIFY(answers.has_value());
        QCOMPARE(answers->at(0).reports, QStringList{u"MAL-2024-1"_s});
        QVERIFY(answers->at(1).reports.isEmpty() && answers->at(1).next.isEmpty());
        QVERIFY(answers->at(2).reports.isEmpty());
        QCOMPARE(answers->at(2).next, u"more"_s);
        // an answer that leaves something out could be taken for a clean one
        QVERIFY(!python::readReports("{\"results\":[{}]}", 2));
        QVERIFY(!python::readReports("<html>", 1));

        QCOMPARE(python::publishedAt("{\"urls\":[{\"upload_time_iso_8601\":\"2026-12-01T10:00:05.123456Z\"},{\"upload_time_iso_8601\":\"2026-12-01T10:00:00.000000Z\"}]}"),
            QDateTime(QDate(2026, 12, 1), QTime(10, 0), QTimeZone::UTC).toSecsSinceEpoch());
        QCOMPARE(python::publishedAt("{}"), 0);
    }

    void reported() {
        Computer computer;
        computer.user({.name = "Bad.Package", .version = "2.0"});
        computer.user({.name = "mine", .directUrl = "{\"url\":\"file:///home/me/mine\",\"dir_info\":{}}"});
        const auto packages = computer.scan();

        PythonEnvironment environment;
        environment.key    = u"/home/me/p/.venv"_s;
        environment.name   = u"p"_s;
        PythonPart part;
        part.id = part.name = u"bad-package"_s;
        part.version        = u"1.0"_s;
        PythonPart local;
        local.id = local.name = u"secret"_s;
        local.version         = u"1.0"_s;
        local.indexed         = false;
        environment.inside    = {part, local};

        // what did not come from an index is not sent anywhere
        QCOMPARE(python::indexedReleases(packages, {environment}), (QSet<python::Release>{{u"bad-package"_s, u"2.0"_s}, {u"bad-package"_s, u"1.0"_s}}));

        QHash<python::Release, QStringList> reports{{{u"bad-package"_s, u"1.0"_s}, {u"MAL-1"_s}}, {{u"secret"_s, u"1.0"_s}, {u"MAL-2"_s}}};
        auto found = python::findingsIn(packages, {environment}, reports);
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.constFirst(), (PythonFinding{u"bad-package"_s, u"1.0"_s, u"MAL-1"_s, u"p"_s, environment.key, true}));
        reports = {{{u"bad-package"_s, u"2.0"_s}, {u"MAL-3"_s}}};
        found   = python::findingsIn(packages, {environment}, reports);
        QCOMPARE(found.size(), 1);
        QCOMPARE(found.constFirst().name, u"Bad.Package"_s);
        QVERIFY(!found.constFirst().project);
    }
};

QTEST_GUILESS_MAIN(TestPython)
#include "test_python.moc"
