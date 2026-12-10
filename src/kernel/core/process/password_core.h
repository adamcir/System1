#ifndef SYSTEM1_PASSWORD_CORE_H
#define SYSTEM1_PASSWORD_CORE_H
#include "types.h"
void password_sha256(const void* data, uint32_t len, uint8_t out[32]);
void password_pbkdf2(const char* password, uint32_t len, const uint8_t salt[16],
                     uint32_t rounds, uint8_t out[32]);
void password_wipe(void* data, uint32_t len);
#endif
