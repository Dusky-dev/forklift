// SPDX-License-Identifier: GPL-3.0-or-later
#include "alpm_files.hpp"

#include <cstddef>  // for size_t

#include <array>        // for array
#include <memory>       // for unique_ptr
#include <ranges>       // for views::split
#include <string_view>  // for string_view

#include <archive.h>
#include <archive_entry.h>

namespace {

/// The version in the entry directory "<name>-<version>-<release>", empty when it is another package's.
auto version_of(std::string_view directory, std::string_view name) noexcept -> std::string_view {
    const auto release = directory.rfind('-');
    if (release == std::string_view::npos || release == 0) {
        return {};
    }
    const auto version = directory.rfind('-', release - 1);
    if (version == std::string_view::npos || directory.substr(0, version) != name) {
        return {};
    }
    return directory.substr(version + 1);
}

auto read_data(archive* reader) -> std::string {
    std::string text;
    std::array<char, 16384> buffer{};
    la_ssize_t got{};
    while ((got = archive_read_data(reader, buffer.data(), buffer.size())) > 0) {
        text.append(buffer.data(), static_cast<std::size_t>(got));
    }
    return got < 0 ? std::string{} : text;
}

}  // namespace

namespace pi::alpm::detail {

auto read_file_list(const std::string& path, const std::string& name) -> FileList {
    const std::unique_ptr<archive, decltype(&archive_read_free)> reader{archive_read_new(), &archive_read_free};
    archive_read_support_filter_all(reader.get());
    archive_read_support_format_all(reader.get());
    if (archive_read_open_filename(reader.get(), path.c_str(), 65536) != ARCHIVE_OK) {
        return {};
    }

    FileList result{.downloaded = true, .version = {}, .files = {}};
    archive_entry* entry{};
    while (archive_read_next_header(reader.get(), &entry) == ARCHIVE_OK) {
        const std::string_view member = archive_entry_pathname(entry);
        const auto slash              = member.find('/');
        if (slash == std::string_view::npos || member.substr(slash + 1) != "files") {
            continue;
        }
        const auto version = version_of(member.substr(0, slash), name);
        if (version.empty()) {
            continue;
        }
        result.version = version;

        // "%FILES%", one path per line, then an empty line before any other section
        const auto text = read_data(reader.get());
        bool listing    = false;
        for (const auto part : text | std::views::split('\n')) {
            const std::string_view line{part};
            if (line == "%FILES%") {
                listing = true;
            } else if (line.empty()) {
                listing = false;
            } else if (listing) {
                result.files.emplace_back(std::string{"/"} + std::string{line});
            }
        }
        break;
    }
    return result;
}

auto find_owners(const std::string& path, std::span<const std::string> paths) -> std::vector<Owner> {
    const std::unique_ptr<archive, decltype(&archive_read_free)> reader{archive_read_new(), &archive_read_free};
    archive_read_support_filter_all(reader.get());
    archive_read_support_format_all(reader.get());
    if (archive_read_open_filename(reader.get(), path.c_str(), 65536) != ARCHIVE_OK) {
        return {};
    }
    std::vector<Owner> owners;
    archive_entry* entry{};
    while (archive_read_next_header(reader.get(), &entry) == ARCHIVE_OK) {
        const std::string_view member = archive_entry_pathname(entry);
        const auto slash              = member.find('/');
        if (slash == std::string_view::npos || member.substr(slash + 1) != "files") {
            continue;
        }
        const auto directory = member.substr(0, slash);
        const auto release   = directory.rfind('-');
        const auto version   = release == std::string_view::npos || release == 0 ? release : directory.rfind('-', release - 1);
        if (version == std::string_view::npos) {
            continue;
        }
        const std::string name{directory.substr(0, version)};
        const auto text = read_data(reader.get());
        for (const auto& wanted : paths) {
            // the lists have no leading slash, and a line for each file
            if (text.contains('\n' + wanted.substr(1) + '\n')) {
                owners.emplace_back(wanted, name);
            }
        }
    }
    return owners;
}

auto read_member(const std::string& path, std::string_view name) -> Result<std::string> {
    constexpr la_int64_t kMaxSize = 1024 * 1024;

    const std::unique_ptr<archive, decltype(&archive_read_free)> reader{archive_read_new(), &archive_read_free};
    archive_read_support_filter_all(reader.get());
    archive_read_support_format_all(reader.get());
    if (archive_read_open_filename(reader.get(), path.c_str(), 65536) != ARCHIVE_OK) {
        return make_error(ErrorCode::FileIo, "cannot open the package file");
    }
    archive_entry* entry{};
    int status{};
    while ((status = archive_read_next_header(reader.get(), &entry)) == ARCHIVE_OK || status == ARCHIVE_WARN) {
        const auto member = utils::view_or_empty(archive_entry_pathname(entry));
        if (member != name) {
            continue;
        }
        // anything but a plain file would show one text here and run another one later
        if (archive_entry_filetype(entry) != AE_IFREG || archive_entry_hardlink(entry) != nullptr || archive_entry_size(entry) > kMaxSize) {
            return make_error(ErrorCode::Unsupported, "the install script cannot be shown");
        }
        std::string text(static_cast<std::size_t>(archive_entry_size(entry)), '\0');
        if (archive_read_data(reader.get(), text.data(), text.size()) != static_cast<la_ssize_t>(text.size())) {
            return make_error(ErrorCode::ParseError, "the package file is damaged");
        }
        return text;
    }
    if (status != ARCHIVE_EOF) {
        return make_error(ErrorCode::ParseError, "the package file is damaged");
    }
    return std::string{};
}

}  // namespace pi::alpm::detail
