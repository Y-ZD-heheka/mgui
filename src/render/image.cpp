#include "mgui/render/image.hpp"

#include <cstdlib>
#include <cstring>

namespace mgui::render {

namespace {

// ---------------------------------------------------------------------------
// Shared helpers
// ---------------------------------------------------------------------------

Image invalid_image() { return Image{}; }

uint32_t read_be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

uint32_t read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t read_le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

// Standard CRC-32 (PNG chunk checksums), same polynomial as png_writer.cpp.
uint32_t crc32_compute(const uint8_t* data, size_t len) {
    static uint32_t table[256];
    static bool initialized = false;
    if (!initialized) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) {
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            }
            table[i] = c;
        }
        initialized = true;
    }
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    }
    return ~crc;
}

// ---------------------------------------------------------------------------
// Minimal zlib/deflate inflater (stored + fixed + dynamic Huffman)
// ---------------------------------------------------------------------------

struct BitReader {
    const uint8_t* data;
    size_t size;
    size_t byte_pos = 0;
    uint32_t bitbuf = 0;
    int bitcnt = 0;
    bool error = false;

    int take(int n) {
        while (bitcnt < n) {
            if (byte_pos >= size) {
                error = true;
                return 0;
            }
            bitbuf |= static_cast<uint32_t>(data[byte_pos++]) << bitcnt;
            bitcnt += 8;
        }
        const uint32_t v = bitbuf & ((n == 32) ? 0xFFFFFFFFu : ((1u << n) - 1u));
        bitbuf >>= n;
        bitcnt -= n;
        return static_cast<int>(v);
    }

    void align_byte() {
        bitbuf = 0;
        bitcnt = 0;
    }
};

// Canonical Huffman decode table built from code lengths.
struct HuffmanTable {
    // Simple bit-walk decoding: counts[code_len] / symbols sorted by
    // (code_len, symbol), decoded with the canonical "peel" algorithm.
    std::vector<uint16_t> counts; // counts[len] = number of codes of that length
    std::vector<uint16_t> symbols;

    bool build(const uint8_t* lengths, size_t n) {
        counts.assign(16, 0);
        for (size_t i = 0; i < n; ++i) counts[lengths[i]]++;
        if (counts[0] == static_cast<uint16_t>(n)) return true; // empty tree

        // Over-subscribed or incomplete codes are rejected by the caller
        // implicitly through decode failures; we only sanity-check lengths.
        std::vector<uint16_t> offsets(16, 0);
        for (int len = 1; len < 15; ++len) {
            offsets[len + 1] = static_cast<uint16_t>(offsets[len] + counts[len]);
        }
        symbols.assign(n, 0);
        for (size_t i = 0; i < n; ++i) {
            if (lengths[i]) symbols[offsets[lengths[i]]++] = static_cast<uint16_t>(i);
        }
        return true;
    }

    // Decodes one symbol; returns -1 on malformed stream.
    int decode(BitReader& br) const {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len <= 15; ++len) {
            code |= br.take(1);
            if (br.error) return -1;
            const int count = counts[len];
            if (code - first < count) {
                return symbols[index + (code - first)];
            }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        return -1; // over-long code
    }
};

