// PS5 Themes app - a small JSON reader for the plugin's answers.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The app reads one kind of document, the plugin's own, so this is a reader, not a library: it builds a tree,
// refuses anything malformed or too deep, and never calls the C library's number parsing (the console's
// strtod made jansson assert in Streambert).

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace themes::json
{

struct Member;

struct Value
{
    enum class Type : unsigned char
    {
        null,
        boolean,
        number,
        string,
        array,
        object,
    };

    Type type = Type::null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Value> items;                            // an array's
    std::vector<Member> members; // an object's, in document order (not std::pair: clang with libstdc++ refuses
                                 // a pair of a type that is still being defined)

    // A member of an object; nullptr when this isn't an object or has no such member.
    const Value *get(std::string_view key) const;
    // A member's value when it has that type, else the fallback.
    std::string_view text(std::string_view key, std::string_view fallback = {}) const;
    long long integer(std::string_view key, long long fallback) const;
    bool flag(std::string_view key, bool fallback) const;
};
struct Member
{
    std::string key;
    Value value;
};


// The whole text must be one value (white space around it is allowed). Empty on any error.
std::optional<Value> parse(std::string_view text);

} // namespace themes::json
