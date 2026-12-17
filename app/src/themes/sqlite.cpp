// PS5 Themes app - the console's app database, read for the home screen's two rows.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "themes/sqlite.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>

namespace themes::sqlite
{
namespace
{

// The file's format: page 1 holds the schema (each table's root page); a table is a b-tree whose leaf pages hold its
// rows, and a row too large for its page goes on in overflow pages. Without exceptions (the console's build has
// none): the first thing out of place marks the reader bad, every read after it gives nothing, and walks stop.
class Reader
{
  public:
    explicit Reader(std::string_view bytes) : b_(reinterpret_cast<const std::uint8_t *>(bytes.data())), n_(bytes.size())
    {
        if (n_ < 100 || std::memcmp(b_, "SQLite format 3\0", 16) != 0)
        {
            bad_ = true;
            return;
        }
        size_ = be(16, 2);
        if (size_ == 1)
            size_ = 65536;
        bad_ = size_ < 512 || (size_ & (size_ - 1)) != 0;
        usable_ = size_ - b_[20];
        count_ = bad_ ? 0 : n_ / size_;
    }
    bool bad() const
    {
        return bad_;
    }

    template <typename Visit> void walk(std::uint64_t root, Visit visit) const
    {
        std::vector<bool> seen(count_ + 1, false);
        std::vector<std::uint64_t> stack{root};
        while (!stack.empty() && !bad_)
        {
            const std::uint64_t n = stack.back();
            stack.pop_back();
            const std::size_t at = page(n);
            if (bad_ || seen[n])
                continue;
            seen[n] = true;
            const std::size_t h = at + (n == 1 ? 100 : 0);
            const int type = byte(h);
            const std::size_t cells = be(h + 3, 2);
            if (type == 0x0d)
                for (std::size_t i = 0; i < cells && !bad_; ++i)
                {
                    std::vector<Value> row = record(payload(at + be(h + 8 + 2 * i, 2)));
                    if (!bad_)
                        visit(std::move(row));
                }
            else if (type == 0x05)
            {
                stack.push_back(be(h + 8, 4));
                for (std::size_t i = 0; i < cells && !bad_; ++i)
                    stack.push_back(be(at + be(h + 12 + 2 * i, 2), 4));
            }
            else
                bad_ = true; // a page that isn't a table's
        }
    }