// Length/distance base values and extra bits (deflate RFC 1951 section 3.2.5).
constexpr int kLenBase[29] = {3,  4,  5,  6,  7,  8,  9,  10,  11,  13,
                              15, 17, 19, 23, 27, 31, 35, 43,  51,  59,
                              67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr int kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1,
                               1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
                               4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr int kDistBase[30] = {1,    2,    3,    4,    5,    7,     9,     13,
                               17,   25,   33,   49,   65,   97,    129,   193,
                               257,  385,  513,  769,  1025, 1537,  2049,  3073,
                               4097, 6145, 8193, 12289, 16385, 24577};
constexpr int kDistExtra[30] = {0, 0, 0,  0,  1,  1,  2,  2,
                                3, 3, 4,  4,  5,  5,  6,  6,
                                7, 7, 8,  8,  9,  9,  10, 10,
                                11, 11, 12, 12, 13, 13};

bool inflate(const uint8_t* src, size_t src_size, std::vector<uint8_t>& out,
             size_t expected_size) {
    BitReader br{src, src_size};
    out.clear();
    out.reserve(expected_size);

    // Per-block fixed tables (built once per fixed-Huffman block).
    HuffmanTable fixed_lit, fixed_dist;
    bool fixed_built = false;
    auto build_fixed = [&] {
        if (fixed_built) return;
        uint8_t lens[288];
        for (int i = 0; i < 144; ++i) lens[i] = 8;
        for (int i = 144; i < 256; ++i) lens[i] = 9;
        for (int i = 256; i < 280; ++i) lens[i] = 7;
        for (int i = 280; i < 288; ++i) lens[i] = 8;
        fixed_lit.build(lens, 288);
        uint8_t dlint[30];
        for (int i = 0; i < 30; ++i) dlint[i] = 5;
        fixed_dist.build(dlint, 30);
        fixed_built = true;
    };

    for (;;) {
        const int final_block = br.take(1);
        const int type = br.take(2);
        if (br.error) return false;

        if (type == 0) {
            // Stored: skip to byte boundary, read LEN/NLEN, copy.
            br.align_byte();
            if (br.byte_pos + 4 > br.size) return false;
            const uint16_t len = read_le16(src + br.byte_pos);
            const uint16_t nlen = read_le16(src + br.byte_pos + 2);
            br.byte_pos += 4;
            if (len != static_cast<uint16_t>(~nlen)) return false;
            if (br.byte_pos + len > br.size) return false;
            out.insert(out.end(), src + br.byte_pos, src + br.byte_pos + len);
            br.byte_pos += len;
        } else if (type == 1 || type == 2) {
            const HuffmanTable* lit = &fixed_lit;
            const HuffmanTable* dist = &fixed_dist;
            HuffmanTable dyn_lit, dyn_dist;

            if (type == 2) {
                // Dynamic: code-length code lengths, then lit/dist trees.
                const int hlit = br.take(5) + 257;
                const int hdist = br.take(5) + 1;
                const int hclen = br.take(4) + 4;
                if (br.error || hlit > 288 || hdist > 30) return false;
                constexpr uint8_t kClOrder[19] = {16, 17, 18, 0, 8,  7, 9,  6,
                                                  10, 5,  11, 4, 12, 3, 13, 2,
                                                  14, 1,  15};
                uint8_t cl_lens[19] = {};
                for (int i = 0; i < hclen; ++i) cl_lens[kClOrder[i]] = static_cast<uint8_t>(br.take(3));
                HuffmanTable cl_table;
                cl_table.build(cl_lens, 19);

                std::vector<uint8_t> lens;
                lens.reserve(static_cast<size_t>(hlit) + hdist);
                while (static_cast<int>(lens.size()) < hlit + hdist) {
                    const int sym = cl_table.decode(br);
                    if (sym < 0) return false;
                    if (sym < 16) {
                        lens.push_back(static_cast<uint8_t>(sym));
                    } else if (sym == 16) {
                        if (lens.empty()) return false;
                        const int prev = lens.back();
                        int rep = 3 + br.take(2);
                        while (rep--) lens.push_back(static_cast<uint8_t>(prev));
                    } else if (sym == 17) {
                        int rep = 3 + br.take(3);
                        while (rep--) lens.push_back(0);
                    } else { // 18
                        int rep = 11 + br.take(7);
                        while (rep--) lens.push_back(0);
                    }
                    if (br.error) return false;
                }
                if (static_cast<int>(lens.size()) != hlit + hdist) return false;
                dyn_lit.build(lens.data(), static_cast<size_t>(hlit));
                dyn_dist.build(lens.data() + hlit, static_cast<size_t>(hdist));
                lit = &dyn_lit;
                dist = &dyn_dist;
            } else {
                build_fixed();
            }

            // Symbol loop.
            for (;;) {
                const int sym = lit->decode(br);
                if (sym < 0) return false;
                if (sym < 256) {
                    out.push_back(static_cast<uint8_t>(sym));
                } else if (sym == 256) {
                    break; // end of block
                } else {
                    const int li = sym - 257;
                    if (li >= 29) return false;
                    const int length = kLenBase[li] + br.take(kLenExtra[li]);
                    const int dsym = dist->decode(br);
                    if (dsym < 0 || dsym >= 30) return false;
                    const int distance = kDistBase[dsym] + br.take(kDistExtra[dsym]);
                    if (distance > static_cast<int>(out.size())) return false;
                    // Copy (may overlap; byte-by-byte is correct for RLE runs).
                    size_t from = out.size() - static_cast<size_t>(distance);
                    for (int k = 0; k < length; ++k) {
                        out.push_back(out[from + static_cast<size_t>(k)]);
                    }
                }
                if (br.error || out.size() > expected_size * 4 + 4096) return false;
            }
        } else {
            return false; // type 3: reserved
        }

        if (out.size() > expected_size) return false;
        if (final_block) break;
    }

    return out.size() == expected_size;
}

// ---------------------------------------------------------------------------
// PNG decoding
// ---------------------------------------------------------------------------

constexpr uint8_t kPngSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};

