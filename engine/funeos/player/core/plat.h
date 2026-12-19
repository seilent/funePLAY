#pragma once
#include <cstdint>

namespace fd::plat {

enum class Role : uint8_t { Output, Mixer, Decode, Prime, Live, Library, Persist, Search, Control, Worker };

}

#ifdef FD_PLATFORM_HEADER
#include FD_PLATFORM_HEADER
#else
#include "plat_linux.h"
#endif
