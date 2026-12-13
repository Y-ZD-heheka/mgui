// CPU-only tests for the image decoders (render/image.cpp). No GL needed.
#include "mgui/debug/png_writer.hpp"
#include "mgui/render/image.hpp"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace mgui;

namespace {

std::string temp_path(const char* name) {
    return std::string("mgui_test_image_") + name;
}

bool write_file(const std::string& path, const std::vector<uint8_t>& data) {
    FILE* f = nullptr;
    fopen_s(&f, path.c_str(), "wb");
    if (!f) return false;
    const size_t n = fwrite(data.data(), 1, data.size(), f);
    fclose(f);
    return n == data.size();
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

// ---- Minimal PNG encoder helpers for handcrafted test inputs ----
// (stored-deflate zlib stream, same scheme as debug/png_writer.cpp)

uint32_t test_crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) {
            crc = (crc & 1) ? (0xEDB88320u ^ (crc >> 1)) : (crc >> 1);
        }
    }
    return ~crc;
}

void put_be32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v >> 24));
    out.push_back(static_cast<uint8_t>(v >> 16));
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

void put_le16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>(v >> 8));
}

void put_le32(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void append_test_chunk(std::vector<uint8_t>& out, const char type[4],
                       const std::vector<uint8_t>& data) {
    put_be32(out, static_cast<uint32_t>(data.size()));
    const size_t crc_start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    put_be32(out, test_crc32(out.data() + crc_start, out.size() - crc_start));
}

uint32_t test_adler32(const uint8_t* data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

// Builds a single-final-stored-block zlib stream around `raw`.
std::vector<uint8_t> stored_zlib(const std::vector<uint8_t>& raw) {
    std::vector<uint8_t> z;
    z.push_back(0x78);
    z.push_back(0x01);
    z.push_back(0x01); // BFINAL=1, BTYPE=00 (stored)
    put_le16(z, static_cast<uint16_t>(raw.size()));
    put_le16(z, static_cast<uint16_t>(~raw.size() & 0xFFFF));
    z.insert(z.end(), raw.begin(), raw.end());
    const uint32_t adler = test_adler32(raw.data(), raw.size());
    put_be32(z, adler);
    return z;
}

} // namespace

// ---------------------------------------------------------------------------
// PNG round trip through the repo's own encoder (bootstrap interop check)
// ---------------------------------------------------------------------------

TEST(PngRoundTripTest, StoredPngRoundTrips) {
    constexpr int kW = 7, kH = 5;
    std::vector<uint8_t> rgba(static_cast<size_t>(kW) * kH * 4);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            uint8_t* p = rgba.data() + (static_cast<size_t>(y) * kW + x) * 4;
            p[0] = static_cast<uint8_t>(x * 37);
            p[1] = static_cast<uint8_t>(y * 51);
            p[2] = static_cast<uint8_t>((x + y) * 19);
            p[3] = static_cast<uint8_t>(255 - x * 10);
        }
    }

    const std::string path = temp_path("roundtrip.png");
    ASSERT_TRUE(debug::write_png_rgba(path, kW, kH, rgba));

    const std::vector<uint8_t> file = read_file(path);
    ASSERT_FALSE(file.empty());
    std::remove(path.c_str());

    const render::Image img = render::decode_png(file.data(), file.size());
    ASSERT_TRUE(img.valid());
    EXPECT_EQ(img.width, kW);
    EXPECT_EQ(img.height, kH);
    EXPECT_EQ(img.rgba, rgba); // pixel-exact against the source gradient
}

// ---------------------------------------------------------------------------
// Handcrafted PNG inputs
// ---------------------------------------------------------------------------

TEST(PngDecodeTest, HandcraftedRgb) {
    // 3x2, 8-bit RGB (color type 2), filter byte 0 per row.
    constexpr int kW = 3, kH = 2;
    std::vector<uint8_t> raw;
    const uint8_t pixels[2][3][3] = {
        {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}},
        {{10, 20, 30}, {200, 100, 50}, {7, 8, 9}},
    };
    for (int y = 0; y < kH; ++y) {
        raw.push_back(0); // filter: None
        for (int x = 0; x < kW; ++x) {
            raw.push_back(pixels[y][x][0]);
            raw.push_back(pixels[y][x][1]);
            raw.push_back(pixels[y][x][2]);
        }
    }

    std::vector<uint8_t> png;
    const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    png.insert(png.end(), sig, sig + 8);
    std::vector<uint8_t> ihdr;
    put_be32(ihdr, kW);
    put_be32(ihdr, kH);
    ihdr.push_back(8); // bit depth
    ihdr.push_back(2); // color type: RGB
    ihdr.push_back(0); // compression
    ihdr.push_back(0); // filter
    ihdr.push_back(0); // interlace
    append_test_chunk(png, "IHDR", ihdr);
    append_test_chunk(png, "IDAT", stored_zlib(raw));
    append_test_chunk(png, "IEND", {});

    const render::Image img = render::decode_png(png.data(), png.size());
    ASSERT_TRUE(img.valid());
    EXPECT_EQ(img.width, kW);
    EXPECT_EQ(img.height, kH);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const uint8_t* p = img.rgba.data() + (static_cast<size_t>(y) * kW + x) * 4;
            EXPECT_EQ(p[0], pixels[y][x][0]);
            EXPECT_EQ(p[1], pixels[y][x][1]);
            EXPECT_EQ(p[2], pixels[y][x][2]);
            EXPECT_EQ(p[3], 255); // RGB gains opaque alpha
        }
    }
}

