// SPDX-License-Identifier: GPL-3.0-or-later
#include "originaldata.hpp"

#include <QtLogging>

#include <system_error>

namespace fs = std::filesystem;

namespace {

/// Copies a file or a folder, following links: the copy must not write to the original.
/// It gets its name last, so an interrupted copy does not count as done.
void copyOver(const fs::path& from, const fs::path& to, const fs::path& leaveOut = {}) {
    std::error_code error;
    if (!fs::exists(from, error) || fs::exists(fs::symlink_status(to, error))) {
        return;
    }
    auto staged = to;
    staged += ".importing";
    fs::remove_all(staged, error);
    fs::create_directories(to.parent_path(), error);
    if (fs::is_directory(from, error)) {
        fs::create_directory(staged, from, error);
        for (auto it = fs::directory_iterator(from, error); !error && it != fs::directory_iterator(); it.increment(error)) {
            const auto name = it->path().filename();
            if (name == leaveOut) {
                continue;
            }
            if (!fs::exists(*it, error)) {
                error.clear();  // a link to nothing is no reason to lose the rest
                continue;
            }
            fs::copy(it->path(), staged / name, fs::copy_options::recursive, error);
            if (error) {
                break;
            }
        }
    } else {
        fs::copy_file(from, staged, error);
    }
    if (!error) {
        fs::rename(staged, to, error);
    }
    if (error) {
        qWarning("Could not copy %s to %s: %s", from.c_str(), to.c_str(), error.message().c_str());
        fs::remove_all(staged, error);
    }
}

}  // namespace

void originaldata::copyOnce(const fs::path& config, const fs::path& data) {
    copyOver(config / "CachyOS/cachyos-pi.conf", config / "Forklift/forklift.conf");
    copyOver(config / "CachyOS/cachyos-pi", config / "Forklift/forklift");
    // the icons of the AppImages stay where the menu entries look for them
    copyOver(data / "cachyos-pi", data / "forklift", "appimage-icons");
}
