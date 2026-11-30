#pragma once

#include <cstddef>
#include <cstdint>

// The Device PIN (Settings > System > Device > Device PIN): four digits asked on every
// ordinary boot and wake. Only a salted hash is kept, in /.crosspoint/device_pin.bin
// (docs/file-formats.md). It locks the screens; it does not encrypt the card, and
// deleting the file from a computer removes a forgotten PIN.
namespace DevicePinStore {

constexpr size_t PIN_LENGTH = 4;
constexpr char FILE_PATH[] = "/.crosspoint/device_pin.bin";

// Whether a PIN is set. The answer is cached after the first SD read; save() and clear()
// keep it current.
bool isSet();
// digits holds PIN_LENGTH values, 0 to 9.
bool matches(const uint8_t* digits);
bool save(const uint8_t* digits);
bool clear();

}  // namespace DevicePinStore