int png_channels(uint8_t color_type) {
    switch (color_type) {
        case 0: return 1; // gray
        case 2: return 3; // RGB
        case 3: return 1; // palette index
        case 6: return 4; // RGBA
        default: return 0;
    }
}

// Sanity bounds for decoded dimensions (guards crafted headers from huge
// allocations). 16384^2 RGBA is already 1 GiB; anything larger is rejected.
constexpr uint32_t kMaxDim = 16384;

bool dimension_reject(uint32_t w, uint32_t h) {
    return w == 0 || h == 0 || w > kMaxDim || h > kMaxDim;
}

int paeth_predictor(int a, int b, int c) {
    const int p = a + b - c;
    const int pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
    if (pa <= pb && pa <= pc) return a;
    if (pb <= pc) return b;
    return c;
}

} // namespace

Image decode_png(const uint8_t* data, size_t size) {
    if (!data || size < 8 || std::memcmp(data, kPngSignature, 8) != 0) {
        return invalid_image();
    }

    size_t pos = 8;
    uint32_t width = 0, height = 0;
    uint8_t bit_depth = 0, color_type = 0;
    bool have_ihdr = false;
    std::vector<uint8_t> palette;   // raw PLTE payload (3 bytes/entry)
    std::vector<uint8_t> idat;      // concatenated IDAT payloads
    bool have_idat = false;

    while (pos + 12 <= size) {
        const uint32_t len = read_be32(data + pos);
        const uint8_t* type = data + pos + 4;
        const uint8_t* payload = data + pos + 8;
        // Length sanity: chunk header + payload + CRC must fit.
        if (len > size - pos - 12) return invalid_image();
        const uint32_t stored_crc = read_be32(data + pos + 8 + len);
        if (crc32_compute(data + pos + 4, len + 4) != stored_crc) {
            return invalid_image(); // corrupted chunk
        }
        const size_t next = pos + 12 + len;

        if (!have_ihdr) {
            if (std::memcmp(type, "IHDR", 4) != 0 || len != 13) {
                return invalid_image(); // IHDR must be first
            }
            width = read_be32(payload);
            height = read_be32(payload + 4);
            bit_depth = payload[8];
            color_type = payload[9];
            const uint8_t compression = payload[10];
            const uint8_t filter = payload[11];
            const uint8_t interlace = payload[12];
            if (dimension_reject(width, height)) {
                return invalid_image();
            }
            if (bit_depth != 8) return invalid_image();          // 1/2/4/16 unsupported
            if (compression != 0 || filter != 0) return invalid_image();
            if (interlace != 0) return invalid_image();          // Adam7 unsupported
            if (png_channels(color_type) == 0) return invalid_image();
            have_ihdr = true;
        } else if (std::memcmp(type, "PLTE", 4) == 0) {
            if (color_type != 3) return invalid_image();
            if (len == 0 || len % 3 != 0 || len > 768) return invalid_image();
            palette.assign(payload, payload + len);
        } else if (std::memcmp(type, "IDAT", 4) == 0) {
            if (len == 0) return invalid_image();
            idat.insert(idat.end(), payload, payload + len);
            have_idat = true;
        } else if (std::memcmp(type, "IEND", 4) == 0) {
            break;
        }
        pos = next;
    }

    if (!have_ihdr || !have_idat) return invalid_image();
    if (color_type == 3 && palette.empty()) return invalid_image();

    // Guard against absurd allocations from a crafted header.
    const int channels = png_channels(color_type);
    const size_t raw_size = static_cast<size_t>(height) *
                            (static_cast<size_t>(width) * channels + 1);
    if (raw_size == 0 || raw_size > (size_t(1) << 31)) return invalid_image();

    // zlib stream: 2-byte header then deflate data.
    if (idat.size() < 2) return invalid_image();
    const uint8_t cmf = idat[0], flg = idat[1];
    if ((cmf & 0x0F) != 8) return invalid_image();               // not deflate
    if (((static_cast<uint32_t>(cmf) << 8) | flg) % 31 != 0) {
        return invalid_image();                                  // header check
    }
    if (flg & 0x20) return invalid_image();                      // preset dictionary

    std::vector<uint8_t> raw;
    if (!inflate(idat.data() + 2, idat.size() - 2, raw, raw_size)) {
        return invalid_image();
    }

    // Unfilter scanlines into `raw` (in place is not possible: filters read
    // the reconstructed left/up bytes, so we unfilter into a second buffer).
    const size_t row_bytes = static_cast<size_t>(width) * channels;
    std::vector<uint8_t> recon(raw_size);
    std::vector<uint8_t> prev(row_bytes, 0);
    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t filter = raw[static_cast<size_t>(y) * (row_bytes + 1)];
        const uint8_t* src = raw.data() + static_cast<size_t>(y) * (row_bytes + 1) + 1;
        uint8_t* dst = recon.data() + static_cast<size_t>(y) * row_bytes;
        uint8_t* cur = dst;
        switch (filter) {
            case 0:
                std::memcpy(cur, src, row_bytes);
                break;
            case 1:
                for (size_t i = 0; i < row_bytes; ++i) {
                    const int a = (i >= static_cast<size_t>(channels)) ? cur[i - channels] : 0;
                    cur[i] = static_cast<uint8_t>(src[i] + a);
                }
                break;
            case 2:
                for (size_t i = 0; i < row_bytes; ++i) {
                    cur[i] = static_cast<uint8_t>(src[i] + prev[i]);
                }
                break;
            case 3:
                for (size_t i = 0; i < row_bytes; ++i) {
                    const int a = (i >= static_cast<size_t>(channels)) ? cur[i - channels] : 0;
                    cur[i] = static_cast<uint8_t>(src[i] + (a + static_cast<int>(prev[i])) / 2);
                }
                break;
            case 4:
                for (size_t i = 0; i < row_bytes; ++i) {
                    const int a = (i >= static_cast<size_t>(channels)) ? cur[i - channels] : 0;
                    const int c = (i >= static_cast<size_t>(channels))
                                      ? prev[i - channels]
                                      : 0;
                    cur[i] = static_cast<uint8_t>(
                        src[i] + paeth_predictor(a, prev[i], c));
                }
                break;
            default:
                return invalid_image();
        }
        prev.assign(cur, cur + row_bytes);
    }

    // Convert to top-down RGBA8.
    Image img;
    img.width = static_cast<int>(width);
    img.height = static_cast<int>(height);
    img.rgba.resize(static_cast<size_t>(width) * height * 4);

    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* row = recon.data() + static_cast<size_t>(y) * row_bytes;
        uint8_t* out_row = img.rgba.data() + static_cast<size_t>(y) * width * 4;
        for (uint32_t x = 0; x < width; ++x) {
            uint8_t r = 0, g = 0, b = 0, a = 255;
            switch (color_type) {
                case 0: { // gray
                    const uint8_t v = row[x];
                    r = g = b = v;
                    break;
                }
                case 2: { // RGB
                    r = row[x * 3];
                    g = row[x * 3 + 1];
                    b = row[x * 3 + 2];
                    break;
                }
                case 3: { // palette index
                    const uint8_t idx = row[x];
                    const size_t poff = static_cast<size_t>(idx) * 3;
                    if (poff + 2 >= palette.size()) {
                        return invalid_image(); // index out of range
                    }
                    r = palette[poff];
                    g = palette[poff + 1];
                    b = palette[poff + 2];
                    break;
                }
                case 6: { // RGBA
                    r = row[x * 4];
                    g = row[x * 4 + 1];
                    b = row[x * 4 + 2];
                    a = row[x * 4 + 3];
                    break;
                }
            }
            out_row[x * 4] = r;
            out_row[x * 4 + 1] = g;
            out_row[x * 4 + 2] = b;
            out_row[x * 4 + 3] = a;
        }
    }
    return img;
}

