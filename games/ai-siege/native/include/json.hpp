// Minimal JSON value, parser and writer for the AI Siege referee and bots.
// Integers stay exact (int64). Objects keep insertion order, so the same state always prints the same bytes.
#pragma once

#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace sj {

enum class Type { Null, Bool, Int, Float, Raw, String, Array, Object };

struct Value {
    Type type = Type::Null;
    bool b = false;
    int64_t i = 0;
    double d = 0.0;
    std::string s;  // String text, or Raw number text
    std::vector<Value> a;
    std::vector<std::pair<std::string, Value>> o;

    static Value null() { return Value{}; }
    static Value boolean(bool v) { Value r; r.type = Type::Bool; r.b = v; return r; }
    static Value integer(int64_t v) { Value r; r.type = Type::Int; r.i = v; return r; }
    static Value str(std::string v) { Value r; r.type = Type::String; r.s = std::move(v); return r; }
    static Value array() { Value r; r.type = Type::Array; return r; }
    static Value object() { Value r; r.type = Type::Object; return r; }
    // A number with exactly three decimals, from an integer count of thousandths.
    static Value milli(int64_t v) {
        Value r;
        r.type = Type::Raw;
        bool neg = v < 0;
        uint64_t m = neg ? static_cast<uint64_t>(-(v + 1)) + 1 : static_cast<uint64_t>(v);
        char buf[48];
        std::snprintf(buf, sizeof buf, "%s%llu.%03llu", neg ? "-" : "", static_cast<unsigned long long>(m / 1000),
                      static_cast<unsigned long long>(m % 1000));
        r.s = buf;
        return r;
    }

    bool is_null() const { return type == Type::Null; }
    bool is_bool() const { return type == Type::Bool; }
    bool is_number() const { return type == Type::Int || type == Type::Float || type == Type::Raw; }
    bool is_int() const { return type == Type::Int; }
    bool is_string() const { return type == Type::String; }
    bool is_array() const { return type == Type::Array; }
    bool is_object() const { return type == Type::Object; }

    Value& push(Value v) { a.push_back(std::move(v)); return a.back(); }
    Value& set(const std::string& key, Value v) {
        for (auto& kv : o) {
            if (kv.first == key) { kv.second = std::move(v); return kv.second; }
        }
        o.emplace_back(key, std::move(v));
        return o.back().second;
    }
    const Value* find(const std::string& key) const {
        if (type != Type::Object) return nullptr;
        for (const auto& kv : o) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
    bool has(const std::string& key) const { return find(key) != nullptr; }

    // Integer value of a number; a float must be integral.
    bool as_int(int64_t& out) const {
        if (type == Type::Int) { out = i; return true; }
        if (type == Type::Float) {
            if (d >= -9.0e15 && d <= 9.0e15 && static_cast<double>(static_cast<int64_t>(d)) == d) {
                out = static_cast<int64_t>(d);
                return true;
            }
        }
        return false;
    }
    int64_t get_int(const std::string& key, int64_t fallback) const {
        const Value* v = find(key);
        int64_t out = 0;
        if (v && v->as_int(out)) return out;
        return fallback;
    }
    std::string get_string(const std::string& key, const std::string& fallback) const {
        const Value* v = find(key);
        if (v && v->type == Type::String) return v->s;
        return fallback;
    }
};

class Parser {
public:
    explicit Parser(const std::string& text) : s_(text) {}

    Value parse() {
        skip_ws();
        Value v = value(0);
        skip_ws();
        if (p_ != s_.size()) fail("trailing characters");
        return v;
    }

private:
    const std::string& s_;
    size_t p_ = 0;

