// PS5 Themes app - a QR code for the web manager's address.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Byte mode, error correction M (a phone still reads it with 15% damaged), versions 1 to 10: up to 213 bytes,
// far more than "http://192.168.1.20:8095/#/edit/<id>" needs. The mask is the one with the lowest penalty, as
// ISO/IEC 18004 scores them.

#pragma once

#include <optional>
#include <string_view>
#include <vector>

namespace themes::qr
{

struct Code
{
    int size = 0;                 // modules a side, 21 to 57; no quiet zone
    std::vector<unsigned char> dark; // size * size, row by row: 1 is a dark module

    bool at(int x, int y) const
    {
        return dark[static_cast<std::size_t>(y * size + x)] != 0;
    }
};

// Empty when the text is longer than version 10 holds.
std::optional<Code> encode(std::string_view text);

} // namespace themes::qr
