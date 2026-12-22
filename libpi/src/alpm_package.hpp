// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pi/error.hpp"

#include <memory>

#include <alpm.h>

namespace pi::alpm::detail {

using LoadedPackage = std::unique_ptr<alpm_pkg_t, decltype(&alpm_pkg_free)>;

/// Reads a package file with its file list. Its signature is not looked at.
[[nodiscard]] auto load(alpm_handle_t* handle, const char* path) -> Result<LoadedPackage>;

}  // namespace pi::alpm::detail
