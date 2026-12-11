// Host tests for src/protocol/fields.h against the shared vectors (vectors_fields.h),
// the same cases tests/test_protocol_fields.py checks in Python.
#include <cstring>

#include "fields.h"
#include "protocol_v3_defs.h"
#include "test_util.h"
#include "vectors_fields.h"

using namespace arrow::v3;

void runFieldTests() {
    for (const auto& v : kFileNameVectors) {
        uint8_t kind = 0xEE;
        uint16_t number = 0xBEEF;
        const bool ok = parseFileName(v.name, kind, number);
        CHECK(ok == v.ok);
        if (v.ok) {
            CHECK(kind == v.kind && number == v.number);
            char buf[24];
            const size_t n = fileName(v.kind, v.number, buf, sizeof buf);
            CHECK(n == std::strlen(v.name) && std::strcmp(buf, v.name) == 0);
            // One byte short of the name plus its terminator must refuse.
            char tight[24];
            CHECK(fileName(v.kind, v.number, tight, n) == 0);
        } else {
            CHECK(kind == 0xEE && number == 0xBEEF);  // untouched on refusal
        }
    }
    char buf[24];
    CHECK(fileName(FileKind::BURST_BIN, 65536u, buf, sizeof buf) == 0);
    CHECK(fileName(7, 1, buf, sizeof buf) == 0);
    CHECK(fileName(FileKind::BURST_BIN, 1, nullptr, 0) == 0);
    uint8_t k = 0;
    uint16_t num = 0;
    CHECK(!parseFileName(nullptr, k, num));

    for (const auto& v : kContStateVectors) {
        CHECK(packContState(v.j9, v.j10) == v.packed);
        uint8_t a = 0xFF, b = 0xFF;
        unpackContState(v.packed, a, b);
        CHECK(a == v.j9 && b == v.j10);
    }

    CHECK(initBit(InitStep::SD) == 0x01);
    CHECK(initBit(InitStep::SENSE) == 0x40);
}
