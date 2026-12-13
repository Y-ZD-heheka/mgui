#include "mgui/debug/png_writer.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace mgui::debug {

namespace {

// ---- CRC32 (PNG chunk checksums, zlib polynomial) ----

std::array<uint32_t, 256>& crc_table() {
    static std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            t[i] = c;
        }
        return t;
    }();
    return table;
}

// Standard CRC-32: init 0xFFFFFFFF, no pre-complement, final XOR.
uint32_t crc32_compute(const uint8_t* data, size_t len) {
    const auto& table = crc_table();
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

void write_be32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void write_le16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>(v >> 8));
}

void append_chunk(std::vector<uint8_t>& out, const char type[4],
                  const uint8_t* data, size_t len) {
    write_be32(out, static_cast<uint32_t>(len));
    size_t crc_start = out.size();
    out.insert(out.end(), type, type + 4);
    if (data && len) out.insert(out.end(), data, data + len);
    uint32_t crc = crc32_compute(out.data() + crc_start, out.size() - crc_start);
    write_be32(out, crc);
}

uint32_t adler32(const uint8_t* data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

} // namespace

bool write_png_rgba(const std::string& path, int width, int height,
                    const uint8_t* rgba) {
    if (width <= 0 || height <= 0 || !rgba) return false;

    // ---- Raw scanlines with filter byte 0 (None) ----
    const size_t row_bytes = static_cast<size_t>(width) * 4;
    const size_t raw_len = static_cast<size_t>(height) * (row_bytes + 1);
    std::vector<uint8_t> raw(raw_len);
    for (int y = 0; y < height; ++y) {
        uint8_t* dst = raw.data() + static_cast<size_t>(y) * (row_bytes + 1);
        dst[0] = 0; // filter: None
        std::memcpy(dst + 1, rgba + static_cast<size_t>(y) * row_bytes, row_bytes);
    }

    // ---- zlib stream: header + stored deflate blocks + adler32 ----
    std::vector<uint8_t> zlib;
    zlib.reserve(raw_len / 2 + 64);
    zlib.push_back(0x78); // CMF: deflate, 32K window
    zlib.push_back(0x01); // FLG: check bits make 0x7801 % 31 == 0

    constexpr size_t kMaxBlock = 65535;
    size_t offset = 0;
    do {
        size_t chunk = std::min(kMaxBlock, raw_len - offset);
        bool final_block = (offset + chunk) >= raw_len;
        // Stored block header: bit0 = BFINAL, bits1-2 = BTYPE (00 = stored).
        zlib.push_back(final_block ? 0x01 : 0x00);
        write_le16(zlib, static_cast<uint16_t>(chunk));
        write_le16(zlib, static_cast<uint16_t>(~chunk & 0xFFFF));
        zlib.insert(zlib.end(), raw.data() + offset, raw.data() + offset + chunk);
        offset += chunk;
    } while (offset < raw_len);

    uint32_t adler = adler32(raw.data(), raw_len);
    zlib.push_back(static_cast<uint8_t>(adler >> 24));
    zlib.push_back(static_cast<uint8_t>(adler >> 16));
    zlib.push_back(static_cast<uint8_t>(adler >> 8));
    zlib.push_back(static_cast<uint8_t>(adler));

    // ---- PNG file ----
    std::vector<uint8_t> png;
    const uint8_t signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    png.insert(png.end(), signature, signature + 8);

    // IHDR payload (all fields big-endian).
    std::vector<uint8_t> ihdr_data;
    write_be32(ihdr_data, static_cast<uint32_t>(width));
    write_be32(ihdr_data, static_cast<uint32_t>(height));
    ihdr_data.push_back(8);  // bit depth
    ihdr_data.push_back(6);  // color type: RGBA
    ihdr_data.push_back(0);  // compression: deflate
    ihdr_data.push_back(0);  // filter: adaptive
    ihdr_data.push_back(0);  // interlace: none
    append_chunk(png, "IHDR", ihdr_data.data(), ihdr_data.size());

    append_chunk(png, "IDAT", zlib.data(), zlib.size());
    append_chunk(png, "IEND", nullptr, 0);

    FILE* f = nullptr;
    fopen_s(&f, path.c_str(), "wb");
    if (!f) return false;
    size_t written = fwrite(png.data(), 1, png.size(), f);
    fclose(f);
    return written == png.size();
}

} // namespace mgui::debug