  private:
    std::uint8_t byte(std::size_t p) const
    {
        if (p >= n_)
            return bad_ = true, 0;
        return b_[p];
    }
    std::uint64_t be(std::size_t p, int len) const
    {
        std::uint64_t v = 0;
        for (int i = 0; i < len; ++i)
            v = v << 8 | byte(p + i);
        return v;
    }
    std::size_t page(std::uint64_t n) const
    {
        if (n < 1 || n > count_)
            return bad_ = true, 0;
        return static_cast<std::size_t>(n - 1) * size_;
    }
    std::uint64_t varint(std::string_view b, std::size_t &p) const
    {
        std::uint64_t v = 0;
        for (int i = 0; i < 8; ++i, ++p)
        {
            if (p >= b.size())
                return bad_ = true, 0;
            const auto c = static_cast<std::uint8_t>(b[p]);
            v = v << 7 | (c & 0x7f);
            if (c < 0x80)
                return ++p, v;
        }
        if (p >= b.size())
            return bad_ = true, 0;
        return v << 8 | static_cast<std::uint8_t>(b[p++]);
    }
    std::string_view slice(std::size_t from, std::size_t len) const
    {
        if (from > n_ || len > n_ - from)
            return bad_ = true, std::string_view();
        return {reinterpret_cast<const char *>(b_) + from, len};
    }
    // A cell's row, put together from its page and any overflow pages.
    std::string payload(std::size_t p) const
    {
        const std::string_view all(reinterpret_cast<const char *>(b_), n_);
        const std::uint64_t n = varint(all, p);
        varint(all, p); // (the row's id)
        const std::uint64_t max = usable_ - 35;
        if (n <= max)
            return std::string(slice(p, n));
        const std::uint64_t min = (usable_ - 12) * 32 / 255 - 23, k = min + (n - min) % (usable_ - 4);
        const std::uint64_t here = k <= max ? k : min;
        std::string out(slice(p, here));
        std::uint64_t next = be(p + here, 4), hops = 0;
        while (!bad_ && out.size() < n && next != 0 && hops++ < count_)
        {
            const std::size_t at = page(next);
            out += slice(at + 4, std::min<std::uint64_t>(n - out.size(), usable_ - 4));
            next = be(at, 4);
        }
        return out;
    }
    std::vector<Value> record(const std::string &b) const
    {
        std::vector<Value> out;
        std::size_t p = 0;
        const std::uint64_t end = varint(b, p);
        std::uint64_t body = end;
        static constexpr int kLengths[12] = {0, 1, 2, 3, 4, 6, 8, 8, 0, 0, 0, 0};
        while (p < end && !bad_)
        {
            const std::uint64_t t = varint(b, p);
            const std::uint64_t len = t >= 12 ? (t - 12) >> 1 : kLengths[t];
            if (bad_ || body > b.size() || len > b.size() - body)
                return bad_ = true, out;
            const auto *at = reinterpret_cast<const std::uint8_t *>(b.data() + body);
            if (t >= 1 && t <= 6)
            {
                std::uint64_t v = 0;
                for (std::uint64_t i = 0; i < len; ++i)
                    v = v << 8 | at[i];
                if (len < 8 && (at[0] & 0x80))
                    v -= std::uint64_t{1} << (8 * len);
                out.emplace_back(static_cast<long long>(v));
            }
            else if (t == 7)
            {
                std::uint64_t v = 0;
                for (int i = 0; i < 8; ++i)
                    v = v << 8 | at[i];
                double d;
                std::memcpy(&d, &v, sizeof(d));
                out.emplace_back(d);
            }
            else if (t == 8 || t == 9)
                out.emplace_back(static_cast<long long>(t - 8));
            else if (t >= 13 && t % 2)
                out.emplace_back(std::string(b, body, len));
            else if (t >= 12)
                out.emplace_back(Blob{std::string(b, body, len)});
            else
                out.emplace_back(std::monostate{});
            body += len;
        }
        return out;
    }

    const std::uint8_t *b_;
    std::size_t n_, count_ = 0;
    std::uint64_t size_ = 0, usable_ = 0;
    mutable bool bad_ = false;
};

const std::string *text(const Value &v)
{
    return std::get_if<std::string>(&v);
}

} // namespace

std::optional<Table> table(std::string_view bytes, std::string_view prefix)
{
    {
        const Reader reader(bytes);
        if (reader.bad())
            return std::nullopt;
        std::uint64_t root = 0;
        std::string sql;
        reader.walk(1, [&](const std::vector<Value> &r) {
            if (root == 0 && r.size() >= 5 && text(r[0]) && *text(r[0]) == "table" && text(r[1]) &&
                text(r[1])->starts_with(prefix) && std::holds_alternative<long long>(r[3]))
            {
                root = static_cast<std::uint64_t>(std::get<long long>(r[3]));
                sql = text(r[4]) ? *text(r[4]) : std::string();
            }
        });
        if (reader.bad() || root == 0)
            return std::nullopt;
        Table out;
        const std::size_t open = sql.find('('), close = sql.rfind(')');
        std::vector<std::string> parts(1);
        int depth = 0;
        if (open != std::string::npos && close != std::string::npos && close > open)
            for (const char ch : std::string_view(sql).substr(open + 1, close - open - 1))
            {
                depth += ch == '(' ? 1 : ch == ')' ? -1 : 0;
                if (ch == ',' && depth == 0)
                    parts.emplace_back();
                else
                    parts.back() += ch;
            }
        for (const std::string &part : parts)
        {
            const std::size_t from = part.find_first_not_of(" \t\r\n");
            if (from == std::string::npos)
                continue;
            std::string word = part.substr(from, part.find_first_of(" \t\r\n", from) - from);
            std::string upper = word;
            std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return std::toupper(c); });
            if (upper == "PRIMARY" || upper == "UNIQUE" || upper == "CHECK" || upper == "FOREIGN" ||
                upper == "CONSTRAINT")
                continue;
            if (!word.empty() && (word.front() == '"' || word.front() == '`' || word.front() == '['))
                word.erase(0, 1);
            if (!word.empty() && (word.back() == '"' || word.back() == '`' || word.back() == ']'))
                word.pop_back();
            out.columns.push_back(std::move(word));
        }
        reader.walk(root, [&](std::vector<Value> r) { out.rows.push_back(std::move(r)); });
        if (reader.bad())
            return std::nullopt;
        return out;
    }
}