// ---------------------------------------------------------------------------
// BMP decoding
// ---------------------------------------------------------------------------

namespace {

uint32_t le32_at(const uint8_t* d, size_t off, size_t size) {
    if (off + 4 > size) return 0;
    return read_le32(d + off);
}

} // namespace

Image decode_bmp(const uint8_t* data, size_t size) {
    if (!data || size < 14 + 40) return invalid_image();
    if (data[0] != 'B' || data[1] != 'M') return invalid_image();

    const uint32_t pixel_offset = read_le32(data + 10);
    const uint32_t dib_size = read_le32(data + 14);
    if (dib_size < 40) return invalid_image(); // BITMAPINFOHEADER only (v3+)

    const int32_t w = static_cast<int32_t>(le32_at(data, 18, size));
    const int32_t h_raw = static_cast<int32_t>(le32_at(data, 22, size));
    const uint16_t planes = read_le16(data + 26);
    const uint16_t bpp = read_le16(data + 28);
    const uint32_t compression = le32_at(data, 30, size);

    if (planes != 1) return invalid_image();
    if (compression != 0) return invalid_image(); // BI_RGB only
    if (bpp != 24 && bpp != 32) return invalid_image();
    if (w <= 0 || h_raw == 0) return invalid_image();

    const bool top_down = h_raw < 0;
    const uint32_t height = top_down
                                ? static_cast<uint32_t>(-static_cast<int64_t>(h_raw))
                                : static_cast<uint32_t>(h_raw);
    if (dimension_reject(static_cast<uint32_t>(w), height)) return invalid_image();

    const uint32_t bytes_per_pixel = bpp / 8;
    const uint32_t row_padded =
        ((w * bpp + 31) / 32) * 4; // rows padded to 4-byte boundaries
    if (pixel_offset < 14 + dib_size) return invalid_image();
    if (static_cast<uint64_t>(pixel_offset) +
            static_cast<uint64_t>(row_padded) * height >
        static_cast<uint64_t>(size)) {
        return invalid_image(); // truncated pixel data
    }

    Image img;
    img.width = static_cast<int>(w);
    img.height = static_cast<int>(height);
    img.rgba.resize(static_cast<size_t>(w) * height * 4);

    for (uint32_t y = 0; y < height; ++y) {
        // BMP rows are bottom-up unless the height is negative (top-down).
        const uint32_t src_y = top_down ? y : (height - 1 - y);
        const uint8_t* row = data + pixel_offset + static_cast<size_t>(src_y) * row_padded;
        uint8_t* dst = img.rgba.data() + static_cast<size_t>(y) * w * 4;
        for (uint32_t x = 0; x < static_cast<uint32_t>(w); ++x) {
            const uint8_t* px = row + static_cast<size_t>(x) * bytes_per_pixel;
            // BMP stores BGR(A); output is RGBA.
            dst[x * 4] = px[2];
            dst[x * 4 + 1] = px[1];
            dst[x * 4 + 2] = px[0];
            dst[x * 4 + 3] = (bpp == 32) ? px[3] : 255;
        }
    }
    return img;
}

// ---------------------------------------------------------------------------
// File loading
// ---------------------------------------------------------------------------

Image load_image_file(const std::string& path) {
    FILE* f = nullptr;
    fopen_s(&f, path.c_str(), "rb");
    if (!f) return invalid_image();

    std::vector<uint8_t> data;
    uint8_t buf[8192];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        data.insert(data.end(), buf, buf + n);
        if (data.size() > (size_t(1) << 28)) break; // 256 MiB cap
    }
    const bool bad = ferror(f) != 0;
    fclose(f);
    if (bad || data.empty()) return invalid_image();

    if (data.size() >= 8 && std::memcmp(data.data(), kPngSignature, 8) == 0) {
        return decode_png(data.data(), data.size());
    }
    if (data.size() >= 2 && data[0] == 'B' && data[1] == 'M') {
        return decode_bmp(data.data(), data.size());
    }
    return invalid_image();
}

} // namespace mgui::render