// SPDX-License-Identifier: GPL-3.0-or-later
#include "gitprojects.hpp"
#include "appimagesource.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace gitprojects {

std::optional<QList<Project>> parse(const QByteArray& text) {
    const auto listed = QJsonDocument::fromJson(text).object().value("projects"_L1);
    if (!listed.isArray()) {
        return std::nullopt;
    }
    QList<Project> projects;
    const auto entries = listed.toArray();
    for (const auto& entry : entries) {
        Project project{
            .source      = entry["source"_L1].toString(),
            .preReleases = entry["preReleases"_L1].toBool(),
            .seen        = entry["seen"_L1].toString(),
        };
        const bool known = std::ranges::any_of(projects, [&project](const Project& other) { return sameProject(other.source, project.source); });
        if (!known && appimage::sourceFromValue(project.source)) {
            projects << std::move(project);
        }
    }
    return projects;
}

QByteArray serialize(const QList<Project>& projects) {
    QJsonArray entries;
    for (const auto& project : projects) {
        entries << QJsonObject{{u"source"_s, project.source}, {u"preReleases"_s, project.preReleases}, {u"seen"_s, project.seen}};
    }
    return QJsonDocument(QJsonObject{{u"projects"_s, entries}}).toJson();
}

bool sameProject(QStringView one, QStringView other) {
    return one.compare(other, Qt::CaseInsensitive) == 0;
}

bool isNews(QStringView seen, QStringView offered) {
    return !offered.isEmpty() && !appimage::sameRelease(seen, offered) && !appimage::olderRelease(offered, seen);
}

}  // namespace gitprojects
