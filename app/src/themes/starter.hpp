// PS5 Themes app - starting PS5 Themes (the plugin) when it isn't running.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The app carries a copy of the plugin (assets/payload/ps5-theme.elf, its SHA-256 built into the app). When nothing
// answers on 127.0.0.1:8095, it checks the copy against that SHA-256 and hands it to the console's payload loader on
// 127.0.0.1:9021, the way the plugin starts its own updates. The plugin itself makes sure only one copy runs: a copy
// sent while another is starting, or while a newer one runs, leaves it alone and exits (2.03 on).

#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace themes
{

// SHA-256 of `bytes`, as 64 lowercase hex digits.
std::string sha256_hex(std::string_view bytes);

// The version in a plugin build's marker ("PS5THEME-VERSION:2.03:" -> 203), or -1.
int payload_version(std::string_view elf);

struct Bundled
{
    std::string elf;
    int version = -1;
};

// The copy at `path` when it is whole and its SHA-256 is `sha256`; otherwise nothing, and why in `problem`.
std::optional<Bundled> read_bundled(const std::string &path, std::string_view sha256, std::string &problem);

enum class Sent : unsigned char
{
    ok,
    no_loader, // nothing takes programs on the port
    failed,    // it connected, but the copy didn't all go
};

// Hands `elf` to the payload loader on 127.0.0.1:`port`. Waits for nothing the loader says after.
Sent send_to_loader(std::string_view elf, int port = 9021);

} // namespace themes
