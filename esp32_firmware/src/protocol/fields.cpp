// fields.cpp — see fields.h.

#include "fields.h"

#include <cstdio>
#include <cstring>

#include "protocol_v3_defs.h"

namespace arrow {
namespace v3 {

namespace {

struct NameForm {
    uint8_t kind;
    const char* prefix;
    const char* suffix;
};

constexpr NameForm kForms[] = {
    {FileKind::BURST_BIN, "BURST_", ".bin"},
    {FileKind::BURST_JSON, "BURST_", ".json"},
    {FileKind::SESSION_CSV, "ARROW_", ".csv"},
};

constexpr size_t kPrefixLen = 6;  // "BURST_" and "ARROW_"

}  // namespace

size_t fileName(uint8_t kind, uint32_t number, char* out, size_t cap) {
    if (out == nullptr || number > MAX_FILE_NUMBER) return 0;
    for (const NameForm& f : kForms) {
        if (f.kind != kind) continue;
        const int n = std::snprintf(out, cap, "%s%04lu%s", f.prefix, (unsigned long)number, f.suffix);
        if (n <= 0 || (size_t)n >= cap) {
            if (cap > 0) out[0] = '\0';
            return 0;
        }
        return (size_t)n;
    }
    return 0;
}

bool parseFileName(const char* name, uint8_t& kind, uint16_t& number) {
    if (name == nullptr) return false;
    for (const NameForm& f : kForms) {
        if (std::strncmp(name, f.prefix, kPrefixLen) != 0) continue;
        const char* p = name + kPrefixLen;
        uint32_t value = 0;
        size_t digits = 0;
        while (p[digits] >= '0' && p[digits] <= '9' && digits < 6) {
            value = value * 10u + (uint32_t)(p[digits] - '0');
            digits++;
        }
        if (digits < 4 || digits > 5 || value > MAX_FILE_NUMBER) continue;
        if (std::strcmp(p + digits, f.suffix) != 0) continue;
        kind = f.kind;
        number = (uint16_t)value;
        return true;
    }
    return false;
}

}  // namespace v3
}  // namespace arrow