TEST(PngDecodeTest, RejectsGarbage) {
    // Random bytes.
    std::vector<uint8_t> junk(256);
    for (size_t i = 0; i < junk.size(); ++i) {
        junk[i] = static_cast<uint8_t>((i * 131 + 17) & 0xFF);
    }
    EXPECT_FALSE(render::decode_png(junk.data(), junk.size()).valid());

    // Null / empty.
    EXPECT_FALSE(render::decode_png(nullptr, 0).valid());
    EXPECT_FALSE(render::decode_png(junk.data(), 0).valid());

    // Truncated valid PNG: cut a round-trip file in half and at 90%.
    constexpr int kW = 8, kH = 8;
    std::vector<uint8_t> rgba(static_cast<size_t>(kW) * kH * 4, 128);
    const std::string path = temp_path("garbage.png");
    ASSERT_TRUE(debug::write_png_rgba(path, kW, kH, rgba));
    const std::vector<uint8_t> file = read_file(path);
    std::remove(path.c_str());
    ASSERT_GT(file.size(), 20u);

    EXPECT_FALSE(render::decode_png(file.data(), file.size() / 2).valid());
    EXPECT_FALSE(render::decode_png(file.data(), file.size() * 9 / 10).valid());

    // Corrupted CRC: flip a byte in the IDAT payload region.
    std::vector<uint8_t> bad = file;
    bad[bad.size() / 2] ^= 0xFF;
    EXPECT_FALSE(render::decode_png(bad.data(), bad.size()).valid());

    // Unsupported: 16-bit depth is explicitly rejected.
    std::vector<uint8_t> png;
    const uint8_t sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    png.insert(png.end(), sig, sig + 8);
    std::vector<uint8_t> ihdr;
    put_be32(ihdr, 2);
    put_be32(ihdr, 2);
    ihdr.push_back(16); // bit depth: unsupported
    ihdr.push_back(2);
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    append_test_chunk(png, "IHDR", ihdr);
    append_test_chunk(png, "IDAT", stored_zlib({}));
    append_test_chunk(png, "IEND", {});
    EXPECT_FALSE(render::decode_png(png.data(), png.size()).valid());
}

// ---------------------------------------------------------------------------
// BMP decoding
// ---------------------------------------------------------------------------

namespace {

// Builds a bottom-up BI_RGB BMP with the given header size and bytes per
// pixel; `pixels` is row-major TOP-down input (the encoder writes it
// bottom-up, so a correct decoder must flip it back).
std::vector<uint8_t> make_bmp(int w, int h, int bpp,
                              const std::vector<uint8_t>& top_down_bgr) {
    const int row_bytes = ((w * bpp + 31) / 32) * 4;
    const uint32_t pixel_offset = 14 + 40;
    const uint32_t data_size = static_cast<uint32_t>(row_bytes) * h;
    const uint32_t file_size = pixel_offset + data_size;

    std::vector<uint8_t> f;
    f.push_back('B');
    f.push_back('M');
    // BMP file header is exactly 14 bytes: signature(2) + size(4) +
    // reserved(2+2) + pixel offset(4). All little-endian.
    put_le32(f, file_size); // unused by the decoder, kept well-formed
    put_le16(f, 0);
    put_le16(f, 0); // reserved
    put_le32(f, pixel_offset);
    // BITMAPINFOHEADER
    put_le32(f, 40);
    put_le32(f, static_cast<uint32_t>(w));
    put_le32(f, static_cast<uint32_t>(h)); // positive => bottom-up
    put_le16(f, 1);
    put_le16(f, static_cast<uint16_t>(bpp));
    put_le32(f, 0); // BI_RGB
    put_le32(f, data_size);
    put_le32(f, 0);
    put_le32(f, 0);
    put_le32(f, 0);
    put_le32(f, 0);

    // Rows bottom-up, each padded to 4 bytes.
    for (int y = h - 1; y >= 0; --y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t* src =
                top_down_bgr.data() +
                (static_cast<size_t>(y) * w + x) * (bpp / 8);
            f.insert(f.end(), src, src + (bpp / 8));
        }
        for (int pad = w * (bpp / 8); pad < row_bytes; ++pad) f.push_back(0);
    }
    return f;
}

} // namespace

