// SPDX-License-Identifier: GPL-3.0-or-later
#include "packagerelations.hpp"
#include "launcher.hpp"
#include "memory.hpp"

#include <QtConcurrent/QtConcurrentRun>

void PackageRelations::setName(const QString& name) {
    if (name == m_name) {
        return;
    }
    m_name      = name;
    m_relations = {};
    m_menuEntry.clear();
    m_list      = {};
    emit nameChanged();
    read();
    readList();
}

void PackageRelations::setRevision(int revision) {
    if (revision == m_revision) {
        return;
    }
    m_revision = revision;
    emit revisionChanged();
    // the old answer stays on screen until the new one is there
    read();
    readList();
}

void PackageRelations::setListFiles(bool listFiles) {
    if (listFiles == m_listFiles) {
        return;
    }
    m_listFiles = listFiles;
    emit listFilesChanged();
    readList();
}

void PackageRelations::componentComplete() {
    m_complete = true;
    read();
    readList();
}

void PackageRelations::read() {
    if (!m_complete || m_name.isEmpty()) {
        return;
    }
    ++m_loading;
    emit changed();
    QtConcurrent::run([name = m_name] {
        auto relations = alpmdb::relations(name);
        auto menuEntry = launcher::menuEntry(relations.files, name);
        return std::pair{std::move(relations), std::move(menuEntry)};
    }).then(this, [this, generation = ++m_generation](const std::pair<alpmdb::Relations, QString>& result) {
        releaseFreedMemory();  // the databases read for this
        --m_loading;
        if (generation == m_generation) {
            m_relations = result.first;
            m_menuEntry = result.second;
        }
        emit changed();
    });
}

void PackageRelations::readList() {
    if (!m_complete || !m_listFiles || m_name.isEmpty()) {
        return;
    }
    ++m_loading;
    emit changed();
    QtConcurrent::run(alpmdb::fileList, m_name).then(this, [this, generation = ++m_listGeneration](const alpmdb::FileList& result) {
        releaseFreedMemory();
        --m_loading;
        if (generation == m_listGeneration) {
            m_list = result;
        }
        emit changed();
    });
}
