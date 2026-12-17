// PS5 Themes app - starting PS5 Themes (the plugin) when it isn't running.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "themes/starter.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>

namespace themes
{

std::string sha256_hex(std::string_view bytes)
{
    static constexpr std::uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98,
        0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
        0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
        0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
        0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
        0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
        0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
        0xc67178f2};
    std::uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto rotr = [](std::uint32_t x, int n) { return x >> n | x << (32 - n); };
    const auto block = [&](const unsigned char *b)
    {
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = std::uint32_t{b[4 * i]} << 24 | std::uint32_t{b[4 * i + 1]} << 16 | std::uint32_t{b[4 * i + 2]} << 8 |
                   b[4 * i + 3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i - 16] + (rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
                   (rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ w[i - 2] >> 10);
        std::uint32_t a = h[0], bb = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i)
        {
            const std::uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const std::uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & bb) ^ (a & c) ^ (bb & c));
            hh = g, g = f, f = e, e = d + t1, d = c, c = bb, bb = a, a = t1 + t2;
        }
        h[0] += a, h[1] += bb, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
    };
    const auto *p = reinterpret_cast<const unsigned char *>(bytes.data());
    const std::size_t whole = bytes.size() / 64 * 64;
    for (std::size_t o = 0; o < whole; o += 64)
        block(p + o);
    std::array<unsigned char, 128> tail{};
    const std::size_t rest = bytes.size() - whole, end = rest < 56 ? 64 : 128;
    for (std::size_t i = 0; i < rest; ++i)
        tail[i] = p[whole + i];
    tail[rest] = 0x80;
    const std::uint64_t bits = static_cast<std::uint64_t>(bytes.size()) * 8;
    for (int i = 0; i < 8; ++i)
        tail[end - 1 - i] = static_cast<unsigned char>(bits >> (8 * i));
    for (std::size_t o = 0; o < end; o += 64)
        block(tail.data() + o);
    std::string out(64, '0');
    for (int i = 0; i < 8; ++i)
        std::snprintf(&out[8 * i], 9, "%08x", h[i]);
    out.resize(64);
    return out;
}

int payload_version(std::string_view elf)
{
    constexpr std::string_view kMarker = "PS5THEME-VERSION:";
    const std::size_t at = elf.find(kMarker);
    if (at == std::string_view::npos || elf.size() - at < kMarker.size() + 5)
        return -1;
    const std::string_view v = elf.substr(at + kMarker.size(), 5); // "2.03:"
    const auto digit = [](char c) { return c >= '0' && c <= '9'; };
    if (!digit(v[0]) || v[1] != '.' || !digit(v[2]) || !digit(v[3]) || v[4] != ':')
        return -1;
    return (v[0] - '0') * 100 + (v[2] - '0') * 10 + (v[3] - '0');
}

std::optional<Bundled> read_bundled(const std::string &path, std::string_view sha256, std::string &problem)
{
    std::FILE *f = std::fopen(path.c_str(), "rb");
    if (f == nullptr)
    {
        problem = "This app's copy of PS5 Themes is missing.";
        return std::nullopt;
    }
    Bundled out;
    char buffer[1 << 16];
    for (std::size_t n; (n = std::fread(buffer, 1, sizeof(buffer), f)) > 0 && out.elf.size() <= (32u << 20);)
        out.elf.append(buffer, n);
    const bool error = std::ferror(f) != 0;
    std::fclose(f);
    if (error || sha256_hex(out.elf) != sha256)
    {
        problem = "This app's copy of PS5 Themes isn't the one it was built with.";
        return std::nullopt;
    }
    out.version = payload_version(out.elf);
    return out;
}

Sent send_to_loader(std::string_view elf, int port)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return Sent::failed;
    timeval wait{3, 0};
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &wait, sizeof(wait));
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
    // A loader that hangs up part way must not end the app with SIGPIPE (the console has both; Linux the flag).
#ifdef SO_NOSIGPIPE
    const int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
    sockaddr_in to{};
    to.sin_family = AF_INET;
    to.sin_port = htons(static_cast<std::uint16_t>(port));
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (connect(fd, reinterpret_cast<const sockaddr *>(&to), sizeof(to)) != 0)
    {
        close(fd);
        return Sent::no_loader;
    }
    std::size_t done = 0;
    while (done < elf.size())
    {
        const ssize_t n = send(fd, elf.data() + done, elf.size() - done, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        done += static_cast<std::size_t>(n);
    }
    shutdown(fd, SHUT_WR);
    // The loader may keep the connection as the new copy's output: read what it says for a moment, no more.
    timeval brief{1, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &brief, sizeof(brief));
    char sink[256];
    while (recv(fd, sink, sizeof(sink), 0) > 0)
    {
    }
    close(fd);
    return done == elf.size() ? Sent::ok : Sent::failed;
}

} // namespace themes
