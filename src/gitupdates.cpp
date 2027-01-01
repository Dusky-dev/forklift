// SPDX-License-Identifier: GPL-3.0-or-later
#include "gitupdates.hpp"
#include "appimageclient.hpp"
#include "binaryclient.hpp"
#include "cloneclient.hpp"
#include "gitclient.hpp"
#include "appimagesource.hpp"
#include "sourceclient.hpp"

#include <QFileInfo>
#include <QUrl>

#include <algorithm>
#include <utility>

using namespace Qt::StringLiterals;

namespace {

GitUpdate makeUpdate(const QString& kind, const QString& id, const QString& name) {
    const auto key = kind + u':' + id;
    const bool packaged = kind == "package"_L1 || kind == "source"_L1;
    return {.key = key, .kind = kind, .id = id, .name = name, .place = {}, .installed = {}, .release = {}, .commits = 0, .page = {}, .from = {}, .pace = packaged ? u"pacman:"_s + id : key};
}

}  // namespace

GitUpdates::GitUpdates(const Clients& clients, QObject* parent) : QObject(parent), m_clients(clients) {
    connect(&m_clients.appImages, &AppImageClient::appsChanged, this, &GitUpdates::rebuild);
    connect(&m_clients.binaries, &BinaryClient::changed, this, &GitUpdates::rebuild);
    connect(&m_clients.clones, &CloneClient::changed, this, &GitUpdates::rebuild);
    connect(&m_clients.git, &GitClient::projectsChanged, this, &GitUpdates::rebuild);

    connect(&m_clients.appImages, &AppImageClient::checkingChanged, this, &GitUpdates::onCheckingChanged);
    connect(&m_clients.binaries, &BinaryClient::checkingChanged, this, &GitUpdates::onCheckingChanged);
    connect(&m_clients.clones, &CloneClient::activityChanged, this, &GitUpdates::onCheckingChanged);
    connect(&m_clients.git, &GitClient::checkingChanged, this, &GitUpdates::onCheckingChanged);

    connect(&m_clients.appImages, &AppImageClient::busyChanged, this, &GitUpdates::nextLater);
    connect(&m_clients.binaries, &BinaryClient::fetchChanged, this, &GitUpdates::nextLater);
    connect(&m_clients.binaries, &BinaryClient::reviewChanged, this, &GitUpdates::nextLater);
    connect(&m_clients.clones, &CloneClient::activityChanged, this, &GitUpdates::nextLater);
    connect(&m_clients.git, &GitClient::fetchChanged, this, &GitUpdates::nextLater);
    connect(&m_clients.git, &GitClient::reviewChanged, this, &GitUpdates::nextLater);
    connect(&m_clients.source, &SourceClient::subjectChanged, this, &GitUpdates::nextLater);
    connect(&m_clients.source, &SourceClient::reviewChanged, this, &GitUpdates::nextLater);

    connect(&m_clients.appImages, &AppImageClient::progressChanged, this, &GitUpdates::runChanged);
    connect(&m_clients.binaries, &BinaryClient::progressChanged, this, &GitUpdates::runChanged);
    connect(&m_clients.clones, &CloneClient::progressChanged, this, &GitUpdates::runChanged);
    connect(&m_clients.git, &GitClient::progressChanged, this, &GitUpdates::runChanged);
}

void GitUpdates::setEnabled(bool enabled) {
    m_enabled = enabled;
    if (!enabled) {
        stop();
    }
    rebuild();
}

void GitUpdates::setAppImagesEnabled(bool enabled) {
    m_appImagesEnabled = enabled;
    rebuild();
}

void GitUpdates::setHeld(bool held) {
    m_held = held;
    nextLater();
}

