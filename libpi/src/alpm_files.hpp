// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "pi/alpm.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace pi::alpm::detail {

/// Finds `name` in the `.files` database at `path`. libalpm can read these databases too,
/// but only as a whole, which takes about a gigabyte for Arch's extra.
[[nodiscard]] auto read_file_list(const std::string& path, const std::string& name) -> FileList;

/// The packages in the `.files` database at `path` that have one of `paths`, which are absolute.
[[nodiscard]] auto find_owners(const std::string& path, std::span<const std::string> paths) -> std::vector<Owner>;

/// The text of the member `name` of the archive at `path`; empty when there is none. An error
/// when it is too long to be read by a person.
[[nodiscard]] auto read_member(const std::string& path, std::string_view name) -> Result<std::string>;

}  // namespace pi::alpm::detail
