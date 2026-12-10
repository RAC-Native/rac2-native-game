#pragma once
// src/io/byte_reader.h - forwarding header: ByteReader lives in the shared engine, engine/src/rac/io/ (docs/native.md), with
// rac1's wrap-safe bounds check.
#if __has_include(<rac/io/byte_reader.h>)
#include <rac/io/byte_reader.h>
#else
#include "../../engine/src/rac/io/byte_reader.h"
#endif

namespace rac2 {
using ::rac::io::ByteReader;
}  // namespace rac2
