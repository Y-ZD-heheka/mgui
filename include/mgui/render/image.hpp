// CPU-side image decoding for dynamically loaded textures (ImageView).
//
// Supported formats (known limitations, see README):
//  - PNG: 8-bit depth, color types 0 (gray) / 2 (RGB) / 3 (palette) /
//    6 (RGBA), non-interlaced only, filters 0-4, deflate stored/fixed/
//    dynamic-Huffman blocks. 1/2/4/16-bit depths and Adam7 interlacing are
//    explicitly rejected (valid() == false), not silently mis-decoded.
//  - BMP: BI_RGB (uncompressed) 24/32-bit, BITMAPINFOHEADER, top-down
//    (negative height) and bottom-up both supported.
//
// Decoders are pure CPU code; corrupted input always yields an invalid
// Image instead of throwing. The decoded buffer is top-down RGBA8.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mgui::render {

struct Image {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba; // RGBA8, top-down rows, width*height*4 bytes

    bool valid() const {
        return width > 0 && height > 0 &&
               rgba.size() == static_cast<size_t>(width) * height * 4;
    }
};

// Decodes an in-memory PNG (signature optional: must start with the 8-byte
// PNG signature). Returns an invalid Image on any malformed/unsupported
// input; never throws.
Image decode_png(const uint8_t* data, size_t size);

// Decodes an in-memory BMP ("BM" signature, BITMAPINFOHEADER, BI_RGB
// 24/32-bit). Returns an invalid Image on any malformed/unsupported input;
// never throws.
Image decode_bmp(const uint8_t* data, size_t size);

// Reads `path` and dispatches to decode_png/decode_bmp by magic number.
// Returns an invalid Image if the file is missing, unreadable or its format
// is unsupported; never throws.
Image load_image_file(const std::string& path);

} // namespace mgui::render