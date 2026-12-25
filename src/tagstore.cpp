// SPDX-License-Identifier: GPL-3.0-or-later
#include "tagstore.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

constexpr int kVersion = 1;

QString cleaned(const QString& name) {
    return name.simplified();
}

bool sameName(const QString& a, const QString& b) {
    return a.compare(b, Qt::CaseInsensitive) == 0;
}

auto findTag(auto& tags, const QString& name) {
    return std::ranges::find_if(tags, [&](const Tag& tag) { return sameName(tag.name, name); });
}

/// "#rrggbb" in lower case, or nothing when `color` is anything else.
QString cleanColor(const QString& color) {
    const auto digits = QStringView(color).sliced(color.startsWith(u'#') ? 1 : 0);
    const bool valid  = digits.size() == 6 && digits.size() < color.size()
        && std::ranges::all_of(digits, [](QChar c) { return QStringView(u"0123456789abcdefABCDEF").contains(c); });
    return valid ? color.toLower() : QString();
}

/// The name of an icon. Which ones can be drawn is the interface's business.
bool validIcon(const QString& icon) {
    return icon.size() <= 32 && std::ranges::all_of(icon, [](QChar c) { return (c >= u'a' && c <= u'z') || c == u'-'; });
}

bool validName(const QString& name) {
    return !name.isEmpty() && name.size() <= TagStore::MAX_NAME_LENGTH;
}

void sortTags(QList<Tag>& tags) {
    std::ranges::sort(tags, [](const Tag& a, const Tag& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
}

}  // namespace

TagStore::TagStore(QString path, QObject* parent) : QObject(parent), m_path(std::move(path)) {
    if (auto data = read(m_path)) {
        m_data = std::move(*data);
    } else {
        m_error = data.error();
    }
}

QString TagStore::packageKey(const QString& name) {
    return "pacman:"_L1 + name;
}

QStringList TagStore::palette() {
    return {u"#e5484d"_s, u"#f2762e"_s, u"#d9a514"_s, u"#3fa45b"_s, u"#12a594"_s, u"#3b82e0"_s, u"#8b5cf6"_s, u"#d6409f"_s, u"#7c8794"_s};
}

bool TagStore::has(const QString& key, const QString& tag) const {
    const auto found = m_data.apps.constFind(key);
    return found != m_data.apps.cend() && found->contains(tag);
}

QList<Tag> TagStore::of(const QString& packageName) const {
    const auto names = m_data.apps.value(packageKey(packageName));
    QList<Tag> result;
    std::ranges::copy_if(m_data.tags, std::back_inserter(result), [&](const Tag& tag) { return names.contains(tag.name); });
    return result;
}

int TagStore::countOf(const QString& tag, const QStringList& packageNames) const {
    return static_cast<int>(std::ranges::count_if(packageNames, [&](const QString& name) { return has(packageKey(name), tag); }));
}

bool TagStore::isFree(const QString& name, const QString& except) const {
    const auto wanted = cleaned(name);
    const auto found  = findTag(m_data.tags, wanted);
    return validName(wanted) && (found == m_data.tags.cend() || (!except.isEmpty() && found->name == except));
}

auto TagStore::read(const QString& path) -> std::expected<Data, QString> {
    QFile file(path);
    if (!file.exists()) {
        return Data{};
    }
    if (!file.open(QIODevice::ReadOnly)) {
        return std::unexpected(tr("The tags could not be read from %1: %2").arg(path, file.errorString()));
    }
    QJsonParseError parsed;
    const auto root = QJsonDocument::fromJson(file.readAll(), &parsed).object();
    if (parsed.error != QJsonParseError::NoError) {
        return std::unexpected(tr("The tags in %1 are damaged (%2). Repair or remove the file to use tags.").arg(path, parsed.errorString()));
    }
    // a later version may keep something here that saving would lose
    if (root.value("version"_L1).toInt() != kVersion || !root.value("tags"_L1).isArray() || !root.value("apps"_L1).isObject()) {
        return std::unexpected(tr("The tags in %1 are in a format this version does not know.").arg(path));
    }

    Data data;
    for (const auto entry : root.value("tags"_L1).toArray()) {
        const auto name = cleaned(entry["name"_L1].toString());
        const auto tint = cleanColor(entry["color"_L1].toString());
        if (validName(name) && findTag(data.tags, name) == data.tags.end()) {
            const auto icon = entry["icon"_L1].toString();
            data.tags.append({name, tint.isEmpty() ? palette().constLast() : tint, validIcon(icon) ? icon : QString()});
        }
    }
    const auto apps = root.value("apps"_L1).toObject();
    for (auto app = apps.begin(); app != apps.end(); ++app) {
        QStringList names;
        for (const auto entry : app.value().toArray()) {
            // spelled the way the tag is, and only tags that exist
            if (const auto tag = findTag(data.tags, cleaned(entry.toString())); tag != data.tags.end() && !names.contains(tag->name)) {
                names << tag->name;
            }
        }
        if (!names.isEmpty()) {
            data.apps.insert(app.key(), names);
        }
    }
    sortTags(data.tags);
    return data;
}

template <typename Change>
bool TagStore::edit(Change change) {
    auto data = read(m_path);
    if (!data) {
        setError(data.error());
        return false;
    }
    if (!change(*data)) {
        return false;
    }

    QJsonArray tags;
    for (const auto& tag : std::as_const(data->tags)) {
        QJsonObject entry{{u"name"_s, tag.name}, {u"color"_s, tag.color}};
        if (!tag.icon.isEmpty()) {
            entry.insert(u"icon"_s, tag.icon);
        }
        tags.append(entry);
    }
    QJsonObject apps;
    for (const auto& [key, names] : std::as_const(data->apps).asKeyValueRange()) {
        apps.insert(key, QJsonArray::fromStringList(names));
    }
    const QJsonObject root{{u"version"_s, kVersion}, {u"tags"_s, tags}, {u"apps"_s, apps}};

    QSaveFile file(m_path);
    if (!QDir().mkpath(QFileInfo(m_path).path()) || !file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(root).toJson()) < 0
        || !file.commit()) {
        setError(tr("The tags could not be saved to %1: %2").arg(m_path, file.errorString()));
        return false;
    }
    m_data = std::move(*data);
    ++m_revision;
    setError({});
    emit changed();
    return true;
}

