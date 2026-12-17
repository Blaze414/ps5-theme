// PS5 Themes app - a small JSON reader for the plugin's answers.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "themes/json.hpp"

namespace themes::json
{
namespace
{

constexpr int kMaxDepth = 32;

struct Reader
{
    std::string_view text;
    std::size_t at = 0;
    int depth = 0;

    bool done() const { return at >= text.size(); }
    char peek() const { return done() ? '\0' : text[at]; }

    void blanks()
    {
        while (!done() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r'))
            ++at;
    }

    bool word(std::string_view w)
    {
        if (text.substr(at, w.size()) != w)
            return false;
        at += w.size();
        return true;
    }

    static int hex(char c)
    {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        return -1;
    }

    bool code_unit(unsigned *out)
    {
        if (at + 4 > text.size())
            return false;
        unsigned v = 0;
        for (int i = 0; i < 4; ++i)
        {
            const int h = hex(text[at++]);
            if (h < 0)
                return false;
            v = v * 16 + static_cast<unsigned>(h);
        }
        *out = v;
        return true;
    }

    static void utf8(unsigned cp, std::string *out)
    {
        if (cp < 0x80)
            out->push_back(static_cast<char>(cp));
        else if (cp < 0x800)
        {
            out->push_back(static_cast<char>(0xc0 | (cp >> 6)));
            out->push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        }
        else if (cp < 0x10000)
        {
            out->push_back(static_cast<char>(0xe0 | (cp >> 12)));
            out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out->push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        }
        else
        {
            out->push_back(static_cast<char>(0xf0 | (cp >> 18)));
            out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
            out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
            out->push_back(static_cast<char>(0x80 | (cp & 0x3f)));
        }
    }

    bool string(std::string *out)
    {
        if (peek() != '"')
            return false;
        ++at;
        for (;;)
        {
            if (done())
                return false;
            const char c = text[at++];
            if (c == '"')
                return true;
            if (static_cast<unsigned char>(c) < 0x20)
                return false; // control characters must be escaped
            if (c != '\\')
            {
                out->push_back(c);
                continue;
            }
            if (done())
                return false;
            const char e = text[at++];
            switch (e)
            {
            case '"': out->push_back('"'); break;
            case '\\': out->push_back('\\'); break;
            case '/': out->push_back('/'); break;
            case 'b': out->push_back('\b'); break;
            case 'f': out->push_back('\f'); break;
            case 'n': out->push_back('\n'); break;
            case 'r': out->push_back('\r'); break;
            case 't': out->push_back('\t'); break;
            case 'u':
            {
                unsigned cp = 0;
                if (!code_unit(&cp))
                    return false;
                if (cp >= 0xdc00 && cp <= 0xdfff)
                    return false; // a low surrogate on its own
                if (cp >= 0xd800 && cp <= 0xdbff)
                {
                    unsigned low = 0;
                    if (!word("\\u") || !code_unit(&low) || low < 0xdc00 || low > 0xdfff)
                        return false;
                    cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                }
                utf8(cp, out);
                break;
            }
            default:
                return false;
            }
        }
    }

    static bool digit(char c) { return c >= '0' && c <= '9'; }

    bool number(double *out)
    {
        const bool negative = peek() == '-';
        if (negative)
            ++at;
        if (!digit(peek()))
            return false;
        double v = 0.0;
        if (peek() == '0')
            ++at; // no leading zeros
        else
            while (digit(peek()))
                v = v * 10.0 + (text[at++] - '0');
        if (peek() == '.')
        {
            ++at;
            if (!digit(peek()))
                return false;
            double scale = 0.1;
            while (digit(peek()))
            {
                v += (text[at++] - '0') * scale;
                scale *= 0.1;
            }
        }
        if (peek() == 'e' || peek() == 'E')
        {
            ++at;
            bool down = false;
            if (peek() == '+' || peek() == '-')
                down = text[at++] == '-';
            if (!digit(peek()))
                return false;
            int e = 0;
            while (digit(peek()))
                e = e < 400 ? e * 10 + (text[at++] - '0') : (++at, e); // past 400 it is already out of range
            for (int i = 0; i < e && i < 400; ++i)
                v = down ? v / 10.0 : v * 10.0;
        }
        *out = negative ? -v : v;
        return true;
    }

    bool value(Value *out)
    {
        blanks();
        const char c = peek();
        if (c == '{' || c == '[')
        {
            if (++depth > kMaxDepth)
                return false;
            ++at;
            const bool object = c == '{';
            out->type = object ? Value::Type::object : Value::Type::array;
            blanks();
            if (peek() == (object ? '}' : ']'))
            {
                ++at;
                --depth;
                return true;
            }
            for (;;)
            {
                if (object)
                {
                    blanks();
                    std::string key;
                    if (!string(&key))
                        return false;
                    blanks();
                    if (peek() != ':')
                        return false;
                    ++at;
                    Value member;
                    if (!value(&member))
                        return false;
                    out->members.push_back({std::move(key), std::move(member)});
                }
                else
                {
                    Value item;
                    if (!value(&item))
                        return false;
                    out->items.push_back(std::move(item));
                }
                blanks();
                if (peek() == ',')
                {
                    ++at;
                    continue;
                }
                if (peek() != (object ? '}' : ']'))
                    return false;
                ++at;
                --depth;
                return true;
            }
        }
        if (c == '"')
        {
            out->type = Value::Type::string;
            return string(&out->string);
        }
        if (c == 't' || c == 'f')
        {
            out->type = Value::Type::boolean;
            out->boolean = c == 't';
            return word(c == 't' ? "true" : "false");
        }
        if (c == 'n')
        {
            out->type = Value::Type::null;
            return word("null");
        }
        out->type = Value::Type::number;
        return number(&out->number);
    }
};

} // namespace

const Value *Value::get(std::string_view key) const
{
    if (type != Type::object)
        return nullptr;
    for (const auto &[name, member] : members)
        if (name == key)
            return &member;
    return nullptr;
}

std::string_view Value::text(std::string_view key, std::string_view fallback) const
{
    const Value *v = get(key);
    return v != nullptr && v->type == Type::string ? std::string_view(v->string) : fallback;
}

long long Value::integer(std::string_view key, long long fallback) const
{
    const Value *v = get(key);
    if (v == nullptr || v->type != Type::number || v->number < -9.0e15 || v->number > 9.0e15)
        return fallback;
    return static_cast<long long>(v->number);
}

bool Value::flag(std::string_view key, bool fallback) const
{
    const Value *v = get(key);
    return v != nullptr && v->type == Type::boolean ? v->boolean : fallback;
}

std::optional<Value> parse(std::string_view text)
{
    Reader reader{text};
    Value root;
    if (!reader.value(&root))
        return std::nullopt;
    reader.blanks();
    if (!reader.done())
        return std::nullopt;
    return root;
}

} // namespace themes::json
