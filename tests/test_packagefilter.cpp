// SPDX-License-Identifier: GPL-3.0-or-later
#include "packagemodel.hpp"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

namespace {

QStringList shown(const PackageFilter& filter) {
    QStringList names;
    for (int row = 0; row < filter.rowCount(); ++row) {
        names << filter.index(row, 0).data(PackageModel::NameRole).toString();
    }
    return names;
}

}  // namespace

class TestPackageFilter : public QObject {
    Q_OBJECT

 private slots:
    void init() {
        QList<Package> packages;
        for (const auto* name : {"alpha", "bravo", "charlie", "delta", "echo"}) {
            Package pkg;
            pkg.name  = QString::fromLatin1(name);
            pkg.title = pkg.name;
            packages << pkg;
        }
        m_model.replace([&] { m_list = PackageList(packages); });
        m_filter.setSourceModel(&m_model);
        m_filter.setNames({});
        m_filter.setLimit(-1);
        m_filter.setQuery({});
        m_filter.setMode(PackageFilter::All);
        m_filter.setType(PackageFilter::AnyType);
        m_filter.setRepository({});
        m_filter.setGroup({});
        m_filter.setTag({});
        m_filter.setUntagged(false);
        m_filter.setOrder(PackageFilter::RelevanceOrder);
        m_filter.setReversed(false);
    }

    void shelfOrder() {
        m_filter.setNames({u"echo"_s, u"alpha"_s, u"missing"_s, u"charlie"_s});
        QCOMPARE(shown(m_filter), (QStringList{u"echo"_s, u"alpha"_s, u"charlie"_s}));
        QCOMPARE(m_filter.count(), 3);
        // the search of the browse page does not apply to a shelf
        m_filter.setQuery(u"bravo"_s);
        QCOMPARE(m_filter.count(), 3);
    }

    void limit() {
        m_filter.setNames({u"delta"_s, u"bravo"_s, u"echo"_s, u"alpha"_s});
        m_filter.setLimit(2);
        QCOMPARE(shown(m_filter), (QStringList{u"delta"_s, u"bravo"_s}));

        // the cards already shown must stay: rows are added and removed, never reset
        QSignalSpy reset(&m_filter, &QAbstractItemModel::modelReset);
        QSignalSpy inserted(&m_filter, &QAbstractItemModel::rowsInserted);
        QSignalSpy removed(&m_filter, &QAbstractItemModel::rowsRemoved);
        m_filter.setLimit(3);
        QCOMPARE(shown(m_filter), (QStringList{u"delta"_s, u"bravo"_s, u"echo"_s}));
        m_filter.setLimit(-1);
        QCOMPARE(m_filter.count(), 4);
        m_filter.setLimit(1);
        QCOMPARE(shown(m_filter), QStringList{u"delta"_s});
        QCOMPARE(reset.count(), 0);
        QCOMPARE(inserted.count(), 2);
        QCOMPARE(removed.count(), 1);
    }

    void installedTypes() {
        fill();
        m_filter.setMode(PackageFilter::Installed);
        QCOMPARE(shown(m_filter), (QStringList{u"alpha"_s, u"bravo"_s, u"charlie"_s, u"delta"_s}));
        const QList<std::pair<PackageFilter::Type, QStringList>> expected{
            {PackageFilter::AppType, {u"alpha"_s}},
            {PackageFilter::ExplicitType, {u"alpha"_s, u"delta"_s}},
            {PackageFilter::DependencyType, {u"bravo"_s, u"charlie"_s}},
            {PackageFilter::OrphanType, {u"charlie"_s}},
            {PackageFilter::ForeignType, {u"delta"_s}},
        };
        for (const auto& [type, names] : expected) {
            m_filter.setType(type);
            QCOMPARE(shown(m_filter), names);
        }
    }

    void orders() {
        const auto make = [](const char* name, const char* repo, qint64 size, qint64 installed, qint64 built) {
            Package pkg;
            pkg.name = pkg.title = QString::fromLatin1(name);
            pkg.repo             = QString::fromLatin1(repo);
            pkg.installSize      = size;
            pkg.installDate      = installed;
            pkg.buildDate        = built;
            return pkg;
        };
        auto app  = make("zebra", "extra", 10, 300, 100);
        app.isApp = true;
        auto news = make("news", "core", 20, 200, 0);
        news.upgradable = true;
        m_model.replace([&] { m_list = PackageList({app, make("ant", "extra", 30, 0, 200), news, make("bee", "core", 20, 100, 300)}); });
        QCOMPARE(shown(m_filter), (QStringList{u"zebra"_s, u"ant"_s, u"bee"_s, u"news"_s}));
        const QList<std::tuple<PackageFilter::Order, QStringList, QStringList>> expected{
            {PackageFilter::NameOrder, {u"ant"_s, u"bee"_s, u"news"_s, u"zebra"_s}, {u"zebra"_s, u"news"_s, u"bee"_s, u"ant"_s}},
            {PackageFilter::RepositoryOrder, {u"bee"_s, u"news"_s, u"ant"_s, u"zebra"_s}, {u"ant"_s, u"zebra"_s, u"bee"_s, u"news"_s}},
            {PackageFilter::SizeOrder, {u"ant"_s, u"bee"_s, u"news"_s, u"zebra"_s}, {u"zebra"_s, u"bee"_s, u"news"_s, u"ant"_s}},
            {PackageFilter::InstallDateOrder, {u"zebra"_s, u"news"_s, u"bee"_s, u"ant"_s}, {u"ant"_s, u"bee"_s, u"news"_s, u"zebra"_s}},
            {PackageFilter::BuildDateOrder, {u"news"_s, u"bee"_s, u"ant"_s, u"zebra"_s}, {u"zebra"_s, u"ant"_s, u"bee"_s, u"news"_s}},
        };
        for (const auto& [order, down, up] : expected) {
            m_filter.setOrder(order);
            m_filter.setReversed(false);
            QCOMPARE(shown(m_filter), down);
            m_filter.setReversed(true);
            QCOMPARE(shown(m_filter), up);
        }
        // a chosen order holds for a search too
        m_filter.setOrder(PackageFilter::SizeOrder);
        m_filter.setQuery(u"e"_s);
        QCOMPARE(shown(m_filter), (QStringList{u"zebra"_s, u"bee"_s, u"news"_s}));
    }

