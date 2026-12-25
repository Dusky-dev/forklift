// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <expected>

/// A label the user made up to group apps by.
struct Tag {
    Q_GADGET
    QML_VALUE_TYPE(appTag)
    Q_PROPERTY(QString name MEMBER name FINAL)
    /// "#rrggbb"
    Q_PROPERTY(QString color MEMBER color FINAL)
    /// which of the built-in icons stands for it; empty for a plain dot
    Q_PROPERTY(QString icon MEMBER icon FINAL)

 public:
    QString name;
    QString color;
    QString icon{};
    bool operator==(const Tag&) const = default;
};

/// The user's tags and which apps carry them, kept in one JSON file.
///
/// Apps are named by a key with their source in front ("pacman:firefox"), so that other
/// sources can be tagged without changing the file. Entries of apps that are not installed
/// stay, and so do keys this version knows nothing about.
///
/// Every change reads the file again first: it may have been edited or restored meanwhile.
/// A file that cannot be understood is reported and never overwritten.
class TagStore : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by Backend")
    Q_PROPERTY(QList<Tag> tags READ tags NOTIFY changed FINAL)
    Q_PROPERTY(QStringList palette READ palette CONSTANT FINAL)
    /// Goes up with every change, for bindings that call the functions below.
    Q_PROPERTY(int revision READ revision NOTIFY changed FINAL)
    /// Why the file cannot be used or a change was not saved; empty when all is well.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged FINAL)

 public:
    explicit TagStore(QString path, QObject* parent = nullptr);

    /// The key of a package from the repositories, the AUR or a package file.
    [[nodiscard]] static QString packageKey(const QString& name);

    [[nodiscard]] QList<Tag> tags() const { return m_data.tags; }
    /// The colours offered for tags, readable on light and dark themes.
    [[nodiscard]] static QStringList palette();
    [[nodiscard]] int revision() const { return m_revision; }
    [[nodiscard]] QString error() const { return m_error; }

    [[nodiscard]] bool has(const QString& key, const QString& tag) const;
    [[nodiscard]] bool isTagged(const QString& key) const { return m_data.apps.contains(key); }

    /// The tags of a package, in the order of `tags`.
    Q_INVOKABLE QList<Tag> of(const QString& packageName) const;
    /// How many of these packages carry the tag.
    Q_INVOKABLE int countOf(const QString& tag, const QStringList& packageNames) const;
    /// Whether `name` could be given to a new tag, or to `except` when renaming it.
    Q_INVOKABLE bool isFree(const QString& name, const QString& except = {}) const;

    // Each returns whether the change was saved.
    /// An empty colour takes the next one of the palette.
    Q_INVOKABLE bool create(const QString& name, const QString& color = {});
    Q_INVOKABLE bool rename(const QString& name, const QString& newName);
    Q_INVOKABLE bool recolor(const QString& name, const QString& color);
    /// An empty icon takes it away.
    Q_INVOKABLE bool setIcon(const QString& name, const QString& icon);
    Q_INVOKABLE bool remove(const QString& name);
    Q_INVOKABLE bool assign(const QString& tag, const QStringList& packageNames, bool on);

    static constexpr qsizetype MAX_NAME_LENGTH = 40;

 signals:
    void changed();
    void errorChanged();

 private:
    struct Data {
        QList<Tag> tags;                 ///< sorted by name
        QHash<QString, QStringList> apps;  ///< key to tag names, never an empty list
    };

    [[nodiscard]] static std::expected<Data, QString> read(const QString& path);
    /// Applies `change` to what the file holds now and saves it. `change` returns false to give up.
    template <typename Change>
    bool edit(Change change);
    void setError(const QString& error);

    QString m_path;
    Data m_data;
    QString m_error;
    int m_revision = 0;
};
