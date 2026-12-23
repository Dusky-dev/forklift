// SPDX-License-Identifier: GPL-3.0-or-later
#include "gitprojects.hpp"
#include "appimagesource.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace gitprojects {

std::optional<Record> parse(const QByteArray& text) {
    const auto object = QJsonDocument::fromJson(text).object();
    const auto listed = object.value("projects"_L1);
    // a record from before packages were kept has none
    const auto kept = object.value("packages"_L1);
    const auto placed = object.value("binaries"_L1);
    const auto cloned = object.value("clones"_L1);
    if (!listed.isArray() || (!kept.isUndefined() && !kept.isArray()) || (!placed.isUndefined() && !placed.isArray())
        || (!cloned.isUndefined() && !cloned.isArray())) {
        return std::nullopt;
    }
    Record record;
    const auto entries = listed.toArray();
    for (const auto& entry : entries) {
        Project project{
            .source      = entry["source"_L1].toString(),
            .preReleases = entry["preReleases"_L1].toBool(),
            .seen        = entry["seen"_L1].toString(),
        };
        const bool known = std::ranges::any_of(record.projects, [&project](const Project& other) { return sameProject(other.source, project.source); });
        if (!known && appimage::sourceFromValue(project.source)) {
            record.projects << std::move(project);
        }
    }
    const auto packages = kept.toArray();
    for (const auto& entry : packages) {
        Package package{
            .name        = entry["name"_L1].toString(),
            .version     = entry["version"_L1].toString(),
            .source      = entry["source"_L1].toString(),
            .preReleases = entry["preReleases"_L1].toBool(),
            .release     = entry["release"_L1].toString(),
            .asset       = entry["asset"_L1].toInteger(),
            .variant     = entry["variant"_L1].toString(),
            .recipe      = entry["recipe"_L1].toString(),
        };
        const auto programs = entry["programs"_L1].toArray();
        for (const auto& program : programs) {
            package.programs << Package::Program{.name = program["name"_L1].toString(), .program = program["program"_L1].toString()};
        }
        if (!package.name.isEmpty() && !package.version.isEmpty() && appimage::sourceFromValue(package.source)
            && !std::ranges::contains(record.packages, package.name, &Package::name)) {
            record.packages << std::move(package);
        }
    }
    const auto binaries = placed.toArray();
    for (const auto& entry : binaries) {
        Binary binary{
            .path        = entry["path"_L1].toString(),
            .program     = entry["program"_L1].toString(),
            .source      = entry["source"_L1].toString(),
            .preReleases = entry["preReleases"_L1].toBool(),
            .release     = entry["release"_L1].toString(),
            .asset       = entry["asset"_L1].toInteger(),
            .variant     = entry["variant"_L1].toString(),
            .stamp       = entry["stamp"_L1].toString(),
        };
        if (binary.path.startsWith(u'/') && appimage::sourceFromValue(binary.source) && !std::ranges::contains(record.binaries, binary.path, &Binary::path)) {
            record.binaries << std::move(binary);
        }
    }
    const auto clones = cloned.toArray();
    for (const auto& entry : clones) {
        Clone clone{.path = entry["path"_L1].toString(), .url = entry["url"_L1].toString(), .made = entry["made"_L1].toBool()};
        if (clone.path.startsWith(u'/') && !std::ranges::contains(record.clones, clone.path, &Clone::path)) {
            record.clones << std::move(clone);
        }
    }
    return record;
}

QByteArray serialize(const Record& record) {
    QJsonArray projects;
    for (const auto& project : record.projects) {
        projects << QJsonObject{{u"source"_s, project.source}, {u"preReleases"_s, project.preReleases}, {u"seen"_s, project.seen}};
    }
    QJsonArray packages;
    for (const auto& package : record.packages) {
        QJsonObject entry{{u"name"_s, package.name}, {u"version"_s, package.version}, {u"source"_s, package.source},
            {u"preReleases"_s, package.preReleases}, {u"release"_s, package.release}, {u"asset"_s, package.asset}, {u"variant"_s, package.variant}};
        if (!package.recipe.isEmpty()) {
            entry.insert(u"recipe"_s, package.recipe);
        }
        if (!package.programs.isEmpty()) {
            QJsonArray programs;
            for (const auto& program : package.programs) {
                programs << QJsonObject{{u"name"_s, program.name}, {u"program"_s, program.program}};
            }
            entry.insert(u"programs"_s, programs);
        }
        packages << entry;
    }
    QJsonArray binaries;
    for (const auto& binary : record.binaries) {
        binaries << QJsonObject{{u"path"_s, binary.path}, {u"program"_s, binary.program}, {u"source"_s, binary.source}, {u"preReleases"_s, binary.preReleases},
            {u"release"_s, binary.release}, {u"asset"_s, binary.asset}, {u"variant"_s, binary.variant}, {u"stamp"_s, binary.stamp}};
    }
    QJsonArray clones;
    for (const auto& clone : record.clones) {
        clones << QJsonObject{{u"path"_s, clone.path}, {u"url"_s, clone.url}, {u"made"_s, clone.made}};
    }
    return QJsonDocument(QJsonObject{{u"projects"_s, projects}, {u"packages"_s, packages}, {u"binaries"_s, binaries}, {u"clones"_s, clones}}).toJson();
}

bool sameProject(QStringView one, QStringView other) {
    return one.compare(other, Qt::CaseInsensitive) == 0;
}

bool isNews(QStringView seen, QStringView offered) {
    return !offered.isEmpty() && !appimage::sameRelease(seen, offered) && !appimage::olderRelease(offered, seen);
}

}  // namespace gitprojects
