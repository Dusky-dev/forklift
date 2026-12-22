// SPDX-License-Identifier: GPL-3.0-or-later
#include "packagerelations.hpp"
#include "memory.hpp"

#include <QtConcurrent/QtConcurrentRun>

void PackageRelations::setName(const QString& name) {
    if (name == m_name) {
        return;
    }
    m_name      = name;
    m_relations = {};
    emit nameChanged();
    read();
}

void PackageRelations::setRevision(int revision) {
    if (revision == m_revision) {
        return;
    }
    m_revision = revision;
    emit revisionChanged();
    // the old answer stays on screen until the new one is there
    read();
}

void PackageRelations::componentComplete() {
    m_complete = true;
    read();
}

void PackageRelations::read() {
    if (!m_complete || m_name.isEmpty()) {
        return;
    }
    m_loading = true;
    emit changed();
    QtConcurrent::run(alpmdb::relations, m_name).then(this, [this, generation = ++m_generation](const alpmdb::Relations& result) {
        releaseFreedMemory();  // the databases read for this
        if (generation != m_generation) {
            return;
        }
        m_relations = result;
        m_loading   = false;
        emit changed();
    });
}