void GitUpdates::rebuild() {
    QList<GitUpdate> items;
    // Forklift itself is listed with Git turned off too
    const auto& own = m_clients.git.own();
    bool ownTracked = false;  // its AppImage came from the project, so it is updated like any other
    const auto ownPage = own.appImage.isEmpty() ? std::nullopt : appimage::sourceFromValue(OwnRelease::SOURCE);
    for (const auto& app : m_clients.appImages.apps()) {
        const bool running = !own.appImage.isEmpty() && QFileInfo(app.path) == QFileInfo(own.appImage);
        ownTracked = ownTracked || (ownPage && app.source.compare(ownPage->page(), Qt::CaseInsensitive) == 0);
        if ((anyEnabled() || running) && !app.update.isEmpty()) {
            auto& item     = items.emplace_back(makeUpdate(u"appimage"_s, app.id, app.name));
            item.place     = app.source;
            item.installed = app.version;
            item.release   = app.update;
            item.page      = app.source;
            item.from      = app.release;
        }
    }
    if (m_enabled) {
        for (const auto& program : m_clients.binaries.tracked()) {
            // of which release one is that was linked by hand is for the user to say first
            if (!program.release.isEmpty() && !program.update.isEmpty()) {
                auto& item     = items.emplace_back(makeUpdate(u"program"_s, program.path, program.name));
                item.place     = program.location + u" · "_s + program.page;
                item.installed = program.release;
                item.release   = program.update;
                item.page      = program.page;
                item.from      = program.release;
            }
        }
        for (const auto& clone : m_clients.clones.clones()) {
            if (clone.behind > 0 && clone.ahead == 0) {
                auto& item   = items.emplace_back(makeUpdate(u"clone"_s, clone.path, clone.name));
                item.place   = clone.location + u" · "_s + clone.page;
                item.commits = clone.behind;
            }
        }
    }
    for (const auto& package : m_clients.git.packages()) {
        if ((m_enabled || m_clients.git.isOwnPackage(package.name)) && !package.update.isEmpty()) {
            auto& item     = items.emplace_back(makeUpdate(package.fromSource ? u"source"_s : u"package"_s, package.name, package.name));
            item.place     = package.page;
            item.installed = package.version;
            item.release   = package.update;
            item.page      = package.page;
            item.from      = package.release;
        }
    }
    // an AppImage that was downloaded by hand: there is nothing to replace it with here
    if (const auto newer = m_clients.git.ownAppImageUpdate(); ownPage && !ownTracked && !newer.isEmpty()) {
        auto& item     = items.emplace_back(makeUpdate(u"release"_s, appimage::releasesPage(*ownPage).toString(), u"Forklift"_s));
        item.place     = ownPage->page();
        item.installed = own.version;
        item.release   = newer;
        item.page      = item.place;
        item.from      = own.version;
    }
    if (items == m_items) {
        return;
    }
    m_items = std::move(items);
    // one that is up to date now is not ticked when its next update comes
    const bool fewer = m_chosen.removeIf([this](const QString& key) { return !std::ranges::contains(m_items, key, &GitUpdate::key); }) > 0;
    emit itemsChanged();
    if (fewer) {
        emit chosenChanged();
    }
}

void GitUpdates::choose(const QStringList& keys, bool chosen) {
    QStringList now;
    for (const auto& item : std::as_const(m_items)) {
        if (item.kind == "release"_L1) {
            continue;  // only a notice
        }
        if (keys.contains(item.key) ? chosen : m_chosen.contains(item.key)) {
            now << item.key;
        }
    }
    if (now != m_chosen) {
        m_chosen = std::move(now);
        emit chosenChanged();
    }
}

bool GitUpdates::checking() const {
    const bool own = !m_clients.git.own().version.isEmpty();
    return ((anyEnabled() || !m_clients.git.own().appImage.isEmpty()) && m_clients.appImages.checking())
        || (m_enabled && (m_clients.binaries.checking() || m_clients.clones.checking()))
        || ((m_enabled || own) && m_clients.git.checking());
}

void GitUpdates::clearErrors() {
    if (!m_clients.appImages.busy()) {
        m_clients.appImages.clearMessage();
    }
    m_clients.binaries.clearError();
    m_clients.clones.clearError();
    m_clients.git.clearError();
    m_clients.source.clearError();
}

QStringList GitUpdates::errors() const {
    QStringList errors{m_clients.appImages.error(), m_clients.binaries.error(), m_clients.clones.error(), m_clients.git.error(), m_clients.source.error()};
    errors.removeAll(QString());
    errors.removeDuplicates();
    return errors;
}

