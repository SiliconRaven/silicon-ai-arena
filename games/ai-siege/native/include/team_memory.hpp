// Shared action validation for the referee and the unit host.
#pragma once

#include <cstddef>
#include <string>

#include "json.hpp"

namespace siege {

// Strict UTF-8 as Python decodes it: no overlong forms, no surrogates, nothing above U+10FFFF.
inline bool valid_utf8(const std::string& s) {
    const auto* p = reinterpret_cast<const unsigned char*>(s.data());
    const size_t n = s.size();
    for (size_t i = 0; i < n;) {
        const unsigned c = p[i];
        if (c < 0x80) {
            ++i;
            continue;
        }
        size_t len;
        unsigned cp;
        if (c >= 0xC2 && c <= 0xDF) len = 2, cp = c & 0x1F;
        else if (c >= 0xE0 && c <= 0xEF) len = 3, cp = c & 0x0F;
        else if (c >= 0xF0 && c <= 0xF4) len = 4, cp = c & 0x07;
        else return false;
        if (i + len > n) return false;
        for (size_t k = 1; k < len; ++k) {
            if ((p[i + k] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (p[i + k] & 0x3F);
        }
        if ((len == 3 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)))
            return false;
        i += len;
    }
    return true;
}

// Empty text clears a slot. The referee supplies the sender and timestamp.
inline bool read_remember(const sj::Value* value, int slots, int max_bytes, int& slot, std::string& text) {
    if (!value || !value->is_object()) return false;
    const sj::Value* index = value->find("slot");
    const sj::Value* body = value->find("text");
    if (!index || !index->is_int() || index->i < 0 || index->i >= slots) return false;
    if (!body || !body->is_string() || max_bytes < 0 || body->s.size() > static_cast<size_t>(max_bytes) ||
        !valid_utf8(body->s)) return false;
    slot = static_cast<int>(index->i);
    text = body->s;
    return true;
}

}  // namespace siege
