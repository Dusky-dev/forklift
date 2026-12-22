// SPDX-License-Identifier: GPL-3.0-or-later
#include "gitclient.hpp"

#include "files.hpp"

#include <QDir>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <optional>

using namespace Qt::StringLiterals;
using gitprojects::Project;

namespace {

QString recordFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/cachyos-pi"_s;
}

QString recordPath() {
    return recordFolder() + u"/git-projects.json"_s;
}

/// Nothing when there is a record that cannot be read.
std::optional<QList<Project>> readRecord() {
    if (!QFileInfo::exists(recordPath())) {
        return QList<Project>();
    }
    const auto text = readCapped(recordPath(), gitprojects::MAX_RECORD_BYTES, pi::file_utils::Links::Follow);
    return text ? gitprojects::parse(*text) : std::nullopt;
}

}  // namespace

GitClient::GitClient(QObject* parent) : QObject(parent), m_checker(u"projects"_s, u"git/lastUpdateCheck"_s) {
    connect(&m_checker, &ReleaseChecker::checkingChanged, this, &GitClient::checkingChanged);
    connect(&m_checker, &ReleaseChecker::finished, this, [this](bool now, const QString& error) {
        if (now) {
            setError(error);
        }
        refresh();
    });
}

int GitClient::newsCount() const {
    return static_cast<int>(std::ranges::count_if(m_projects, &GitProject::news));
}

void GitClient::setError(const QString& error) {
    if (error != m_error) {
        m_error = error;
        emit errorChanged();
    }
}

void GitClient::clearError() {
    setError({});
}

void GitClient::change(const std::function<void(QList<Project>&)>& change) {
    QDir().mkpath(recordFolder());
    QLockFile lock(recordFolder() + u"/.git-projects.lock"_s);
    if (!lock.tryLock(2000)) {
        setError(tr("The list of projects could not be saved."));
        return;
    }
    auto projects = readRecord();
    if (!projects) {
        setError(tr("The list of projects in %1 is damaged. Repair or delete the file to go on.").arg(recordPath()));
        return;
    }
    change(*projects);
    const auto text = gitprojects::serialize(*projects);
    QSaveFile file(recordPath());
    if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size() || !file.commit()) {
        setError(tr("The list of projects could not be saved."));
        return;
    }
    clearError();
    refresh();
}

void GitClient::follow(const QString& link, bool preReleases, const QString& release) {
    const auto source = appimage::parseSource(link);
    if (!source) {
        return;
    }
    const Project added{.source = appimage::sourceValue(*source), .preReleases = preReleases, .seen = release};
    change([&added](QList<Project>& projects) {
        const auto known = std::ranges::find_if(projects, [&added](const Project& project) { return gitprojects::sameProject(project.source, added.source); });
        if (known != projects.end()) {
            *known = added;
        } else {
            projects << added;
        }
    });
}

void GitClient::unfollow(const QString& id) {
    change([&id](QList<Project>& projects) { projects.removeIf([&id](const Project& project) { return project.source == id; }); });
}

void GitClient::markSeen(const QString& id, const QString& release) {
    change([&](QList<Project>& projects) {
        for (auto& project : projects) {
            if (project.source == id) {
                project.seen = release;
            }
        }
    });
}

void GitClient::checkUpdates(bool now) {
    QList<ReleaseChecker::Question> questions;
    const auto projects = readRecord().value_or(QList<Project>());
    for (const auto& project : projects) {
        if (const auto source = appimage::sourceFromValue(project.source)) {
            questions << ReleaseChecker::Question{.source = *source, .preReleases = project.preReleases};
        }
    }
    m_checker.check(questions, now);
}

void GitClient::refresh() {
    const auto record = readRecord();
    if (!record) {
        setError(tr("The list of projects in %1 is damaged. Repair or delete the file to go on.").arg(recordPath()));
        return;
    }
    QList<GitProject> projects;
    for (const auto& project : *record) {
        const auto source = appimage::sourceFromValue(project.source);
        if (!source) {
            continue;
        }
        // what is not known yet is at least what the user has seen
        const auto* newest = m_checker.release({.source = *source, .preReleases = project.preReleases});
        projects << GitProject{
            .id          = project.source,
            .name        = source->repo,
            .page        = source->page(),
            .releases    = appimage::releasesPage(*source).toString(),
            .release     = newest != nullptr ? newest->tag : project.seen,
            .seen        = project.seen,
            .news        = newest != nullptr && gitprojects::isNews(project.seen, newest->tag),
            .preReleases = project.preReleases,
        };
    }
    std::ranges::sort(projects, [](const GitProject& a, const GitProject& b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    if (projects != m_projects) {
        m_projects = std::move(projects);
        emit projectsChanged();
    }
}
