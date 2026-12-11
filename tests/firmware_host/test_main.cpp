#include "test_util.h"

int g_checks = 0;
int g_failures = 0;

std::vector<uint8_t> unhex(const char* hex) {
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return 0;
    };
    std::vector<uint8_t> out;
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) out.push_back((uint8_t)(nib(hex[i]) * 16 + nib(hex[i + 1])));
    return out;
}

void runCryptoTests();
void runFrameTests();
void runFieldTests();

int main() {
    runCryptoTests();
    runFrameTests();
    runFieldTests();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
