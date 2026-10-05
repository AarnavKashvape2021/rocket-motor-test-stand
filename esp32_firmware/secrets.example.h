// EXAMPLE ONLY. Generate the real esp32_firmware/secrets.h with:
//     python tools/make_secrets.py
// The boot self-test (SP3) treats ARROW_SECRETS_EXAMPLE as a fault: ARM is refused.
#pragma once
#include <cstdint>

#define ARROW_SECRETS_PRESENT 1
#define ARROW_SECRETS_EXAMPLE 1
static const char ARROW_WIFI_PASSPHRASE[] = "change-me-wifi";
static const uint8_t ARROW_CONTROL_KEY[32] = {0};
