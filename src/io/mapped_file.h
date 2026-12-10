#pragma once
// src/io/mapped_file.h - forwarding header: MappedFile lives in the shared engine, engine/src/rac/io/ (docs/native.md).
#if __has_include(<rac/io/mapped_file.h>)
#include <rac/io/mapped_file.h>
#else
#include "../../engine/src/rac/io/mapped_file.h"
#endif

namespace rac2 {
using ::rac::io::MappedFile;
}  // namespace rac2