TEST(BmpDecodeTest, Bit24AndBit32) {
    constexpr int kW = 3, kH = 2;
    // Top-down BGR source: distinct values per pixel.
    std::vector<uint8_t> bgr24;
    const uint8_t src24[2][3][3] = { // [row][col][B,G,R]
        {{11, 22, 33}, {44, 55, 66}, {77, 88, 99}},
        {{100, 110, 120}, {130, 140, 150}, {160, 170, 180}},
    };
    for (int y = 0; y < kH; ++y)
        for (int x = 0; x < kW; ++x) {
            bgr24.push_back(src24[y][x][0]);
            bgr24.push_back(src24[y][x][1]);
            bgr24.push_back(src24[y][x][2]);
        }

    const std::vector<uint8_t> bmp = make_bmp(kW, kH, 24, bgr24);
    const render::Image img = render::decode_bmp(bmp.data(), bmp.size());
    ASSERT_TRUE(img.valid());
    EXPECT_EQ(img.width, kW);
    EXPECT_EQ(img.height, kH);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const uint8_t* p = img.rgba.data() + (static_cast<size_t>(y) * kW + x) * 4;
            // BGR -> RGBA swap; bottom-up storage must flip to top-down.
            EXPECT_EQ(p[0], src24[y][x][2]); // R
            EXPECT_EQ(p[1], src24[y][x][1]); // G
            EXPECT_EQ(p[2], src24[y][x][0]); // B
            EXPECT_EQ(p[3], 255);
        }
    }

    // 32-bit: BGRA with an explicit alpha channel.
    std::vector<uint8_t> bgra;
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            bgra.push_back(static_cast<uint8_t>(x * 10));       // B
            bgra.push_back(static_cast<uint8_t>(y * 20));       // G
            bgra.push_back(static_cast<uint8_t>((x + y) * 30)); // R
            bgra.push_back(static_cast<uint8_t>(200 - x * 50)); // A
        }
    }
    const std::vector<uint8_t> bmp32 = make_bmp(kW, kH, 32, bgra);
    const render::Image img32 = render::decode_bmp(bmp32.data(), bmp32.size());
    ASSERT_TRUE(img32.valid());
    EXPECT_EQ(img32.width, kW);
    EXPECT_EQ(img32.height, kH);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const uint8_t* p =
                img32.rgba.data() + (static_cast<size_t>(y) * kW + x) * 4;
            EXPECT_EQ(p[0], static_cast<uint8_t>((x + y) * 30)); // R
            EXPECT_EQ(p[1], static_cast<uint8_t>(y * 20));       // G
            EXPECT_EQ(p[2], static_cast<uint8_t>(x * 10));       // B
            EXPECT_EQ(p[3], static_cast<uint8_t>(200 - x * 50)); // A
        }
    }

    // Garbage BMPs are rejected, not crashed on.
    EXPECT_FALSE(render::decode_bmp(bmp.data(), 10).valid());
    std::vector<uint8_t> truncated = bmp;
    truncated.resize(truncated.size() / 2);
    EXPECT_FALSE(render::decode_bmp(truncated.data(), truncated.size()).valid());
}

// ---------------------------------------------------------------------------
// load_image_file magic sniffing
// ---------------------------------------------------------------------------

TEST(ImageFileTest, LoadImageFileSniffsMagic) {
    constexpr int kW = 4, kH = 4;
    std::vector<uint8_t> rgba(static_cast<size_t>(kW) * kH * 4);
    for (size_t i = 0; i < rgba.size(); i += 4) {
        rgba[i] = 200;     // R
        rgba[i + 1] = 100; // G
        rgba[i + 2] = 50;  // B
        rgba[i + 3] = 255;
    }

    const std::string png_path = temp_path("sniff.png");
    ASSERT_TRUE(debug::write_png_rgba(png_path, kW, kH, rgba));
    const render::Image from_png = render::load_image_file(png_path);
    std::remove(png_path.c_str());
    EXPECT_TRUE(from_png.valid());
    ASSERT_EQ(from_png.rgba.size(), rgba.size());
    EXPECT_EQ(from_png.rgba, rgba);

    const std::vector<uint8_t> bgr(kW * kH * 3, 0);
    const std::string bmp_path = temp_path("sniff.bmp");
    ASSERT_TRUE(write_file(bmp_path, make_bmp(kW, kH, 24, bgr)));
    const render::Image from_bmp = render::load_image_file(bmp_path);
    std::remove(bmp_path.c_str());
    EXPECT_TRUE(from_bmp.valid());
    EXPECT_EQ(from_bmp.width, kW);
    EXPECT_EQ(from_bmp.height, kH);

    // Missing path and unknown format.
    EXPECT_FALSE(render::load_image_file("mgui_test_image_definitely_missing.png").valid());
    const std::string txt_path = temp_path("sniff.txt");
    ASSERT_TRUE(write_file(txt_path, {'n', 'o', 't', ' ', 'a', 'n', ' ', 'i', 'm', 'a', 'g', 'e'}));
    EXPECT_FALSE(render::load_image_file(txt_path).valid());
    std::remove(txt_path.c_str());
}