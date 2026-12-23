// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QLockFile>
#include <QString>

#include <memory>

/// A folder below the cache of this app that lives as long as the window it was made for.
///
/// Each window has one of its own and holds a lock for it, so that a second window does not
/// delete what the first one is working on. Whatever no running window holds is left over
/// and is removed when the next one starts.
class CacheFolder {
 public:
    explicit CacheFolder(const QString& name);
    ~CacheFolder();
    Q_DISABLE_COPY_MOVE(CacheFolder)

    const QString& path() const { return m_path; }
    /// Leaves the files where they are when the window closes. The next start removes them.
    void keep() { m_keep = true; }

    /// Deletes a folder with everything in it, folders without write permission included,
    /// which some build tools leave behind. Links are not followed.
    static void remove(const QString& path);

 private:
    QString m_path;
    std::unique_ptr<QLockFile> m_lock;
    bool m_keep = false;
};
