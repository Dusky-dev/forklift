// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_alpm_db.hpp"
#include "transaction.hpp"

#include <QGuiApplication>
#include <QSignalSpy>

using namespace Qt::StringLiterals;

TEST_CASE("only the latest preview and its chosen add-ons reach the helper") {
    int argc    = 1;
    char name[] = "test-transaction";
    char* argv[]{name, nullptr};
    QGuiApplication app(argc, argv);
    pi::tests::AlpmDb db;
    const auto& root  = db.root.path();
    const auto script = [&](const char* program, const std::string& code) {
        const auto path = root / program;
        REQUIRE(pi::file_utils::write_file(path.native(), "#!/bin/sh\n" + code + "\n"));
        std::filesystem::permissions(path, std::filesystem::perms::owner_all);
    };
    // planning reads this first: it waits there for as long as `held` exists
    const auto held = root / "held";
    script("pacman-conf", std::format("while [ -e '{}' ]; do /usr/bin/sleep 0.01; done\necho '[options]\nRootDir = {}\nDBPath = {}\n[core]'", held.native(), db.config.root_dir, db.config.db_path));
    script("pkexec", "echo \"$@\"");
    std::filesystem::create_symlink("/usr/bin/tar", root / "tar");
    REQUIRE(qputenv("PATH", root.c_str()));
    db.local({.name = "old"});
    db.local({.name = "consumer", .depends = "old"});
    db.local({.name = "legacy"});
    db.local({.name = "codec"});
    db.repo("core", {
                        {.name = "app", .optdepends = "addon: Audio"},
                        {.name = "extra", .optdepends = "bonus"},
                        {.name = "bonus", .description = "Extra support"},
                        {.name = "broken", .conflicts = "app"},
                        {.name = "addon", .conflicts = "legacy"},
                        {.name = "new", .replaces = "legacy"},
                        {.name = "player", .optdepends = "codec>=2\nbonus"},
                        {.name = "codec", .version = "2-1"},
                    });
    const QList<Addon> extra{{u"extra"_s, u"Recommended companion"_s, true}};

    Transaction tx;
    QSignalSpy changed(&tx, &Transaction::stateChanged);
    // A plan that is ready soon enough is delivered before prepare() returns, so its signal may already be over.
    const auto planned = [&] {
        while (tx.state() == Transaction::Planning) {
            if (!changed.wait()) {
                return false;
            }
        }
        return true;
    };
    REQUIRE(qputenv("FORKLIFT_HELPER", (root / "pkexec").c_str()));
    REQUIRE(qunsetenv("FORKLIFT_TEST_HELPER"));
    tx.prepare(Transaction::Install, {u"app"_s}, extra);
    REQUIRE_FALSE(tx.planError().isEmpty());
    tx.toggleOptional(u"extra"_s);
    CHECK(tx.state() == Transaction::Confirm);
    tx.cancel();
    REQUIRE(qputenv("FORKLIFT_TEST_HELPER", (root / "pkexec").c_str()));
    tx.prepare(Transaction::Install, {u"missing"_s});
    tx.cancel();
    tx.prepare(Transaction::Install, {u"app"_s, u"app"_s}, extra);
    REQUIRE(planned());
    REQUIRE(tx.state() == Transaction::Confirm);
    REQUIRE(tx.planError().isEmpty());
    CHECK(tx.planCount() == 2);
    CHECK(tx.title() == u"Install app"_s);
    CHECK(tx.selectedOptionals() == QStringList{u"extra"_s});
    REQUIRE(tx.optionals().size() == 3);
    CHECK(tx.optionals().first().recommended);
    CHECK(tx.optionals().at(1).description == u"Audio"_s);
    CHECK(tx.optionals().at(2).description == u"Extra support"_s);
    tx.toggleOptional(u"other"_s);
    CHECK(tx.state() == Transaction::Confirm);
    REQUIRE(pi::file_utils::write_file(held.native(), ""));
    tx.toggleOptional(u"bonus"_s);
    CHECK(tx.replanning());
    CHECK(tx.planCount() == 2);
    std::filesystem::remove(held);
    REQUIRE(planned());
    CHECK(tx.planCount() == 3);
    tx.toggleOptional(u"extra"_s);
    REQUIRE(planned());
    CHECK(tx.planCount() == 1);
    CHECK(tx.selectedOptionals().isEmpty());
    CHECK_FALSE(std::ranges::contains(tx.optionals(), u"bonus"_s, &Addon::name));
    REQUIRE(pi::file_utils::write_file(held.native(), ""));
    tx.toggleOptional(u"addon"_s);
    tx.confirm();
    CHECK(tx.state() == Transaction::Planning);
    std::filesystem::remove(held);
    REQUIRE(planned());
    REQUIRE(tx.state() == Transaction::Confirm);
    CHECK(tx.replacements() == QStringList{u"legacy"_s});
    CHECK(tx.planCount() == 3);
    CHECK(tx.plan().last().removing);
    QSignalSpy done(&tx, &Transaction::finished);
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.success());
    const auto install = tx.log()->index(1, 0).data().toString();
    CHECK(install.contains(u"replace install legacy -- "_s));
    CHECK(install.endsWith(u" -- app addon"_s));
    CHECK(tx.lastLine().endsWith(u" mark-dependencies addon"_s));
    tx.dismiss();

    // An explicitly requested package keeps its install reason even when offered by another target.
    tx.prepare(Transaction::Install, {u"extra"_s, u"bonus"_s});
    REQUIRE(planned());
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.success());
    CHECK(tx.lastLine().endsWith(u" install extra bonus"_s));
    tx.dismiss();

    // Upgrading an existing optional package must not demote it.
    tx.prepare(Transaction::Install, {u"player"_s});
    REQUIRE(planned());
    tx.toggleOptional(u"codec"_s);
    REQUIRE(planned());
    tx.toggleOptional(u"bonus"_s);
    REQUIRE(planned());
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.success());
    CHECK(tx.log()->index(1, 0).data().toString().endsWith(u" install player codec bonus"_s));
    CHECK(tx.lastLine().endsWith(u" mark-dependencies bonus"_s));
    tx.dismiss();

    for (const auto& verb : {u"install"_s, u"mark-dependencies"_s}) {
        script("pkexec", "echo \"$@\"\nif [ \"$2\" = " + verb.toStdString() + " ]; then exit 126; fi");
        tx.prepare(Transaction::Install, {u"extra"_s});
        REQUIRE(planned());
        tx.toggleOptional(u"bonus"_s);
        REQUIRE(planned());
        tx.confirm();
        REQUIRE(done.wait());
        CHECK_FALSE(tx.success());
        if (verb == u"install"_s) {
            CHECK(tx.lastLine().endsWith(u" install extra bonus"_s));
            CHECK(tx.failureReason().contains(u"Nothing was changed"_s));
        } else {
            CHECK(tx.lastLine().endsWith(u" mark-dependencies bonus"_s));
            CHECK(tx.failureReason().contains(u"Packages were installed"_s));
        }
        tx.dismiss();
    }
    script("pkexec", "echo \"$@\"");
    tx.prepare(Transaction::Install, {u"app"_s}, {{u"broken"_s, {}, true}});
    REQUIRE(planned());
    CHECK_FALSE(tx.planError().isEmpty());
    tx.toggleOptional(u"broken"_s);
    REQUIRE(planned());
    CHECK(tx.planError().isEmpty());
    CHECK(std::ranges::contains(tx.optionals(), u"addon"_s, &Addon::name));
    tx.cancel();
    tx.prepare(Transaction::Remove, {u"old"_s, u"legacy"_s});
    REQUIRE(planned());
    CHECK(tx.planError().startsWith(u"old cannot be removed"_s));
    CHECK(tx.planError().contains(u"Needed by: consumer"_s));
    tx.cancel();
    tx.prepare(Transaction::Upgrade, {});
    REQUIRE(planned());
    CHECK(tx.optionals().isEmpty());
    CHECK(tx.replacements() == QStringList{u"legacy"_s});
    tx.confirm();
    REQUIRE(done.wait());
    CHECK((tx.lastLine().endsWith(u"replace upgrade legacy -- new codec --"_s) || tx.lastLine().endsWith(u"replace upgrade legacy -- codec new --"_s)));
    tx.dismiss();

    // What a build needs is installed as a dependency, the packages asked for included.
    tx.prepare(Transaction::InstallNeeded, {u"bonus"_s});
    REQUIRE(planned());
    REQUIRE(tx.planError().isEmpty());
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.success());
    CHECK(tx.log()->index(1, 0).data().toString().endsWith(u" install bonus"_s));
    CHECK(tx.lastLine().endsWith(u" mark-dependencies bonus"_s));
    tx.dismiss();

    // A package file goes to the helper with its checksum and the names the preview showed.
    REQUIRE(pi::file_utils::write_file((root / ".PKGINFO").native(), "pkgname = filed\npkgver = 1-1\narch = any\ndepend = bonus\n"));
    const auto file = (root / "filed.pkg.tar").native();
    REQUIRE(pi::utils::run({(root / "tar").native(), "-cf", file, "-C", root.native(), ".PKGINFO"}).ok());
    tx.prepare(Transaction::InstallFile, {u"filed"_s});
    CHECK(tx.state() == Transaction::Idle);
    tx.prepareFile(u"filed"_s, QString::fromStdString(file), "\x01\xab"_ba);
    REQUIRE(planned());
    REQUIRE(tx.planError().isEmpty());
    CHECK(tx.planCount() == 2);
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.success());
    const auto call = u" install-file 01ab "_s + QString::fromStdString(file);
    CHECK((tx.lastLine().endsWith(call + u" filed bonus"_s) || tx.lastLine().endsWith(call + u" bonus filed"_s)));
    tx.dismiss();

    // Installing and removing together: two runs of the helper under one review.
    tx.prepareChanges({u"extra"_s}, {});
    CHECK(tx.state() == Transaction::Idle);
    tx.prepareChanges({u"extra"_s}, {u"consumer"_s, u"legacy"_s});
    REQUIRE(planned());
    REQUIRE(tx.planError().isEmpty());
    CHECK(tx.summary().startsWith(u"Packages to install: 1 ("_s));
    CHECK(tx.summary().endsWith(u"Packages to remove: 2."_s));
    CHECK(tx.planCount() == 3);
    CHECK(tx.replacements().isEmpty());
    tx.toggleOptional(u"bonus"_s);
    REQUIRE(planned());
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.success());
    CHECK(tx.log()->index(1, 0).data().toString().endsWith(u" install extra bonus"_s));
    CHECK(tx.log()->index(3, 0).data().toString().endsWith(u" mark-dependencies bonus"_s));
    CHECK(tx.lastLine().endsWith(u" remove consumer legacy"_s));
    tx.dismiss();

    // What the new package replaces is gone before the removal run.
    tx.prepareChanges({u"addon"_s}, {u"consumer"_s, u"legacy"_s});
    REQUIRE(planned());
    CHECK(tx.replacements() == QStringList{u"legacy"_s});
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.log()->index(1, 0).data().toString().endsWith(u"replace install legacy -- addon -- addon"_s));
    CHECK(tx.lastLine().endsWith(u" remove consumer"_s));
    tx.dismiss();

    // A removal that fails after the installation says what was done.
    script("pkexec", "echo \"$@\"\nif [ \"$2\" = remove ]; then exit 126; fi");
    tx.prepareChanges({u"extra"_s}, {u"consumer"_s});
    REQUIRE(planned());
    tx.confirm();
    REQUIRE(done.wait());
    CHECK_FALSE(tx.success());
    CHECK(tx.failureReason().contains(u"Packages were installed"_s));
    tx.dismiss();
    script("pkexec", "echo \"$@\"");
    tx.prepareChanges({u"extra"_s}, {u"old"_s});
    REQUIRE(planned());
    CHECK(tx.planError().contains(u"Needed by: consumer"_s));
    tx.cancel();

    // An update that is left out is not in the plan, and its package is named to the helper.
    tx.prepare(Transaction::Upgrade, {u"codec"_s});
    REQUIRE(planned());
    CHECK(tx.planError().isEmpty());
    CHECK_FALSE(std::ranges::contains(tx.plan(), u"codec"_s, &PlanEntry::name));
    CHECK(tx.summary().endsWith(u"except for: codec."_s));
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.lastLine().endsWith(u"replace upgrade legacy -- new -- codec"_s));
    tx.dismiss();

    // Changing the install reason touches no package, so there is nothing to plan.
    for (const auto& [kind, verb] : {std::pair{Transaction::MarkExplicit, u"mark-explicit"_s}, std::pair{Transaction::MarkDependency, u"mark-dependencies"_s}}) {
        if (kind == Transaction::MarkDependency) {
            // never without something that needs the package
            tx.prepare(kind, {u"legacy"_s});
            tx.prepareDependency(u"legacy"_s, {}, {});
            REQUIRE(tx.state() == Transaction::Idle);
            tx.prepareDependency(u"legacy"_s, {u"app"_s, u"tool"_s}, {u"viewer"_s});
            CHECK(tx.summary().contains(u"legacy is needed by: app, tool."_s));
            CHECK(tx.summary().contains(u"legacy is an optional dependency of: viewer."_s));
            CHECK(tx.summary().contains(u"will be marked"_s));
        } else {
            tx.prepare(kind, {u"legacy"_s});
            CHECK(tx.summary().startsWith(u"legacy will be marked"_s));
        }
        REQUIRE(tx.state() == Transaction::Confirm);
        CHECK(tx.planCount() == 0);
        CHECK(tx.title().contains(u"legacy"_s));
        CHECK_FALSE(tx.cancellable());
        tx.confirm();
        REQUIRE(done.wait());
        CHECK(tx.success());
        CHECK(tx.lastLine().endsWith(u' ' + verb + u" legacy"_s));
        tx.dismiss();
    }

    // Queued Flatpak changes are one run each; the first that fails ends it, a cleanup may fail.
    script("flatpak", "echo \"$@\"\ncase \"$*\" in *broken*|*--unused*) exit 1;; esac");
    tx.prepareFlatpakChanges({u"One"_s}, {u"Two"_s}, {{u"install"_s, u"one"_s}, {u"uninstall"_s, u"two"_s}}, {{u"uninstall"_s, u"--unused"_s}});
    REQUIRE(tx.state() == Transaction::Confirm);
    CHECK(tx.isFlatpak());
    CHECK(tx.summary().contains(u"Install: One."_s));
    CHECK(tx.summary().contains(u"Remove: Two."_s));
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.success());
    tx.dismiss();
    tx.prepareFlatpakChanges({u"Broken"_s, u"Later"_s}, {}, {{u"install"_s, u"one"_s}, {u"install"_s, u"broken"_s}, {u"install"_s, u"later"_s}}, {});
    tx.confirm();
    REQUIRE(done.wait());
    CHECK_FALSE(tx.success());
    CHECK(tx.failureReason().startsWith(u"Some of the Flatpak changes"_s));
    tx.dismiss();

    // paru stops when something in what it built is for the user to decide on.
    script("paru", "echo \"$FORKLIFT_BUILD_FOLDER $FORKLIFT_BUILD_RUN\"\necho \"$@\"\n[ -e \"$FORKLIFT_BUILD_FOLDER/seen\" ] && exit 0\n"
                   "echo 'forklift-scan: UNREVIEWED app-1-1-any.pkg.tar.zst'\necho '  | post_install() {'\necho '  | }'\n"
                   "echo 'forklift-scan: FOUND app-1-1-any.pkg.tar.zst: Malware'\n: > \"$FORKLIFT_BUILD_FOLDER/seen\"\nexit 1");
    tx.prepareAur({u"app"_s}, {u"/recipe"_s}, u"/"_s, QString::fromStdString(root.native()));
    REQUIRE(tx.state() == Transaction::Confirm);
    // not every system can build
    if (tx.planError().isEmpty()) {
        tx.confirm();
        REQUIRE(done.wait());
        CHECK_FALSE(tx.success());
        CHECK(tx.unseenScripts() == QStringList{u"app-1-1-any.pkg.tar.zst"_s});
        CHECK(tx.unseenText() == u"post_install() {\n}"_s);
        CHECK(tx.scanHits() == QStringList{u"app-1-1-any.pkg.tar.zst: Malware"_s});
        CHECK(tx.failureReason().contains(u"not part of your review"_s));
        const auto run = tx.log()->index(1, 0).data().toString();
        CHECK(run.size() > QString::fromStdString(root.native()).size() + 1);
        CHECK(tx.log()->index(2, 0).data().toString().contains(u"--nochroot --nolocalrepo --makepkg "_s));
        tx.installAnyway();
        REQUIRE(done.wait());
        CHECK(tx.success());
        CHECK(tx.unseenScripts().isEmpty());
        CHECK(tx.log()->index(1, 0).data().toString() == run);  // the same run, in which nothing is built twice
    }
    tx.dismiss();
    tx.cancel();

    // Python packages are removed by different programs in one operation.
    QString shown;  // the log as the dialog puts it together
    QObject::connect(&tx, &Transaction::logCleared, &tx, [&shown] { shown.clear(); });
    QObject::connect(&tx, &Transaction::logChanged, &tx, [&shown](const QString& added, int dropped) {
        shown += shown.isEmpty() ? added : u'\n' + added;
        shown.remove(0, dropped);
    });
    const auto logged = [&tx] {
        QStringList lines;
        for (int i = 0; i < tx.log()->rowCount(); ++i) {
            lines << tx.log()->index(i, 0).data().toString();
        }
        return lines.join(u'\n');
    };
    script("long", "i=0\nwhile [ $i -lt 12000 ]; do i=$((i + 1)); echo $i; done");
    tx.preparePython(Transaction::PythonRemove, {{u"six"_s, u"2"_s, true, true, true}}, {{u"long"_s, {}, {}}}, {});
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.log()->rowCount() == 5000);
    CHECK(shown.endsWith(u"\n12000"_s));
    CHECK(shown == logged());
    tx.dismiss();
    script("uv", "echo \"uv $UV_TOOL_DIR $*\"");
    script("pip", "echo \"pip $UV_TOOL_DIR $*\"\ncase \"$*\" in *broken*) exit 1;; esac");
    const python::Run ruff{u"uv"_s, {u"tool"_s, u"uninstall"_s, u"ruff"_s}, {u"UV_TOOL_DIR=/tools"_s}};
    const QList<PlanEntry> removed{{u"ruff"_s, u"1"_s, true, true, true}, {u"six"_s, u"2"_s, true, true, true}};
    tx.preparePython(Transaction::PythonRemove, removed, {ruff, {u"pip"_s, {u"uninstall"_s, u"six"_s}, {}}}, u"Nothing breaks."_s);
    REQUIRE(tx.state() == Transaction::Confirm);
    CHECK(tx.planCount() == 2);
    CHECK(tx.summary() == u"Nothing breaks."_s);
    CHECK(tx.confirmLabel() == u"Remove"_s);
    CHECK_FALSE(tx.isFlatpak());
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.success());
    CHECK(tx.log()->index(1, 0).data().toString() == u"uv /tools tool uninstall ruff"_s);
    CHECK(tx.lastLine() == u"pip  uninstall six"_s);
    tx.dismiss();
    tx.preparePython(Transaction::PythonRemove, removed, {ruff, {u"pip"_s, {u"uninstall"_s, u"broken"_s}, {}}}, {});
    tx.confirm();
    REQUIRE(done.wait());
    CHECK_FALSE(tx.success());
    CHECK(tx.failureReason().startsWith(u"Some of the packages were removed"_s));
    tx.dismiss();
    tx.preparePython(Transaction::PythonRemove, removed, {ruff}, {}, u"uv is not installed"_s);
    tx.confirm();
    CHECK(tx.state() == Transaction::Confirm);
    CHECK(tx.planError() == u"uv is not installed"_s);
    tx.cancel();

    // What can't be installed is left out, and the search for it stays out of the log.
    class Leaving final : public python::Attempts {
     public:
        explicit Leaving(QStringList names) : m_names(std::move(names)) {}
        bool begin() override { return true; }
        QStringList arguments() const override { return QStringList{m_looking ? u"look"_s : u"install"_s} + m_names; }
        bool looking() const override { return m_looking; }
        bool next(bool success, const QString& output) override {
            if (m_looking) {
                m_skipped.append({u"/app"_s, u"broken"_s, u"broken"_s, u"2"_s, u"no luck."_s});
                m_names.removeOne(u"broken"_s);
                m_looking = false;
                return !m_names.isEmpty();
            }
            m_done    = success;
            m_looking = !success && output.contains("broken"_L1);
            return m_looking;
        }
        bool succeeded() const override { return m_done; }
        bool nothingLeft() const override { return m_names.isEmpty(); }
        QList<python::Skipped> skipped() const override { return m_skipped; }

     private:
        QStringList m_names;
        QList<python::Skipped> m_skipped;
        bool m_looking = false;
        bool m_done    = false;
    };
    script("uv", "echo \"uv $*\"\ncase \"$*\" in *broken*) exit 1;; esac");
    const auto leaving = [](const QStringList& names) { return python::Run{u"uv"_s, {}, {}, false, std::make_shared<Leaving>(names)}; };
    tx.preparePython(Transaction::PythonApply, removed, {leaving({u"six"_s, u"broken"_s}), {u"pip"_s, {u"last"_s}, {}}}, {});
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.success());
    CHECK(tx.remark() == u"broken 2: no luck."_s);
    CHECK(tx.skipped().size() == 1);
    CHECK(logged().contains(u"Skipped broken 2: no luck."_s));
    CHECK(logged().contains(u"$ uv install six\nuv install six"_s));
    CHECK_FALSE(logged().contains(u"uv look"_s));
    CHECK(tx.lastLine() == u"pip  last"_s);
    tx.dismiss();
    // nothing is left of the first project, which is no reason to leave the next one alone
    tx.preparePython(Transaction::PythonApply, removed, {leaving({u"broken"_s}), leaving({u"six"_s})}, {});
    tx.confirm();
    REQUIRE(done.wait());
    CHECK(tx.success());
    CHECK(tx.remark() == u"broken 2: no luck."_s);
    tx.dismiss();
    tx.preparePython(Transaction::PythonApply, removed, {leaving({u"broken"_s})}, {});
    tx.confirm();
    REQUIRE(done.wait());
    CHECK_FALSE(tx.success());
    CHECK(tx.remark().isEmpty());
    CHECK(tx.failureReason() == u"None of it could be installed.\nbroken 2: no luck."_s);
}
