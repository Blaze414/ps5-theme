// PS5 Themes app - a QR code for the web manager's address.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The steps and the tables are ISO/IEC 18004's, laid out as Project Nayuki's QR Code generator does them, whose
// notice follows:
//
// Copyright (c) Project Nayuki. (MIT License)
// https://www.nayuki.io/page/qr-code-generator-library
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of
// this software and associated documentation files (the "Software"), to deal in
// the Software without restriction, including without limitation the rights to
// use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
// the Software, and to permit persons to whom the Software is furnished to do so,
// subject to the following conditions:
// - The above copyright notice and this permission notice shall be included in
//   all copies or substantial portions of the Software.
// - The Software is provided "as is", without warranty of any kind, express or
//   implied, including but not limited to the warranties of merchantability,
//   fitness for a particular purpose and noninfringement. In no event shall the
//   authors or copyright holders be liable for any claim, damages or other
//   liability, whether in an action of contract, tort or otherwise, arising from,
//   out of or in connection with the Software or the use or other dealings in the
//   Software.

#include "themes/qr.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>

namespace themes::qr
{
namespace
{

struct Blocks
{
    int ec;     // error correction bytes per block
    int count1; // blocks of the first group, and their data bytes
    int data1;
    int count2; // the second group's: one byte more each
    int data2;
};

// Error correction M, versions 1 to 10.
constexpr Blocks kBlocks[11] = {
    {},
    {10, 1, 16, 0, 0},
    {16, 1, 28, 0, 0},
    {26, 1, 44, 0, 0},
    {18, 2, 32, 0, 0},
    {24, 2, 43, 0, 0},
    {16, 4, 27, 0, 0},
    {18, 4, 31, 0, 0},
    {22, 2, 38, 2, 39},
    {22, 3, 36, 2, 37},
    {26, 4, 43, 1, 44},
};

// Where the alignment patterns' centres go, on both axes.
constexpr std::array<int, 3> kAlign[11] = {
    {}, {}, {6, 18}, {6, 22}, {6, 26}, {6, 30}, {6, 34}, {6, 22, 38}, {6, 24, 42}, {6, 26, 46}, {6, 28, 50},
};

int data_bytes(int version)
{
    const Blocks &b = kBlocks[version];
    return b.count1 * b.data1 + b.count2 * b.data2;
}

// GF(2^8) with the polynomial x^8 + x^4 + x^3 + x^2 + 1.
std::uint8_t multiply(std::uint8_t x, std::uint8_t y)
{
    int z = 0;
    for (int i = 7; i >= 0; --i)
    {
        z = (z << 1) ^ ((z >> 7) * 0x11d);
        z ^= ((y >> i) & 1) * x;
    }
    return static_cast<std::uint8_t>(z);
}

std::vector<std::uint8_t> divisor(int degree)
{
    std::vector<std::uint8_t> result(static_cast<std::size_t>(degree), 0);
    result.back() = 1;
    std::uint8_t root = 1;
    for (int i = 0; i < degree; ++i)
    {
        for (std::size_t j = 0; j < result.size(); ++j)
        {
            result[j] = multiply(result[j], root);
            if (j + 1 < result.size())
                result[j] ^= result[j + 1];
        }
        root = multiply(root, 0x02);
    }
    return result;
}

std::vector<std::uint8_t> remainder(const std::uint8_t *data, int length, const std::vector<std::uint8_t> &by)
{
    std::vector<std::uint8_t> result(by.size(), 0);
    for (int i = 0; i < length; ++i)
    {
        const std::uint8_t factor = data[i] ^ result.front();
        result.erase(result.begin());
        result.push_back(0);
        for (std::size_t j = 0; j < result.size(); ++j)
            result[j] ^= multiply(by[j], factor);
    }
    return result;
}

class Grid
{
  public:
    explicit Grid(int version) : version_(version), size_(17 + 4 * version)
    {
        const auto n = static_cast<std::size_t>(size_ * size_);
        dark_.assign(n, 0);
        fixed_.assign(n, 0);
        draw_function_patterns();
    }

    void place(const std::vector<std::uint8_t> &bytes)
    {
        std::size_t bit = 0;
        for (int right = size_ - 1; right >= 1; right -= 2)
        {
            if (right == 6)
                right = 5; // the vertical timing line is skipped
            for (int vertical = 0; vertical < size_; ++vertical)
                for (int j = 0; j < 2; ++j)
                {
                    const int x = right - j;
                    const bool upward = ((right + 1) & 2) == 0;
                    const int y = upward ? size_ - 1 - vertical : vertical;
                    if (!fixed(x, y) && bit < bytes.size() * 8)
                    {
                        set(x, y, (bytes[bit >> 3] >> (7 - (bit & 7))) & 1);
                        ++bit;
                    }
                }
        }
    }

