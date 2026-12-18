#include "mgui/render/font_atlas.hpp"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace mgui::render {

namespace {

constexpr int kCols = 32; // atlas columns (rows grow with the codepoint set)
constexpr int kPad = 3;   // padding inside each glyph cell

// Common-subset CJK Unified Ideographs (curated high-frequency list, UTF-8;
// the file is compiled with /utf-8). Not the full 20k ideograph block: a
// full bake would need a multi-thousand-row atlas and heavy startup cost.
// Hiragana/Katakana are covered as full ranges in covered_codepoints().
// C++23: u8"" literals are char8_t[], so the table keeps that type and the
// decoder casts to bytes.
constexpr char8_t kCommonCjkUtf8[] =
    // numbers / measure
    u8"一二三四五六七八九十百千万亿零壹俩半整第几数倍份次回遍趟顿件张台座架个只条根株棵颗粒滴杯碗盘盒袋包捆扎"
    // people / pronouns / kinship
    u8"人们你我是他她它咱您自己某各众娃娃儿童婴儿母父爹娘兄弟姐姐妹哥嫂叔伯舅姨姑娘爷奶亲戚友邻客主宾王帝皇后妃官吏兵帅将军士民公共私男女老少"
    // core function words
    u8"的和与或及等不无为以于之其此该些每很更最太也还又再才只就便却而但因此所以如果虽然然而并且或者以及关于对于根据通过随着"
    // size / quality / degree
    u8"大小多少长短高低下内外里间边好坏对错真假美恶温凉冷热暖深浅宽广轻重快慢新旧幼全"
    // time
    u8"年月日号周天今明昨时分秒点刻早晚午夜上午午下午现在过去未来时期季节春夏秋冬"
    // motion
    u8"来去进出入回过达到往向从经过走跑跳飞行停站坐卧躺爬滚移动搬运载返回"
    // speech
    u8"说话讲谈论问答告诉呼叫喊鸣读写字记录载抄译释说明诉"
    // sight / sound
    u8"看见视望观瞧盯亮暗黑白红黄蓝绿青紫灰棕粉金银铁铜听闻唱歌声音乐响静噪"
    // food
    u8"吃喝餐饭菜食物味道香甜苦辣咸香臭"
    // mind
    u8"想思考虑念忆忘记懂悟知识觉察"
    // work / making
    u8"做作干办处理搞弄完成就毕终始终初继续始"
    // trade
    u8"买卖售购租借付交送收领取拿放藏存储"
    // feeling / health
    u8"爱喜怒哀悲欢欢乐愁忧惊怕恐急忙闲累倦病疼痛健康安全危险"
    // study
    u8"学习教育训练试考校班级课本纸笔墨水文字词句章篇报刊杂志"
    // work places / world
    u8"工厂场所地区域城镇村省县国世界球宇宙星空"
    // nature
    u8"空气水火土木石山川河湖海江浪波流风雷电虹霜雾云晴"
    // structures
    u8"门窗墙屋房楼层室厅厨房床桌椅凳柜架灯"
    // devices
    u8"电话视电脑机器仪表具材料"
    // transport
    u8"车船飞机铁路桥港湾道路街巷"
    // money
    u8"钱币价值费成本利润税账单票券卡"
    // clothing
    u8"衣服裤裙帽鞋袜带扣布绸缎皮毛革"
    // body
    u8"体身心头脸眼睛耳朵鼻子口舌牙齿唇喉颈肩胸背腰腹手指掌臂肘腿脚膝踝血骨肉发眉"
    // hand actions
    u8"推拉打拍捏握抓扔抛投接递传举抬抱挑担提按压摸敲撞击碰触咬嚼吞咽吐尝品"
    // state / control
    u8"开关闭合张收启封锁钥匙键"
    // rest / life
    u8"睡醒梦息死亡生存活命"
    // direction
    u8"东西南北阴阳"
    // plants
    u8"树林森木枝叶根花草菌苔竹松柏杨柳桃杏梨果种栽培"
    // animals
    u8"鸟兽虫鱼虾蟹蛇虎兔马牛羊猪狗猫狼熊鹿象猴鸡鸭鹅鹰雀燕鸽"
    // colors (some repeated intentionally kept unique below)
    u8"橙褐"
    // adverbs / modals
    u8"非常极其稍微几乎差不多一定肯定可能应该必须可以能够需要愿意"
    // particles / questions
    u8"吗呢吧啊呀哦嘛哟哼"
    // common verbs (compound-word heads)
    u8"开始结束失败成功希望同意反对支持参加加入比较类似别同特别普通重要主要次要全部整个某些任何每个各"
    u8"点击选择确定取消返回保存打开新建删除修改编辑复制剪切粘贴寻找等待打算计划感觉觉得认为了解明白理解尝试努力"
    // nouns frequent in UI / docs
    u8"事情问题务业行动作品产商品会期项目计划方案意见想法方法步骤规则制度法律政府公司团队组织"
    u8"网络链接数据库文件程序代码系统软件硬件消息信息内容标题名称代号编号版本"
    u8"太阳月亮地球金星水星火星气候天气"
    // misc high-frequency
    u8"让使令对由于因为所被把将已未"
    u8"中" // anchor: always covered (test target)
    ;

// Decodes a NUL-terminated UTF-8 string into codepoints (BMP-safe subset;
// the embedded table is BMP-only).
std::vector<char32_t> decode_utf8_table(const char8_t* s) {
    std::vector<char32_t> out;
    const unsigned char* p =
        reinterpret_cast<const unsigned char*>(s);
    while (*p) {
        unsigned char b = *p++;
        char32_t cp = 0;
        int n = 0;
        if (b < 0x80) {
            cp = b;
        } else if ((b & 0xE0) == 0xC0) {
            cp = b & 0x1F; n = 1;
        } else if ((b & 0xF0) == 0xE0) {
            cp = b & 0x0F; n = 2;
        } else if ((b & 0xF8) == 0xF0) {
            cp = b & 0x07; n = 3;
        } else {
            continue; // invalid lead byte: skip
        }
        for (int k = 0; k < n && *p; ++k) {
            cp = (cp << 6) | (*p++ & 0x3F);
        }
        out.push_back(cp);
    }
    return out;
}

// Full coverage set: ASCII 32..126 + Hiragana + Katakana + common CJK
// subset, sorted and deduplicated. codepoints_[0] is always 32 (space),
// which the fallback path in glyph() relies on.
const std::vector<char32_t>& covered_codepoints() {
    static const std::vector<char32_t> kSet = [] {
        std::vector<char32_t> cps;
        auto add_range = [&cps](char32_t a, char32_t b) {
            for (char32_t c = a; c <= b; ++c) cps.push_back(c);
        };
        add_range(FontAtlas::kFirstChar, FontAtlas::kLastChar);
        add_range(0x3041, 0x3096); // Hiragana
        add_range(0x30A1, 0x30FF); // Katakana (includes U+30FB and U+30FC)
        for (char32_t cp : decode_utf8_table(kCommonCjkUtf8)) {
            cps.push_back(cp);
        }
        std::sort(cps.begin(), cps.end());
        cps.erase(std::unique(cps.begin(), cps.end()), cps.end());
        return cps;
    }();
    return kSet;
}

// Encodes `cp` into `buf` (returns length in wchar_t units). The coverage
// set is BMP-only, but surrogate handling keeps this correct if it grows.
int encode_cp(char32_t cp, wchar_t* buf) {
    if (cp < 0x10000) {
        buf[0] = static_cast<wchar_t>(cp);
        return 1;
    }
    cp -= 0x10000;
    buf[0] = static_cast<wchar_t>(0xD800 + (cp >> 10));
    buf[1] = static_cast<wchar_t>(0xDC00 + (cp & 0x3FF));
    return 2;
}

} // namespace

