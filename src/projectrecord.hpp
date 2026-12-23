// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "gitprojects.hpp"

#include <expected>
#include <functional>
#include <optional>

/// The file of the user that gitprojects::Record is kept in.
namespace projectrecord {

/// Nothing when there is a record that cannot be read.
std::optional<gitprojects::Record> read();

/// What to tell the user about such a record.
QString damaged();

/// Applies `change` to the record on disk, which is read again first, so that two windows do
/// not undo each other's work. Why it could not be saved otherwise.
std::expected<void, QString> change(const std::function<void(gitprojects::Record&)>& change);

}  // namespace projectrecord