HomeRows home_rows(const Table &icons)
{
    const auto col = [&](std::string_view name) {
        const auto it = std::find(icons.columns.begin(), icons.columns.end(), name);
        return it == icons.columns.end() ? -1 : static_cast<int>(it - icons.columns.begin());
    };
    const int id = col("titleId"), name = col("titleName"), last = col("lastAccessIndex"), where = col("dispLocation"),
              shown = col("visible");
    const auto number = [](const std::vector<Value> &r, int i) -> double {
        if (i < 0 || i >= static_cast<int>(r.size()))
            return 0;
        if (const auto *v = std::get_if<long long>(&r[i]))
            return static_cast<double>(*v);
        if (const auto *v = std::get_if<double>(&r[i]))
            return *v;
        return 0;
    };
    struct Item
    {
        std::string id, name;
        double last;
        int where;
    };
    std::vector<Item> items;
    for (const auto &r : icons.rows)
    {
        const std::string *t = id >= 0 && id < static_cast<int>(r.size()) ? text(r[id]) : nullptr;
        if (t == nullptr || t->size() != 9 ||
            !std::all_of(t->begin(), t->begin() + 4, [](char c) { return c >= 'A' && c <= 'Z'; }) ||
            !std::all_of(t->begin() + 4, t->end(), [](char c) { return c >= '0' && c <= '9'; }))
            continue;
        // (visible: hidden only when it is 0; a missing value shows)
        if (shown >= 0 && shown < static_cast<int>(r.size()) && std::holds_alternative<long long>(r[shown]) &&
            std::get<long long>(r[shown]) == 0)
            continue;
        const std::string *n = name >= 0 && name < static_cast<int>(r.size()) ? text(r[name]) : nullptr;
        items.push_back({*t, n ? *n : std::string(), number(r, last), static_cast<int>(number(r, where))});
    }
    const auto recent = [&](std::initializer_list<int> places) {
        std::vector<const Item *> chosen;
        for (const Item &x : items)
            if (std::find(places.begin(), places.end(), x.where) != places.end())
                chosen.push_back(&x);
        std::stable_sort(chosen.begin(), chosen.end(), [](const Item *a, const Item *b) { return a->last > b->last; });
        std::vector<std::string> out;
        for (std::size_t i = 0; i < chosen.size() && i < 12; ++i)
            out.push_back(chosen[i]->id);
        return out;
    };
    HomeRows rows;
    const bool welcome = std::any_of(items.begin(), items.end(), [](const Item &x) { return x.id == "NPXS40063"; });
    rows.games.push_back(welcome ? "NPXS40063" : "NPXS40047");
    for (std::string &t : recent({138, 154}))
        rows.games.push_back(std::move(t));
    rows.games.push_back("NPXS40071");
    rows.media.push_back("NPXS40056");
    for (std::string &t : recent({188}))
        rows.media.push_back(std::move(t));
    rows.media.push_back("NPXS40139");
    for (const Item &x : items)
    {
        if (x.where == 188)
            rows.apps.insert(x.id);
        rows.names[x.id] = x.name;
    }
    return rows;
}

} // namespace themes::sqlite
