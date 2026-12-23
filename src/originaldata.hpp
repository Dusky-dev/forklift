// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <filesystem>

/// Forklift used the folders of the CachyOS Package Installer until it got its own name.
namespace originaldata {

/// Copies the settings, tags, themes and project records from those folders to the ones of
/// Forklift. The original may be installed too, so its own stay as they are. What Forklift
/// has already is never touched, which makes this a no-op after the first start.
/// `config` and `data` are the XDG folders of the user, such as ~/.config.
void copyOnce(const std::filesystem::path& config, const std::filesystem::path& data);

}  // namespace originaldata