bool FontAtlas::covers(char32_t cp) const {
    if (codepoints_.empty()) return false;
    return std::binary_search(codepoints_.begin(), codepoints_.end(), cp);
}

bool FontAtlas::bake(const wchar_t* face, int pixel_size) {
    if (pixel_size <= 0) return false;
    pixel_size_ = pixel_size;

    const std::vector<char32_t>& cps = covered_codepoints();
    const int glyph_count = static_cast<int>(cps.size());

    HDC screen_dc = GetDC(nullptr);
    if (!screen_dc) return false;
    HDC dc = CreateCompatibleDC(screen_dc);
    if (!dc) {
        ReleaseDC(nullptr, screen_dc);
        return false;
    }

    HFONT font = CreateFontW(
        -pixel_size, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, FF_DONTCARE, face);
    if (!font) {
        DeleteDC(dc);
        ReleaseDC(nullptr, screen_dc);
        return false;
    }

    HFONT old_font = static_cast<HFONT>(SelectObject(dc, font));

    TEXTMETRICW tm = {};
    GetTextMetricsW(dc, &tm);

    // Cell must hold ascent + descent + padding on both sides. CJK glyphs
    // come from a GDI-linked fallback font whose em box can exceed the
    // requested face's metrics, so also measure a sample CJK glyph and
    // keep the larger height (prevents top/bottom clipping).
    int content_h = tm.tmAscent + tm.tmDescent;
    {
        wchar_t sample[2];
        const int slen = encode_cp(0x4E2D, sample); // U+4E2D 中
        SIZE sz = {};
        if (GetTextExtentPoint32W(dc, sample, slen, &sz)) {
            content_h = std::max(content_h, static_cast<int>(sz.cy));
        }
    }
    cell_ = ((content_h + 2 * kPad) + 3) & ~3; // round up to multiple of 4
    const int rows = (glyph_count + kCols - 1) / kCols;
    atlas_w_ = kCols * cell_;
    atlas_h_ = rows * cell_;

    // Top-down 32bpp DIB section to render into.
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = atlas_w_;
    bmi.bmiHeader.biHeight = -atlas_h_; // negative => top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        SelectObject(dc, old_font);
        DeleteObject(font);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen_dc);
        return false;
    }
    HBITMAP old_bmp = static_cast<HBITMAP>(SelectObject(dc, dib));

    std::memset(bits, 0,
                static_cast<size_t>(atlas_w_) * atlas_h_ * 4);
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);

    // Per-glyph advances. ASCII stays on the TrueType ABC widths (exact);
    // everything else (kana, CJK) uses extent width, which is what the
    // GDI font linker actually lays out.
    ABC abc[FontAtlas::kLastChar - FontAtlas::kFirstChar + 1] = {};
    const bool abc_ok =
        GetCharABCWidthsW(dc, FontAtlas::kFirstChar, FontAtlas::kLastChar,
                          abc);

    const float baseline_offset = static_cast<float>(kPad + tm.tmAscent);

    codepoints_ = cps;
    glyphs_.assign(glyph_count, GlyphInfo{});
    for (int i = 0; i < glyph_count; ++i) {
        const char32_t cp = cps[static_cast<size_t>(i)];

        wchar_t ch[2];
        const int clen = encode_cp(cp, ch);
        TextOutW(dc, (i % kCols) * cell_ + kPad, (i / kCols) * cell_ + kPad,
                 ch, clen);

        float advance = static_cast<float>(pixel_size);
        if (abc_ok && cp >= FontAtlas::kFirstChar &&
            cp <= FontAtlas::kLastChar) {
            const ABC& a = abc[cp - FontAtlas::kFirstChar];
            advance = static_cast<float>(a.abcA + a.abcB + a.abcC);
        } else {
            SIZE sz = {};
            if (GetTextExtentPoint32W(dc, ch, clen, &sz)) {
                advance = static_cast<float>(sz.cx);
            }
        }

        GlyphInfo& g = glyphs_[static_cast<size_t>(i)];
        g.advance = advance;
        g.baseline_offset = baseline_offset;
        g.cell_w = static_cast<float>(cell_);
        g.cell_h = static_cast<float>(cell_);
        // Half-pixel inset so bilinear filtering never samples neighbors.
        const float inv_w = 1.0f / static_cast<float>(atlas_w_);
        const float inv_h = 1.0f / static_cast<float>(atlas_h_);
        const int cx = (i % kCols) * cell_;
        const int cy = (i / kCols) * cell_;
        g.u0 = (static_cast<float>(cx) + 0.5f) * inv_w;
        g.v0 = (static_cast<float>(cy) + 0.5f) * inv_h;
        g.u1 = (static_cast<float>(cx + cell_) - 0.5f) * inv_w;
        g.v1 = (static_cast<float>(cy + cell_) - 0.5f) * inv_h;
    }

    // Extract coverage (white text on black => red channel is coverage).
    rgba_.resize(static_cast<size_t>(atlas_w_) * atlas_h_ * 4);
    const uint8_t* src = static_cast<const uint8_t*>(bits);
    for (size_t p = 0; p < rgba_.size(); p += 4) {
        rgba_[p + 0] = 255;
        rgba_[p + 1] = 255;
        rgba_[p + 2] = 255;
        rgba_[p + 3] = src[p + 0];
    }

    SelectObject(dc, old_bmp);
    SelectObject(dc, old_font);
    DeleteObject(dib);
    DeleteObject(font);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen_dc);
    return true;
}

const FontAtlas* FontAtlasCache::ensure(const wchar_t* face, int pixel_size) {
    auto it = atlases_.find(pixel_size);
    if (it != atlases_.end()) return it->second.get();
    auto atlas = std::make_unique<FontAtlas>();
    if (!atlas->bake(face, pixel_size)) return nullptr;
    const FontAtlas* raw = atlas.get();
    atlases_[pixel_size] = std::move(atlas);
    return raw;
}

const FontAtlas* FontAtlasCache::find(int pixel_size) const {
    auto it = atlases_.find(pixel_size);
    return it != atlases_.end() ? it->second.get() : nullptr;
}

std::vector<int> FontAtlasCache::sizes() const {
    std::vector<int> out;
    out.reserve(atlases_.size());
    for (const auto& [size, atlas] : atlases_) out.push_back(size);
    return out;
}

} // namespace mgui::render