    void mask(int m)
    {
        for (int y = 0; y < size_; ++y)
            for (int x = 0; x < size_; ++x)
            {
                bool flip = false;
                switch (m)
                {
                case 0: flip = (x + y) % 2 == 0; break;
                case 1: flip = y % 2 == 0; break;
                case 2: flip = x % 3 == 0; break;
                case 3: flip = (x + y) % 3 == 0; break;
                case 4: flip = (x / 3 + y / 2) % 2 == 0; break;
                case 5: flip = x * y % 2 + x * y % 3 == 0; break;
                case 6: flip = (x * y % 2 + x * y % 3) % 2 == 0; break;
                default: flip = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
                }
                if (flip && !fixed(x, y))
                    dark_[index(x, y)] ^= 1;
            }
    }

    void draw_format(int m)
    {
        const int data = m; // error correction M is 00
        int rest = data;
        for (int i = 0; i < 10; ++i)
            rest = (rest << 1) ^ ((rest >> 9) * 0x537);
        const int bits = ((data << 10) | rest) ^ 0x5412;
        const auto bit = [&](int i) { return ((bits >> i) & 1) != 0; };
        for (int i = 0; i <= 5; ++i)
            set_fixed(8, i, bit(i));
        set_fixed(8, 7, bit(6));
        set_fixed(8, 8, bit(7));
        set_fixed(7, 8, bit(8));
        for (int i = 9; i < 15; ++i)
            set_fixed(14 - i, 8, bit(i));
        for (int i = 0; i < 8; ++i)
            set_fixed(size_ - 1 - i, 8, bit(i));
        for (int i = 8; i < 15; ++i)
            set_fixed(8, size_ - 15 + i, bit(i));
        set_fixed(8, size_ - 8, true); // always dark
    }

    int penalty() const
    {
        int score = 0;
        for (int pass = 0; pass < 2; ++pass) // rows, then columns
            for (int a = 0; a < size_; ++a)
            {
                int run = 0;
                bool colour = false;
                for (int b = 0; b < size_; ++b)
                {
                    const bool d = pass == 0 ? at(b, a) : at(a, b);
                    if (b > 0 && d == colour)
                        ++run;
                    else
                    {
                        if (run >= 5)
                            score += 3 + run - 5;
                        run = 1;
                        colour = d;
                    }
                    // A finder-like 1:1:3:1:1 with four light modules on one side (outside counts as light).
                    if (b >= 6)
                    {
                        const auto m = [&](int k) { return pass == 0 ? at(k, a) : at(a, k); };
                        const auto light = [&](int from, int to)
                        {
                            for (int k = from; k <= to; ++k)
                                if (k >= 0 && k < size_ && m(k))
                                    return false;
                            return true;
                        };
                        const int s = b - 6;
                        if (m(s) && !m(s + 1) && m(s + 2) && m(s + 3) && m(s + 4) && !m(s + 5) && m(s + 6) &&
                            (light(s - 4, s - 1) || light(s + 7, s + 10)))
                            score += 40;
                    }
                }
                if (run >= 5)
                    score += 3 + run - 5;
            }
        int dark = 0;
        for (int y = 0; y < size_; ++y)
            for (int x = 0; x < size_; ++x)
            {
                dark += at(x, y);
                if (x + 1 < size_ && y + 1 < size_ && at(x, y) == at(x + 1, y) && at(x, y) == at(x, y + 1) &&
                    at(x, y) == at(x + 1, y + 1))
                    score += 3;
            }
        const int total = size_ * size_;
        score += ((std::abs(dark * 20 - total * 10) + total - 1) / total - 1) * 10;
        return score;
    }

    Code code() const
    {
        return {size_, dark_};
    }

  private:
    std::size_t index(int x, int y) const
    {
        return static_cast<std::size_t>(y * size_ + x);
    }
    bool at(int x, int y) const
    {
        return dark_[index(x, y)] != 0;
    }
    bool fixed(int x, int y) const
    {
        return fixed_[index(x, y)] != 0;
    }
    void set(int x, int y, bool dark)
    {
        dark_[index(x, y)] = dark ? 1 : 0;
    }
    void set_fixed(int x, int y, bool dark)
    {
        set(x, y, dark);
        fixed_[index(x, y)] = 1;
    }

