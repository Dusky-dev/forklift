// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "packagelist.hpp"
#include "tagstore.hpp"

#include <QAbstractListModel>
#include <QHash>
#include <QPointer>
#include <QSortFilterProxyModel>
#include <QtQml/qqmlregistration.h>

#include <optional>

/// The packages of Backend's PackageList for the views. It only reads the list: every role
/// is a field the delegates show, so a delegate gets an implicitly shared string, not a copy
/// of the whole package.
class PackageModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")

 public:
    enum Role { NameRole = Qt::UserRole + 1, TitleRole, SummaryRole, SourceRole, InstalledRole, UpgradableRole, VersionRole, InstalledVersionRole };

    explicit PackageModel(const PackageList& list, QObject* parent = nullptr) : QAbstractListModel(parent), m_list(list) { }

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] const PackageList& list() const { return m_list; }
    /// Wraps the replacement of the whole list.
    template <typename Replace>
    void replace(Replace replace) {
        beginResetModel();
        replace();
        endResetModel();
    }
    /// After PackageList::applyUpdates changed these rows.
    void updated(qsizetype first, qsizetype last);

 private:
    const PackageList& m_list;
};

/// Search, category and state filtering over PackageModel
class PackageFilter : public QSortFilterProxyModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString query READ query WRITE setQuery NOTIFY queryChanged FINAL)
    Q_PROPERTY(QString category READ category WRITE setCategory NOTIFY categoryChanged FINAL)
    Q_PROPERTY(Mode mode READ mode WRITE setMode NOTIFY modeChanged FINAL)
    Q_PROPERTY(Type type READ type WRITE setType NOTIFY typeChanged FINAL)
    /// The repository pacman installs from; empty for any.
    Q_PROPERTY(QString repository READ repository WRITE setRepository NOTIFY repositoryChanged FINAL)
    Q_PROPERTY(QString group READ group WRITE setGroup NOTIFY groupChanged FINAL)
    /// Where `tag` and `untagged` look; both need it.
    Q_PROPERTY(TagStore* tagStore READ tagStore WRITE setTagStore NOTIFY tagStoreChanged FINAL)
    Q_PROPERTY(QString tag READ tag WRITE setTag NOTIFY tagChanged FINAL)
    /// Only packages without any tag; `tag` is ignored then.
    Q_PROPERTY(bool untagged READ untagged WRITE setUntagged NOTIFY untaggedChanged FINAL)
    /// Only these packages, in this order, for the home page.
    Q_PROPERTY(QStringList names READ names WRITE setNames NOTIFY namesChanged FINAL)
    /// At most this many of names.
    Q_PROPERTY(int limit READ limit WRITE setLimit NOTIFY limitChanged FINAL)
    Q_PROPERTY(Order order READ order WRITE setOrder NOTIFY orderChanged FINAL)
    /// The other way round: the smallest or the oldest first, names from Z to A.
    Q_PROPERTY(bool reversed READ reversed WRITE setReversed NOTIFY reversedChanged FINAL)
    Q_PROPERTY(int count READ count NOTIFY countChanged FINAL)

 public:
    enum Mode { All, Apps, Installed, Updates };
    Q_ENUM(Mode)
    /// Why a package is installed, or what it is.
    enum Type { AnyType, AppType, ExplicitType, DependencyType, OrphanType, ForeignType };
    Q_ENUM(Type)
    /// Relevance is the best match first, then apps, then the rest by name. Sizes and dates go
    /// from the largest and the newest down.
    enum Order { RelevanceOrder, NameOrder, RepositoryOrder, SizeOrder, InstallDateOrder, BuildDateOrder };
    Q_ENUM(Order)

    explicit PackageFilter(QObject* parent = nullptr);

    QString query() const { return m_query; }
    void setQuery(const QString& query);
    QString category() const { return m_category; }
    void setCategory(const QString& category);
    Mode mode() const { return m_mode; }
    void setMode(Mode mode);
    Type type() const { return m_type; }
    void setType(Type type);
    QString repository() const { return m_repository; }
    void setRepository(const QString& repository);
    QString group() const { return m_group; }
    void setGroup(const QString& group);
    TagStore* tagStore() const { return m_tagStore; }
    void setTagStore(TagStore* store);
    QString tag() const { return m_tag; }
    void setTag(const QString& tag);
    bool untagged() const { return m_untagged; }
    void setUntagged(bool untagged);
    QStringList names() const { return m_names; }
    void setNames(const QStringList& names);
    int limit() const { return m_limit; }
    void setLimit(int limit);
    Order order() const { return m_order; }
    void setOrder(Order order);
    bool reversed() const { return m_reversed; }
    void setReversed(bool reversed);
    int count() const { return rowCount(); }

    [[nodiscard]] static bool isOfType(const Package& pkg, Type type);

    /// The packages shown from one row to another, in either order and both included.
    Q_INVOKABLE QStringList namesBetween(int first, int last) const;
    /// Every package shown.
    Q_INVOKABLE QStringList shownNames() const { return namesBetween(0, rowCount() - 1); }

 signals:
    void queryChanged();
    void categoryChanged();
    void modeChanged();
    void typeChanged();
    void repositoryChanged();
    void groupChanged();
    void tagStoreChanged();
    void tagChanged();
    void untaggedChanged();
    void namesChanged();
    void limitChanged();
    void orderChanged();
    void reversedChanged();
    void countChanged();

 protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;
    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override;

 private:
    /// Whether to look for typos: when no package at all is called what was typed.
    bool allowsTypos(const PackageList& list) const;
    template <typename Apply>
    void refilter(Apply apply, bool resort);
    void updateCount();
    bool acceptsTags(const Package& pkg) const;
    /// Sets one of the plain filters.
    template <typename T>
    void set(T& member, const T& value, void (PackageFilter::*changed)());

    QString m_query;
    TextSearch m_search;                  ///< for `m_query`
    mutable std::optional<bool> m_typos;  ///< allowsTypos(), once a row needed it
    QString m_category;
    Mode m_mode = All;
    Type m_type = AnyType;
    QString m_repository;
    QString m_group;
    QPointer<TagStore> m_tagStore;
    QString m_tag;
    bool m_untagged = false;
    QStringList m_names;
    QHash<QString, int> m_position;  ///< in `m_names`
    int m_limit = -1;
    Order m_order   = RelevanceOrder;
    bool m_reversed = false;
    mutable QList<int> m_rank;  ///< search rank per source row, filled by filterAcceptsRow
    int m_count        = 0;
    bool m_refiltering = false;
};