void GitUpdates::check() {
    const auto& own = m_clients.git.own();
    if ((!anyEnabled() && own.version.isEmpty()) || m_running || checking()) {
        return;
    }
    clearErrors();
    m_checkFailures.clear();
    m_failures.clear();
    emit runChanged();
    m_asked = true;
    if (anyEnabled()) {
        m_clients.appImages.checkUpdates();
    } else if (!own.appImage.isEmpty()) {
        m_clients.appImages.checkUpdates(true, own.appImage);
    }
    if (m_enabled) {
        m_clients.binaries.checkUpdates();
        m_clients.clones.checkUpdates();
    }
    if (m_enabled || !own.version.isEmpty()) {
        m_clients.git.checkUpdates();
    }
    onCheckingChanged();  // there may be nothing to ask about
}

void GitUpdates::onCheckingChanged() {
    if (m_asked && !checking()) {
        m_asked         = false;
        m_checkFailures = errors();
        for (const auto& clone : m_clients.clones.clones()) {
            if (!clone.problem.isEmpty()) {
                m_checkFailures << clone.name + u": "_s + clone.problem;
            }
        }
    }
    emit checkingChanged();
}

int GitUpdates::progress() const {
    if (!m_running) {
        return -1;
    }
    return m_clients.appImages.downloading() ? m_clients.appImages.progress()
        : m_clients.binaries.downloading()   ? m_clients.binaries.progress()
        : m_clients.git.downloading()        ? m_clients.git.progress()
                                             : m_clients.clones.progress();
}

bool GitUpdates::busy() const {
    return m_held || m_clients.appImages.busy() || !m_clients.binaries.subject().isEmpty() || !m_clients.binaries.review().file.isEmpty()
        || !m_clients.clones.subject().isEmpty() || !m_clients.git.subject().isEmpty() || !m_clients.git.review().name.isEmpty()
        || !m_clients.source.subject().isEmpty() || !m_clients.source.review().name.isEmpty();
}

void GitUpdates::updateChosen() {
    if (m_running) {
        return;
    }
    m_waiting.clear();
    for (const auto& item : std::as_const(m_items)) {
        if (m_chosen.contains(item.key)) {
            m_waiting << item;
        }
    }
    m_total    = static_cast<int>(m_waiting.size());
    m_position = 0;
    m_failures.clear();
    m_running = true;
    m_stopped = false;
    emit runChanged();
    nextLater();
}

void GitUpdates::nextLater() {
    if (m_running && !std::exchange(m_scheduled, true)) {
        QMetaObject::invokeMethod(this, &GitUpdates::next, Qt::QueuedConnection);
    }
}

void GitUpdates::next() {
    m_scheduled = false;
    if (!m_running || busy()) {
        return;
    }
    if (!m_current.key.isEmpty()) {
        for (const auto& error : errors()) {
            m_failures << m_current.name + u": "_s + error;
        }
        m_current = {};
    }
    while (!m_waiting.isEmpty()) {
        const auto update = m_waiting.takeFirst();
        ++m_position;
        // programs that came in one file are updated together, so it may be done already
        if (std::ranges::contains(m_items, update.key, &GitUpdate::key)) {
            m_current = update;
            clearErrors();
            emit runChanged();
            start(update);
            nextLater();  // it may have come to nothing at once
            return;
        }
    }
    m_running = false;
    emit runChanged();
    emit finished(m_stopped);
}

void GitUpdates::start(const GitUpdate& update) {
    if (update.kind == "appimage"_L1) {
        m_clients.appImages.update(update.id);
    } else if (update.kind == "program"_L1) {
        m_clients.binaries.update(update.id);
    } else if (update.kind == "clone"_L1) {
        m_clients.clones.update(update.id);
    } else {
        m_clients.git.fetchUpdate(update.id);
    }
}

void GitUpdates::stop() {
    if (!m_running) {
        return;
    }
    m_stopped = true;
    m_waiting.clear();
    if (m_current.kind == "appimage"_L1) {
        m_clients.appImages.cancelDownload();
    } else if (m_current.kind == "clone"_L1) {
        m_clients.clones.stop();
    } else if (!m_current.key.isEmpty()) {
        m_clients.git.cancelFetch();
        m_clients.source.stop();
        m_clients.binaries.cancelFetch();
    }
    nextLater();
}
