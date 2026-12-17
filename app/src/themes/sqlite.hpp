// PS5 Themes app - the console's app database, read for the home screen's two rows.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The same reading as the web manager's (web/js/lib/sqlite.js in ps5-theme): one table straight from the file's
// bytes, read-only and bounded (each page read once, so a damaged file ends the walk rather than looping).
#pragma once
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

namespace themes::sqlite
{
// A value: NULL, an integer, a real, text, or a blob (kept as bytes).
struct Blob
{
    std::string bytes;
};
using Value = std::variant<std::monostate, long long, double, std::string, Blob>;
struct Table
{
    std::vector<std::string> columns;
    std::vector<std::vector<Value>> rows;
};
// The first table whose name starts with `prefix`; empty when the bytes aren't a database with one.
std::optional<Table> table(std::string_view bytes, std::string_view prefix);

// The home screen's two rows as 13.42 orders them (Games: the first hub tile, the 12 games used last, Game Library;
// Media: All Apps, the 12 apps used last, App Library), which titles are apps, and every title's name.
struct HomeRows
{
    std::vector<std::string> games, media;
    std::set<std::string> apps;
    std::unordered_map<std::string, std::string> names;
};
HomeRows home_rows(const Table &icons);
} // namespace themes::sqlite
