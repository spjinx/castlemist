#pragma once

#include <cstdint>

namespace castlemist::format::web {

// Raw DEFLATE that must produce exactly output_size bytes, followed by a wrapper
// trailer of trailer_size bytes (at least four, for stb's look-ahead). Without
// consumed, the stream must end exactly where the trailer starts; with it, bytes
// may follow the trailer and *consumed is where the stream ended.
bool deflate_exact(const uint8_t* data, int input_size, int trailer_size,
                   uint8_t* output, int output_size, int* consumed = nullptr);

} // namespace castlemist::format::web