    void filtersCombine() {
        fill();
        QCOMPARE(m_list.repositories(false), (QStringList{u"cachyos"_s, u"extra"_s}));
        QCOMPARE(m_list.repositories(true), QStringList{u"cachyos"_s});
        QCOMPARE(m_list.groups(false), (QStringList{u"suite"_s, u"Tools"_s}));
        QCOMPARE(m_list.groups(true), QStringList{u"suite"_s});

        m_filter.setGroup(u"suite"_s);
        QCOMPARE(shown(m_filter), (QStringList{u"alpha"_s, u"bravo"_s, u"echo"_s}));
        m_filter.setRepository(u"cachyos"_s);
        QCOMPARE(shown(m_filter), (QStringList{u"alpha"_s, u"bravo"_s}));
        m_filter.setQuery(u"brav"_s);
        QCOMPARE(shown(m_filter), QStringList{u"bravo"_s});
        m_filter.setType(PackageFilter::ExplicitType);
        QCOMPARE(m_filter.count(), 0);
    }

    void tags() {
        fill();
        const QTemporaryDir dir;
        TagStore store(dir.filePath(u"tags.json"_s));
        QVERIFY(store.create(u"Work"_s));
        QVERIFY(store.assign(u"Work"_s, {u"alpha"_s, u"delta"_s}, true));
        m_filter.setTagStore(&store);
        m_filter.setTag(u"Work"_s);
        QCOMPARE(shown(m_filter), (QStringList{u"alpha"_s, u"delta"_s}));

        // the list follows the tags
        QSignalSpy counted(&m_filter, &PackageFilter::countChanged);
        QVERIFY(store.assign(u"Work"_s, {u"alpha"_s}, false));
        QCOMPARE(shown(m_filter), QStringList{u"delta"_s});
        QCOMPARE(counted.count(), 1);

        m_filter.setUntagged(true);
        QCOMPARE(shown(m_filter), (QStringList{u"alpha"_s, u"bravo"_s, u"charlie"_s, u"echo"_s}));
        m_filter.setTagStore(nullptr);
        QCOMPARE(m_filter.count(), 5);
    }

    void ranges() {
        QCOMPARE(m_filter.namesBetween(1, 3), (QStringList{u"bravo"_s, u"charlie"_s, u"delta"_s}));
        QCOMPARE(m_filter.namesBetween(3, 1), (QStringList{u"bravo"_s, u"charlie"_s, u"delta"_s}));
        QCOMPARE(m_filter.namesBetween(-5, 0), QStringList{u"alpha"_s});
        QCOMPARE(m_filter.namesBetween(4, 90), QStringList{u"echo"_s});
        QCOMPARE(m_filter.shownNames().size(), 5);
        m_filter.setQuery(u"nothing"_s);
        QVERIFY(m_filter.shownNames().isEmpty());
    }

    void noShelf() {
        m_filter.setNames({});
        QCOMPARE(m_filter.count(), 5);
    }

 private:
    /// alpha: an app, bravo: needed, charlie: an orphan, delta: foreign, echo: not installed
    void fill() {
        QList<Package> packages;
        const auto add = [&](const char* name, const char* repo, bool installed, bool dependency, bool orphan, const QStringList& groups) {
            Package pkg;
            pkg.name  = QString::fromLatin1(name);
            pkg.title = pkg.name;
            pkg.repo  = QString::fromLatin1(repo);
            if (installed) {
                pkg.installedVersion = u"1-1"_s;
            }
            pkg.dependency = dependency;
            pkg.orphan     = orphan;
            pkg.groups     = groups;
            packages << pkg;
        };
        add("alpha", "cachyos", true, false, false, {u"suite"_s});
        packages.last().isApp = true;
        add("bravo", "cachyos", true, true, false, {u"suite"_s});
        add("charlie", "cachyos", true, true, true, {});
        add("echo", "extra", false, false, false, {u"suite"_s, u"Tools"_s});
        add("delta", "local", true, false, false, {});
        m_model.replace([&] { m_list = PackageList(packages); });
    }

    PackageList m_list;
    PackageModel m_model{m_list};
    PackageFilter m_filter;
};

QTEST_GUILESS_MAIN(TestPackageFilter)
#include "test_packagefilter.moc"
