#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <thread>

// The host compat Arduino.h with millis() on a clock the parser test moves, so timeouts are tested
// without sleeping.
using boolean = unsigned char;
inline void yield() { std::this_thread::yield(); }

#ifndef pgm_read_byte_near
#define pgm_read_byte_near(addr) (*reinterpret_cast<const unsigned char*>(addr))
#endif

extern unsigned long testMillis;
inline unsigned long millis() { return testMillis; }
