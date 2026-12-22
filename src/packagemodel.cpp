// SPDX-License-Identifier: GPL-3.0-or-later
#include "packagemodel.hpp"

#include <QScopedValueRollback>

#include <algorithm>
#include <limits>

namespace {

bool isAscii(QStringView text) {
    return std::ranges::all_of(text, [](QChar c) { return c.unicode() < 0x80; });
}

/// What a package is sorted by; higher comes first.
qint64 sortValue(const Package& pkg, PackageFilter::Order order) {
    switch (order) {
    case PackageFilter::SizeOrder:
        return pkg.installSize;
    case PackageFilter::InstallDateOrder:
        return pkg.installDate;
    case PackageFilter::BuildDateOrder:
        // checkupdates names an update that is newer than any package here, but not its date
        return pkg.upgradable && pkg.buildDate == 0 ? std::numeric_limits<qint64>::max() : pkg.buildDate;
    case PackageFilter::RelevanceOrder:
    case PackageFilter::NameOrder:
    case PackageFilter::RepositoryOrder:
        break;
    }
    return 0;
}

}  // namespace

int PackageModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_list.size());
}

QVariant PackageModel::data(const QModelIndex& index, int role) const {
    if (!checkIndex(index, CheckIndexOption::IndexIsValid | CheckIndexOption::ParentIsInvalid)) {
        return {};
    }
    const auto& pkg = m_list.at(index.row());
    switch (role) {
    case NameRole:
        return pkg.name;
    case TitleRole:
        return pkg.title;
    case SummaryRole:
        return pkg.summary;
    case SourceRole:
        return pkg.source();
    case InstalledRole:
        return pkg.installed();
    case UpgradableRole:
        return pkg.upgradable;
    case VersionRole:
        return pkg.version;
    case InstalledVersionRole:
        return pkg.installedVersion;
    default:
        return {};
    }
}

QHash<int, QByteArray> PackageModel::roleNames() const {
    static const QHash<int, QByteArray> roles{
        {NameRole, "name"},
        {TitleRole, "title"},
        {SummaryRole, "summary"},
        {SourceRole, "source"},
        {InstalledRole, "installed"},
        {UpgradableRole, "upgradable"},
        {VersionRole, "version"},
        {InstalledVersionRole, "installedVersion"},
    };
    return roles;
}

void PackageModel::updated(qsizetype first, qsizetype last) {
    emit dataChanged(index(static_cast<int>(first)), index(static_cast<int>(last)), {UpgradableRole, VersionRole});
}

PackageFilter::PackageFilter(QObject* parent) : QSortFilterProxyModel(parent) {
    setDynamicSortFilter(true);
    sort(0);
    connect(this, &QAbstractItemModel::rowsInserted, this, &PackageFilter::updateCount);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &PackageFilter::updateCount);
    connect(this, &QAbstractItemModel::modelReset, this, &PackageFilter::updateCount);
    connect(this, &QAbstractItemModel::layoutChanged, this, &PackageFilter::updateCount);
}

void PackageFilter::updateCount() {
    if (!m_refiltering && rowCount() != m_count) {
        m_count = rowCount();
        emit countChanged();
    }
}

/// Changes the filter state in `apply`. Pass `resort` when that changes the search rank too.
template <typename Apply>
void PackageFilter::refilter(Apply apply, bool resort) {
    {
        const QScopedValueRollback guard(m_refiltering, true);
        if (resort) {
            apply();
            invalidate();
        } else {
            beginFilterChange();
            apply();
            endFilterChange(Direction::Rows);
        }
    }
    updateCount();
}

void PackageFilter::setQuery(const QString& query) {
    const auto trimmed = query.trimmed();
    if (trimmed == m_query) {
        return;
    }
    refilter([&] {
        m_query  = trimmed;
        m_needle = isAscii(trimmed) ? trimmed.toLower() : QString();
    },
        true);
    emit queryChanged();
}

template <typename T>
void PackageFilter::set(T& member, const T& value, void (PackageFilter::*changed)()) {
    if (value == member) {
        return;
    }
    refilter([&] { member = value; }, false);
    emit(this->*changed)();
}

void PackageFilter::setCategory(const QString& category) {
    set(m_category, category, &PackageFilter::categoryChanged);
}

void PackageFilter::setMode(Mode mode) {
    set(m_mode, mode, &PackageFilter::modeChanged);
}

void PackageFilter::setType(Type type) {
    set(m_type, type, &PackageFilter::typeChanged);
}

void PackageFilter::setRepository(const QString& repository) {
    set(m_repository, repository, &PackageFilter::repositoryChanged);
}

void PackageFilter::setGroup(const QString& group) {
    set(m_group, group, &PackageFilter::groupChanged);
}

void PackageFilter::setTag(const QString& tag) {
    set(m_tag, tag, &PackageFilter::tagChanged);
}

void PackageFilter::setUntagged(bool untagged) {
    set(m_untagged, untagged, &PackageFilter::untaggedChanged);
}

void PackageFilter::setTagStore(TagStore* store) {
    if (store == m_tagStore) {
        return;
    }
    if (m_tagStore) {
        m_tagStore->disconnect(this);
    }
    refilter([&] { m_tagStore = store; }, false);
    if (store != nullptr) {
        connect(store, &TagStore::changed, this, [this] {
            if (m_untagged || !m_tag.isEmpty()) {
                refilter([] { }, false);
            }
        });
    }
    emit tagStoreChanged();
}

QStringList PackageFilter::namesBetween(int first, int last) const {
    QStringList names;
    const auto end = std::min(std::max(first, last), rowCount() - 1);
    for (int row = std::max(0, std::min(first, last)); row <= end; ++row) {
        names << index(row, 0).data(PackageModel::NameRole).toString();
    }
    return names;
}

