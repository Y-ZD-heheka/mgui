// Dependency-free PNG encoder for debug screenshots and recordings.
// Uses stored (uncompressed) deflate blocks: valid PNGs, no zlib needed.
// Files are larger than compressed PNGs but perfectly portable; convert to
// video with any tool (e.g. ffmpeg) when desired.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mgui::debug {

// Writes `rgba` (top-down rows, width*height*4 bytes, RGBA order) to `path`.
// Returns false on I/O failure.
bool write_png_rgba(const std::string& path, int width, int height,
                    const uint8_t* rgba);

inline bool write_png_rgba(const std::string& path, int width, int height,
                           const std::vector<uint8_t>& rgba) {
    return write_png_rgba(path, width, height, rgba.data());
}

} // namespace mgui::debug