// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pi/alpm.hpp"

#include <string>

namespace pi::alpm::detail {

/// Finds `name` in the `.files` database at `path`. libalpm can read these databases too,
/// but only as a whole, which takes about a gigabyte for Arch's extra.
[[nodiscard]] auto read_file_list(const std::string& path, const std::string& name) -> FileList;

}  // namespace pi::alpm::detail