void PackageFilter::setNames(const QStringList& names) {
    if (names == m_names) {
        return;
    }

    auto functor = [&] {
        m_names = names;
        m_position.clear();
        for (int i = 0; i < m_names.size(); ++i) {
            m_position.insert(m_names.at(i), i);
        }
    };
    refilter(std::move(functor), true);
    emit namesChanged();
}

void PackageFilter::setLimit(int limit) {
    if (limit == m_limit) {
        return;
    }
    // rows change quite freq, the cards stay as they are
    refilter([&] { m_limit = limit; }, false);
    emit limitChanged();
}

void PackageFilter::setOrder(Order order) {
    if (order != m_order) {
        refilter([&] { m_order = order; }, true);
        emit orderChanged();
    }
}

void PackageFilter::setReversed(bool reversed) {
    if (reversed != m_reversed) {
        refilter([&] { m_reversed = reversed; }, true);
        emit reversedChanged();
    }
}

/// 0 = no match; lower is better otherwise.
int PackageFilter::rank(const Package& pkg, const PackageList::SearchKey& key) const {
    if (m_query.isEmpty()) {
        return 1;
    }
    // Plain ASCII on both sides, as nearly always: compare the lower-cased copies as they are.
    if (key.ascii && !m_needle.isEmpty()) {
        if (key.name == m_needle || key.title == m_needle) {
            return 1;
        }
        if (key.name.startsWith(m_needle) || key.title.startsWith(m_needle)) {
            return 2;
        }
        if (key.name.contains(m_needle) || key.title.contains(m_needle)) {
            return 3;
        }
        return key.summary.contains(m_needle) || key.description.contains(m_needle) ? 4 : 0;
    }
    const auto cs = Qt::CaseInsensitive;
    if (pkg.name.compare(m_query, cs) == 0 || pkg.title.compare(m_query, cs) == 0) {
        return 1;
    }
    if (pkg.name.startsWith(m_query, cs) || pkg.title.startsWith(m_query, cs)) {
        return 2;
    }
    if (pkg.name.contains(m_query, cs) || pkg.title.contains(m_query, cs)) {
        return 3;
    }
    if (pkg.summary.contains(m_query, cs) || pkg.description.contains(m_query, cs)) {
        return 4;
    }
    return 0;
}

bool PackageFilter::isOfType(const Package& pkg, Type type) {
    switch (type) {
    case AppType:
        return pkg.isApp;
    case ExplicitType:
        return pkg.installed() && !pkg.dependency;
    case DependencyType:
        return pkg.dependency;
    case OrphanType:
        return pkg.orphan;
    case ForeignType:
        return pkg.foreign();
    case AnyType:
        break;
    }
    return true;
}

bool PackageFilter::acceptsTags(const Package& pkg) const {
    if (!m_tagStore || (!m_untagged && m_tag.isEmpty())) {
        return true;
    }
    const auto key = TagStore::packageKey(pkg.name);
    return m_untagged ? !m_tagStore->isTagged(key) : m_tagStore->has(key, m_tag);
}

bool PackageFilter::filterAcceptsRow(int sourceRow, const QModelIndex& /*sourceParent*/) const {
    const auto* model = qobject_cast<const PackageModel*>(sourceModel());
    if (model == nullptr) {
        return false;
    }
    const auto& list = model->list();
    const auto& pkg  = list.at(sourceRow);
    if (!m_names.isEmpty()) {
        const int position = m_position.value(pkg.name, -1);
        return position >= 0 && (m_limit < 0 || position < m_limit);
    }
    const bool shown = [&] {
        switch (m_mode) {
        case Apps:
            return pkg.isApp;
        case Installed:
            return pkg.installed();
        case Updates:
            return pkg.upgradable;
        case All:
            break;
        }
        return true;
    }();
    if (!shown || (!m_category.isEmpty() && !pkg.categories.contains(m_category))) {
        return false;
    }
    if (!isOfType(pkg, m_type) || (!m_repository.isEmpty() && pkg.repo != m_repository)
        || (!m_group.isEmpty() && !pkg.groups.contains(m_group)) || !acceptsTags(pkg)) {
        return false;
    }
    if (m_rank.size() != model->rowCount()) {
        m_rank.resize(model->rowCount());
    }
    m_rank[sourceRow] = rank(pkg, list.searchKey(sourceRow));
    return m_rank.at(sourceRow) != 0;
}

bool PackageFilter::lessThan(const QModelIndex& left, const QModelIndex& right) const {
    const auto& list = static_cast<const PackageModel*>(sourceModel())->list();
    if (!m_names.isEmpty()) {
        return m_position.value(list.at(left.row()).name) < m_position.value(list.at(right.row()).name);
    }
    if (m_order != RelevanceOrder) {
        const auto& a     = list.at(left.row());
        const auto& b     = list.at(right.row());
        const auto titles = list.titleOrder(left.row()) <=> list.titleOrder(right.row());
        auto order        = m_order == NameOrder ? titles
                   : m_order == RepositoryOrder  ? a.repo.compare(b.repo, Qt::CaseInsensitive) <=> 0
                                                 : sortValue(b, m_order) <=> sortValue(a, m_order);
        if (m_reversed) {
            order = 0 <=> order;
        }
        return order == 0 ? titles < 0 : order < 0;
    }
    if (const int ra = m_rank.value(left.row()), rb = m_rank.value(right.row()); ra != rb) {
        return ra < rb;
    }
    if (const bool a = list.at(left.row()).isApp, b = list.at(right.row()).isApp; a != b) {
        return a;
    }
    return list.titleOrder(left.row()) < list.titleOrder(right.row());
}
