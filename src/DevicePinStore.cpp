#include "DevicePinStore.h"

#include <HalStorage.h>
#include <Logging.h>
#include <mbedtls/sha256.h>

#include <cstring>

#include "util/InPlaceFileWrite.h"

#ifndef SIMULATOR
#include <esp_random.h>
#else
#include <random>
static uint32_t esp_random() { return std::random_device{}(); }
#endif

namespace DevicePinStore {
namespace {

// Layout, little-endian: magic "DPIN", version, 16-byte salt, SHA-256 digest.
constexpr uint32_t MAGIC = 0x4E495044;  // "DPIN"
constexpr uint8_t VERSION = 1;
constexpr size_t SALT_SIZE = 16;
constexpr size_t DIGEST_SIZE = 32;
constexpr size_t FILE_SIZE = sizeof(MAGIC) + sizeof(VERSION) + SALT_SIZE + DIGEST_SIZE;
// Rounds of SHA-256 over the previous digest. Four digits are only ten thousand
// guesses, so this cannot make the hash strong; it keeps a copied file from giving the
// PIN back at a glance. About 2 ms on the S3's hardware SHA.
constexpr int ROUNDS = 1000;

struct Record {
  uint8_t salt[SALT_SIZE];
  uint8_t digest[DIGEST_SIZE];
};

// -1 unknown, 0 none, 1 set. The record is only read on the first isSet()/matches().
int8_t cachedState = -1;
Record cached{};

bool hashPin(const uint8_t* salt, const uint8_t* digits, uint8_t* out) {
  char text[PIN_LENGTH];
  for (size_t i = 0; i < PIN_LENGTH; i++) {
    if (digits[i] > 9) return false;
    text[i] = static_cast<char>('0' + digits[i]);
  }
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  bool ok = mbedtls_sha256_starts(&sha, 0) == 0 && mbedtls_sha256_update(&sha, salt, SALT_SIZE) == 0 &&
            mbedtls_sha256_update(&sha, reinterpret_cast<const uint8_t*>(text), PIN_LENGTH) == 0 &&
            mbedtls_sha256_finish(&sha, out) == 0;
  for (int round = 1; ok && round < ROUNDS; round++) {
    ok = mbedtls_sha256_starts(&sha, 0) == 0 && mbedtls_sha256_update(&sha, salt, SALT_SIZE) == 0 &&
         mbedtls_sha256_update(&sha, out, DIGEST_SIZE) == 0 && mbedtls_sha256_finish(&sha, out) == 0;
  }
  mbedtls_sha256_free(&sha);
  if (!ok) LOG_ERR("PIN", "Could not hash the PIN");
  return ok;
}

void load() {
  cachedState = 0;
  if (!Storage.exists(FILE_PATH)) return;
  HalFile file;
  if (!Storage.openFileForRead("PIN", FILE_PATH, file)) return;
  uint8_t raw[FILE_SIZE] = {};
  const int length = file.read(raw, sizeof(raw));
  file.close();
  uint32_t magic = 0;
  memcpy(&magic, raw, sizeof(magic));
  if (length != static_cast<int>(FILE_SIZE) || magic != MAGIC || raw[sizeof(MAGIC)] != VERSION) {
    // A damaged file must not lock the reader out for good: treat it as no PIN.
    LOG_ERR("PIN", "Ignoring an unreadable %s", FILE_PATH);
    return;
  }
  memcpy(cached.salt, raw + sizeof(MAGIC) + sizeof(VERSION), SALT_SIZE);
  memcpy(cached.digest, raw + sizeof(MAGIC) + sizeof(VERSION) + SALT_SIZE, DIGEST_SIZE);
  cachedState = 1;
}

}  // namespace

bool isSet() {
  if (cachedState < 0) load();
  return cachedState == 1;
}

bool matches(const uint8_t* digits) {
  if (!isSet()) return true;
  uint8_t digest[DIGEST_SIZE];
  if (!hashPin(cached.salt, digits, digest)) return false;
  // Constant time is beside the point for a screen lock, but it costs nothing.
  uint8_t diff = 0;
  for (size_t i = 0; i < DIGEST_SIZE; i++) diff |= static_cast<uint8_t>(digest[i] ^ cached.digest[i]);
  return diff == 0;
}

bool save(const uint8_t* digits) {
  Record record{};
  for (size_t i = 0; i < SALT_SIZE; i += sizeof(uint32_t)) {
    const uint32_t word = esp_random();
    memcpy(record.salt + i, &word, sizeof(word));
  }
  if (!hashPin(record.salt, digits, record.digest)) return false;
  uint8_t raw[FILE_SIZE];
  memcpy(raw, &MAGIC, sizeof(MAGIC));
  raw[sizeof(MAGIC)] = VERSION;
  memcpy(raw + sizeof(MAGIC) + sizeof(VERSION), record.salt, SALT_SIZE);
  memcpy(raw + sizeof(MAGIC) + sizeof(VERSION) + SALT_SIZE, record.digest, DIGEST_SIZE);
  Storage.mkdir("/.crosspoint");
  if (!writeFileInPlace("PIN", FILE_PATH, raw, sizeof(raw))) {
    LOG_ERR("PIN", "Could not save the PIN");
    return false;
  }
  cached = record;
  cachedState = 1;
  LOG_INF("PIN", "Device PIN set");
  return true;
}

bool clear() {
  if (Storage.exists(FILE_PATH) && !Storage.remove(FILE_PATH)) {
    LOG_ERR("PIN", "Could not remove %s", FILE_PATH);
    return false;
  }
  cachedState = 0;
  LOG_INF("PIN", "Device PIN turned off");
  return true;
}

}  // namespace DevicePinStore