    [[noreturn]] void fail(const char* what) const {
        throw std::runtime_error(std::string("json: ") + what + " at offset " + std::to_string(p_));
    }
    void skip_ws() {
        while (p_ < s_.size() && (s_[p_] == ' ' || s_[p_] == '\t' || s_[p_] == '\n' || s_[p_] == '\r')) ++p_;
    }
    char peek() const { return p_ < s_.size() ? s_[p_] : '\0'; }
    void expect(const char* lit) {
        for (const char* c = lit; *c; ++c) {
            if (p_ >= s_.size() || s_[p_] != *c) fail("unexpected token");
            ++p_;
        }
    }
    Value value(int depth) {
        if (depth > 64) fail("nesting too deep");
        char c = peek();
        if (c == '{') return object(depth);
        if (c == '[') return array(depth);
        if (c == '"') return Value::str(string());
        if (c == 't') { expect("true"); return Value::boolean(true); }
        if (c == 'f') { expect("false"); return Value::boolean(false); }
        if (c == 'n') { expect("null"); return Value::null(); }
        if (c == '-' || (c >= '0' && c <= '9')) return number();
        fail("unexpected character");
    }
    Value object(int depth) {
        Value v = Value::object();
        ++p_;
        skip_ws();
        if (peek() == '}') { ++p_; return v; }
        for (;;) {
            skip_ws();
            if (peek() != '"') fail("expected key");
            std::string key = string();
            skip_ws();
            if (peek() != ':') fail("expected ':'");
            ++p_;
            skip_ws();
            v.set(key, value(depth + 1));
            skip_ws();
            if (peek() == ',') { ++p_; continue; }
            if (peek() == '}') { ++p_; return v; }
            fail("expected ',' or '}'");
        }
    }
    Value array(int depth) {
        Value v = Value::array();
        ++p_;
        skip_ws();
        if (peek() == ']') { ++p_; return v; }
        for (;;) {
            skip_ws();
            v.a.push_back(value(depth + 1));
            skip_ws();
            if (peek() == ',') { ++p_; continue; }
            if (peek() == ']') { ++p_; return v; }
            fail("expected ',' or ']'");
        }
    }
    static void put_utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    uint32_t hex4() {
        if (p_ + 4 > s_.size()) fail("short \\u escape");
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s_[p_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else fail("bad \\u escape");
        }
        return v;
    }
    std::string string() {
        ++p_;
        std::string out;
        for (;;) {
            if (p_ >= s_.size()) fail("unterminated string");
            char c = s_[p_++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20) fail("unescaped control character");
            if (c != '\\') { out.push_back(c); continue; }
            if (p_ >= s_.size()) fail("unterminated escape");
            char e = s_[p_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = hex4();
                    if (cp >= 0xD800 && cp <= 0xDBFF && p_ + 6 <= s_.size() && s_[p_] == '\\' && s_[p_ + 1] == 'u') {
                        const size_t next = p_;
                        p_ += 2;
                        uint32_t lo = hex4();
                        if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        // Keep an unpaired high surrogate invalid for field-level UTF-8 validation.
                        // The following escape belongs to the next character (possibly another pair).
                        else p_ = next;
                    }
                    put_utf8(out, cp);
                    break;
                }
                default: fail("bad escape");
            }
        }
    }
    bool digit() const { return peek() >= '0' && peek() <= '9'; }
    void digits() {
        if (!digit()) fail("expected digit");
        do { ++p_; } while (digit());
    }
    Value number() {
        const size_t start = p_;
        if (peek() == '-') ++p_;
        if (peek() == '0') {
            ++p_;
            if (digit()) fail("leading zero");
        } else {
            digits();
        }
        bool is_float = false;
        if (peek() == '.') {
            is_float = true;
            ++p_;
            digits();
        }
        if (peek() == 'e' || peek() == 'E') {
            is_float = true;
            ++p_;
            if (peek() == '+' || peek() == '-') ++p_;
            digits();
        }
        Value v;
        const char* first = s_.data() + start;
        const char* last = s_.data() + p_;
        if (!is_float) {
            v.type = Type::Int;
            const auto result = std::from_chars(first, last, v.i);
            if (result.ec != std::errc{} || result.ptr != last) fail("integer outside int64");
        } else {
            v.type = Type::Float;
            char* end = nullptr;
            v.d = std::strtod(first, &end);
            if (end != last || !std::isfinite(v.d)) fail("invalid or non-finite float");
        }
        return v;
    }
};

inline Value parse(const std::string& text) { return Parser(text).parse(); }

inline void write_string(std::string& out, const std::string& s) {
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

inline void write(std::string& out, const Value& v) {
    switch (v.type) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += v.b ? "true" : "false"; break;
        case Type::Int: out += std::to_string(v.i); break;
        case Type::Float: {
            if (!std::isfinite(v.d)) throw std::runtime_error("json: non-finite float");
            char buf[40];
            const auto result = std::to_chars(buf, buf + sizeof buf, v.d, std::chars_format::general);
            if (result.ec != std::errc{}) throw std::runtime_error("json: cannot write float");
            const size_t start = out.size();
            out.append(buf, result.ptr);
            // A second parse must keep 200.0 distinct from an integer-only order such as throttle: 200.
            if (out.find_first_of(".eE", start) == std::string::npos) out += ".0";
            break;
        }
        case Type::Raw: out += v.s; break;
        case Type::String: write_string(out, v.s); break;
        case Type::Array:
            out.push_back('[');
            for (size_t k = 0; k < v.a.size(); ++k) {
                if (k) out.push_back(',');
                write(out, v.a[k]);
            }
            out.push_back(']');
            break;
        case Type::Object:
            out.push_back('{');
            for (size_t k = 0; k < v.o.size(); ++k) {
                if (k) out.push_back(',');
                write_string(out, v.o[k].first);
                out.push_back(':');
                write(out, v.o[k].second);
            }
            out.push_back('}');
            break;
    }
}

inline std::string dump(const Value& v) {
    std::string out;
    write(out, v);
    return out;
}

// Small helpers for building arrays of integers.
inline Value ints(std::initializer_list<int64_t> xs) {
    Value v = Value::array();
    for (int64_t x : xs) v.a.push_back(Value::integer(x));
    return v;
}

}  // namespace sj