    void draw_function_patterns()
    {
        for (int i = 0; i < size_; ++i)
        {
            set_fixed(6, i, i % 2 == 0);
            set_fixed(i, 6, i % 2 == 0);
        }
        for (const auto &[cx, cy] : {std::pair{3, 3}, std::pair{size_ - 4, 3}, std::pair{3, size_ - 4}})
            for (int dy = -4; dy <= 4; ++dy)
                for (int dx = -4; dx <= 4; ++dx)
                {
                    const int x = cx + dx, y = cy + dy;
                    const int d = std::max(std::abs(dx), std::abs(dy));
                    if (x >= 0 && x < size_ && y >= 0 && y < size_)
                        set_fixed(x, y, d != 2 && d != 4);
                }
        const auto &centres = kAlign[version_];
        const int count = version_ == 1 ? 0 : version_ < 7 ? 2 : 3;
        for (int i = 0; i < count; ++i)
            for (int j = 0; j < count; ++j)
            {
                if ((i == 0 && j == 0) || (i == 0 && j == count - 1) || (i == count - 1 && j == 0))
                    continue; // where the finders are
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx)
                        set_fixed(centres[i] + dx, centres[j] + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
            }
        draw_format(0); // reserves the room; drawn again with the chosen mask
        if (version_ >= 7)
        {
            int rest = version_;
            for (int i = 0; i < 12; ++i)
                rest = (rest << 1) ^ ((rest >> 11) * 0x1f25);
            const long bits = (static_cast<long>(version_) << 12) | rest;
            for (int i = 0; i < 18; ++i)
            {
                const bool d = ((bits >> i) & 1) != 0;
                const int a = size_ - 11 + i % 3, b = i / 3;
                set_fixed(a, b, d);
                set_fixed(b, a, d);
            }
        }
    }

    int version_;
    int size_;
    std::vector<unsigned char> dark_, fixed_;
};

} // namespace

std::optional<Code> encode(std::string_view text)
{
    int version = 1;
    const auto fits = [&](int v)
    {
        const int count_bits = v <= 9 ? 8 : 16;
        return 4 + count_bits + 8 * static_cast<long>(text.size()) <= 8L * data_bytes(v);
    };
    while (version <= 10 && !fits(version))
        ++version;
    if (version > 10)
        return std::nullopt;

    // The bits: byte mode, the length, the bytes, a terminator, then padding to the capacity.
    const int capacity = data_bytes(version) * 8;
    std::vector<bool> bits;
    const auto put = [&](unsigned value, int count)
    {
        for (int i = count - 1; i >= 0; --i)
            bits.push_back(((value >> i) & 1) != 0);
    };
    put(0b0100, 4);
    put(static_cast<unsigned>(text.size()), version <= 9 ? 8 : 16);
    for (const char c : text)
        put(static_cast<unsigned char>(c), 8);
    put(0, std::min(4, capacity - static_cast<int>(bits.size())));
    put(0, (8 - static_cast<int>(bits.size()) % 8) % 8);
    for (bool high = true; static_cast<int>(bits.size()) < capacity; high = !high)
        put(high ? 0xec : 0x11, 8);
    std::vector<std::uint8_t> data(bits.size() / 8, 0);
    for (std::size_t i = 0; i < bits.size(); ++i)
        data[i >> 3] = static_cast<std::uint8_t>(data[i >> 3] | (bits[i] << (7 - (i & 7))));

    // Each block's error correction, then the blocks interleaved byte by byte.
    const Blocks &b = kBlocks[version];
    const auto by = divisor(b.ec);
    std::vector<std::vector<std::uint8_t>> blocks, checks;
    for (int i = 0, at = 0; i < b.count1 + b.count2; ++i)
    {
        const int length = i < b.count1 ? b.data1 : b.data2;
        blocks.emplace_back(data.begin() + at, data.begin() + at + length);
        checks.push_back(remainder(data.data() + at, length, by));
        at += length;
    }
    std::vector<std::uint8_t> all;
    for (int i = 0; i < std::max(b.data1, b.data2); ++i)
        for (const auto &block : blocks)
            if (i < static_cast<int>(block.size()))
                all.push_back(block[static_cast<std::size_t>(i)]);
    for (int i = 0; i < b.ec; ++i)
        for (const auto &check : checks)
            all.push_back(check[static_cast<std::size_t>(i)]);

    Grid grid(version);
    grid.place(all);
    int best = 0, lowest = -1;
    for (int m = 0; m < 8; ++m)
    {
        grid.mask(m);
        grid.draw_format(m);
        const int score = grid.penalty();
        if (lowest < 0 || score < lowest)
        {
            lowest = score;
            best = m;
        }
        grid.mask(m); // undone: the mask is its own inverse
    }
    grid.mask(best);
    grid.draw_format(best);
    return grid.code();
}

} // namespace themes::qr