void TagStore::setError(const QString& error) {
    if (error != m_error) {
        m_error = error;
        emit errorChanged();
    }
}

bool TagStore::create(const QString& name, const QString& color) {
    const auto wanted = cleaned(name);
    return validName(wanted) && edit([&](Data& data) {
        if (findTag(data.tags, wanted) != data.tags.end()) {
            return false;
        }
        const auto colors = palette();
        const auto tint   = cleanColor(color);
        data.tags.append({wanted, tint.isEmpty() ? colors.at(data.tags.size() % colors.size()) : tint});
        sortTags(data.tags);
        return true;
    });
}

bool TagStore::rename(const QString& name, const QString& newName) {
    const auto wanted = cleaned(newName);
    return validName(wanted) && edit([&](Data& data) {
        const auto tag   = findTag(data.tags, name);
        const auto taken = findTag(data.tags, wanted);
        if (tag == data.tags.end() || (taken != data.tags.end() && taken != tag)) {
            return false;
        }
        const auto old = std::exchange(tag->name, wanted);
        for (auto& names : data.apps) {
            std::ranges::replace(names, old, wanted);
        }
        sortTags(data.tags);
        return true;
    });
}

bool TagStore::recolor(const QString& name, const QString& color) {
    const auto tint = cleanColor(color);
    return !tint.isEmpty() && edit([&](Data& data) {
        const auto tag = findTag(data.tags, name);
        if (tag == data.tags.end()) {
            return false;
        }
        tag->color = tint;
        return true;
    });
}

bool TagStore::setIcon(const QString& name, const QString& icon) {
    return validIcon(icon) && edit([&](Data& data) {
        const auto tag = findTag(data.tags, name);
        if (tag == data.tags.end()) {
            return false;
        }
        tag->icon = icon;
        return true;
    });
}

bool TagStore::remove(const QString& name) {
    return edit([&](Data& data) {
        const auto tag = findTag(data.tags, name);
        if (tag == data.tags.end()) {
            return false;
        }
        const auto gone = tag->name;
        data.tags.erase(tag);
        data.apps.removeIf([&](std::pair<const QString&, QStringList&> app) {
            app.second.removeAll(gone);
            return app.second.isEmpty();
        });
        return true;
    });
}

bool TagStore::assign(const QString& tag, const QStringList& packageNames, bool on) {
    return !packageNames.isEmpty() && edit([&](Data& data) {
        const auto known = findTag(data.tags, tag);
        if (known == data.tags.end()) {
            return false;
        }
        for (const auto& name : packageNames) {
            const auto key = packageKey(name);
            auto names     = data.apps.value(key);
            names.removeAll(known->name);
            if (on) {
                names << known->name;
            }
            if (names.isEmpty()) {
                data.apps.remove(key);
            } else {
                data.apps.insert(key, names);
            }
        }
        return true;
    });
}
