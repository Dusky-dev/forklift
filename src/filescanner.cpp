// SPDX-License-Identifier: GPL-3.0-or-later
#include "filescanner.hpp"

#include <QtConcurrent/QtConcurrentRun>

#include <utility>

void FileScanner::start(const QString& path, const std::function<void()>& done) {
    reset();
    m_file = path;
    if (!filescan::enabled()) {
        emit changed();
        if (done) {
            done();
        }
        return;
    }
    m_stop = std::make_shared<std::atomic_bool>(false);
    emit changed();
    QtConcurrent::run([path, stop = m_stop] { return filescan::scan(path, [stop] { return stop->load(); }); })
        .then(this, [this, stop = m_stop, done](const filescan::Report& report) {
            if (stop != m_stop) {
                return;  // another one was started, or none is wanted
            }
            m_stop.reset();
            m_report = report;
            emit changed();
            if (done) {
                done();
            }
        });
}

void FileScanner::reset() {
    if (m_stop) {
        m_stop->store(true);
    }
    const bool shown = std::exchange(m_stop, nullptr) != nullptr || m_report.scanned || !m_report.note.isEmpty() || !m_file.isEmpty();
    m_report         = {};
    m_file.clear();
    if (shown) {
        emit changed();
    }
}
