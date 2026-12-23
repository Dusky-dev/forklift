// SPDX-License-Identifier: GPL-3.0-or-later
#include "cachefolder.hpp"

#include <QDir>
#include <QStandardPaths>
#include <QUuid>

#include <filesystem>
#include <system_error>

using namespace Qt::StringLiterals;

CacheFolder::CacheFolder(const QString& name) {
    const auto base = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + u'/' + name;
    QDir().mkpath(base);
    for (const auto& entry : QDir(base).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot)) {
        const auto path = base + u'/' + entry;
        QLockFile lock(path + u".lock"_s);
        lock.setStaleLockTime(0);  // only a lock whose process is gone counts as stale
        if (lock.tryLock(0)) {
            remove(path);
            lock.unlock();
        }
    }
    m_path = base + u'/' + QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_lock = std::make_unique<QLockFile>(m_path + u".lock"_s);
    m_lock->setStaleLockTime(0);
    m_lock->tryLock(0);
    QDir().mkpath(m_path);
}

CacheFolder::~CacheFolder() {
    if (!m_keep) {
        remove(m_path);
    }
}

void CacheFolder::remove(const QString& path) {
    namespace fs = std::filesystem;
    const fs::path root = path.toStdString();
    std::error_code error;
    if (fs::symlink_status(root, error).type() != fs::file_type::directory) {
        fs::remove(root, error);
        return;
    }
    fs::permissions(root, fs::perms::owner_all, fs::perm_options::add, error);
    for (auto it = fs::recursive_directory_iterator(root, error); !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
        // before the iterator steps into it
        if (std::error_code failed; it->symlink_status(failed).type() == fs::file_type::directory) {
            fs::permissions(it->path(), fs::perms::owner_all, fs::perm_options::add, failed);
        }
    }
    fs::remove_all(root, error);
}
