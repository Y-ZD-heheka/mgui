#include "mgui/debug/png_writer.hpp"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <vector>

using namespace mgui::debug;

namespace {

// Minimal PNG structural validator: checks signature, chunk order, and CRCs.
// Does not decode pixel data (no zlib dependency in tests); the deflate
// stream's stored-block structure is validated separately.
struct PngCheck {
    bool ok = false;
    int width = 0, height = 0;
    std::vector<uint8_t> idat;
};

uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) |
           p[3];
}

uint32_t test_crc32(const uint8_t* data, size_t len) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        init = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

PngCheck validate(const std::vector<uint8_t>& png) {
    PngCheck result;
    const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (png.size() < 8 || memcmp(png.data(), sig, 8) != 0) return result;

    size_t pos = 8;
    bool have_ihdr = false, have_idat = false, have_iend = false;
    auto type_is = [&](const char* s) {
        return memcmp(png.data() + pos + 4, s, 4) == 0;
    };
    while (pos + 12 <= png.size()) {
        uint32_t len = be32(png.data() + pos);
        if (pos + 12 + len > png.size()) return result;
        uint32_t stored_crc = be32(png.data() + pos + 8 + len);
        uint32_t calc = test_crc32(png.data() + pos + 4, 4 + len);
        if (stored_crc != calc) return result; // CRC mismatch

        if (type_is("IHDR")) {
            if (len != 13) return result;
            result.width = static_cast<int>(be32(png.data() + pos + 8));
            result.height = static_cast<int>(be32(png.data() + pos + 12));
            have_ihdr = true;
        } else if (type_is("IDAT")) {
            result.idat.assign(png.data() + pos + 8, png.data() + pos + 8 + len);
            have_idat = true;
        } else if (type_is("IEND")) {
            have_iend = true;
        }
        pos += 12 + len;
    }
    result.ok = have_ihdr && have_idat && have_iend && pos == png.size();
    return result;
}

std::vector<uint8_t> read_file(const std::string& path) {
    FILE* f = nullptr;
    fopen_s(&f, path.c_str(), "rb");
    if (!f) return {};
    std::vector<uint8_t> data;
    uint8_t buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        data.insert(data.end(), buf, buf + n);
    }
    fclose(f);
    return data;
}

} // namespace

TEST(PngWriterTest, WritesStructurallyValidPng) {
    const int w = 7, h = 5;
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t p = (static_cast<size_t>(y) * w + x) * 4;
            rgba[p + 0] = static_cast<uint8_t>(x * 30);
            rgba[p + 1] = static_cast<uint8_t>(y * 50);
            rgba[p + 2] = 128;
            rgba[p + 3] = 255;
        }
    }

    const std::string path = "mgui_test_png_output.png";
    ASSERT_TRUE(write_png_rgba(path, w, h, rgba.data()));

    std::vector<uint8_t> png = read_file(path);
    ASSERT_FALSE(png.empty());

    PngCheck check = validate(png);
    EXPECT_TRUE(check.ok) << "PNG structure/CRC validation failed";
    EXPECT_EQ(check.width, w);
    EXPECT_EQ(check.height, h);

    // Validate the zlib/stored-deflate structure of IDAT.
    ASSERT_GE(check.idat.size(), 6u);
    EXPECT_EQ(check.idat[0], 0x78);
    EXPECT_EQ((check.idat[0] * 256 + check.idat[1]) % 31, 0u);

    // Decompress stored blocks manually and verify scanlines + adler32.
    size_t pos = 2;
    std::vector<uint8_t> raw;
    bool final_seen = false;
    while (!final_seen && pos + 5 <= check.idat.size()) {
        uint8_t hdr = check.idat[pos];
        final_seen = (hdr & 1) != 0;
        EXPECT_EQ(hdr & 6, 0) << "only stored blocks expected";
        uint32_t len = check.idat[pos + 1] | (check.idat[pos + 2] << 8);
        uint32_t nlen = check.idat[pos + 3] | (check.idat[pos + 4] << 8);
        EXPECT_EQ(len, (~nlen) & 0xFFFF);
        pos += 5;
        ASSERT_LE(pos + len, check.idat.size());
        raw.insert(raw.end(), check.idat.begin() + pos,
                   check.idat.begin() + pos + len);
        pos += len;
    }
    ASSERT_EQ(raw.size(), static_cast<size_t>(h) * (w * 4 + 1));
    for (int y = 0; y < h; ++y) {
        EXPECT_EQ(raw[static_cast<size_t>(y) * (w * 4 + 1)], 0) << "filter byte";
    }
    // Pixel round-trip.
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t rp = static_cast<size_t>(y) * (w * 4 + 1) + 1 + x * 4;
            size_t op = (static_cast<size_t>(y) * w + x) * 4;
            EXPECT_EQ(raw[rp + 0], rgba[op + 0]);
            EXPECT_EQ(raw[rp + 3], rgba[op + 3]);
        }
    }
    // Adler32 trailer.
    ASSERT_GE(check.idat.size(), pos + 4);
    uint32_t a = 1, b = 0;
    for (uint8_t byte : raw) {
        a = (a + byte) % 65521;
        b = (b + a) % 65521;
    }
    uint32_t adler = (b << 16) | a;
    uint32_t stored = (uint32_t(check.idat[pos]) << 24) |
                      (uint32_t(check.idat[pos + 1]) << 16) |
                      (uint32_t(check.idat[pos + 2]) << 8) | check.idat[pos + 3];
    EXPECT_EQ(stored, adler);

    std::remove(path.c_str());
}

TEST(PngWriterTest, RejectsBadInput) {
    std::vector<uint8_t> px(4 * 4 * 4, 0);
    EXPECT_FALSE(write_png_rgba("x.png", 0, 4, px.data()));
    EXPECT_FALSE(write_png_rgba("x.png", 4, 0, px.data()));
    EXPECT_FALSE(write_png_rgba("x.png", 4, 4, nullptr));
}