#include "openbl/game/terminal_display.hpp"

#include <algorithm>
#include <cstring>

namespace openbl::game {

TerminalDisplay::TerminalDisplay(int columns, int rows)
    : columns_(std::clamp(columns, 4, kMaxColumns)), rows_(std::clamp(rows, 2, kMaxRows)) {
    cells_.fill(kBlank);
}

void TerminalDisplay::margins(int left, int right) {
    // 0x100c7e60: each within the screen, and both pulled in a column at a
    // time until two columns and more lie between them.
    for (;;) {
        left = std::clamp(left, 0, columns_ - 1);
        right = std::clamp(right, 0, columns_ - 1);
        if (left + right < columns_ - 2 || (left == 0 && right == 0)) {
            break;
        }
        --left;
        --right;
    }
    left_ = left;
    right_ = right;
}

void TerminalDisplay::clear() {
    cursor_shown_ = false;
    const std::uint8_t blank = attribute_ | 0x20;
    cells_.fill(static_cast<std::uint16_t>(blank << 8 | blank));
    y_ = 0;
    x_ = left_;
}

void TerminalDisplay::cursor(int x, int y) {
    cursor_shown_ = false;
    x_ = std::clamp(left_ + x, 0, columns_ - 1);
    y_ = std::clamp(y, 0, rows_ - 1);
}

void TerminalDisplay::scroll(int rows) {
    cursor_shown_ = false;
    if (rows < 1) {
        return;
    }
    if (rows >= rows_) {
        clear();
        return;
    }
    const std::size_t shift = static_cast<std::size_t>(rows) * kMaxColumns;
    const std::size_t kept = static_cast<std::size_t>(rows_ - rows) * kMaxColumns;
    std::memmove(cells_.data(), cells_.data() + shift, kept * sizeof(std::uint16_t));
    const std::uint8_t blank = attribute_ | 0x20;
    std::fill(cells_.begin() + static_cast<std::ptrdiff_t>(kept),
              cells_.begin() + static_cast<std::ptrdiff_t>(kept + shift), static_cast<std::uint16_t>(blank << 8 | blank));
    y_ = std::clamp(y_ - rows, 0, rows_ - 1);
}

void TerminalDisplay::put(int c) {
    c &= 0xFF;
    if (c == '\r' || c == '\n') {
        ++y_;
        x_ = left_;
        if (y_ >= rows_ - 1) {
            scroll(1);
            y_ = rows_ - 1;
        }
        return;
    }
    if (c < 0x1B || c == 0x7F) {
        return; // (0x7F rubs out; OpenBL prints a line anew instead.)
    }
    if (x_ >= columns_) {
        put('\n');
    }
    // An accented letter goes in the high byte, the video bit alone under it.
    const std::uint16_t value = c > 0x7F ? static_cast<std::uint16_t>(c << 8 | attribute_)
                                         : static_cast<std::uint16_t>(c | attribute_);
    cells_[static_cast<std::size_t>(y_ * kMaxColumns + x_)] = value;
    ++x_;
}

void TerminalDisplay::print(std::string_view text) {
    cursor_shown_ = false;
    const int limit = columns_ - right_;
    std::size_t i = 0;
    while (i < text.size()) {
        // The word here: up to a space, a line's end or the text's.
        std::size_t n = 0;
        while (i + n < text.size() && text[i + n] != '\r' && text[i + n] != '\n' && text[i + n] != ' ' &&
               text[i + n] != '\0') {
            ++n;
        }
        const int length = static_cast<int>(n);
        if (x_ + length > limit && left_ + length < limit) {
            put('\n');
        }
        for (; n > 0; --n) {
            put(static_cast<unsigned char>(text[i++]));
        }
        if (i >= text.size() || text[i] == '\0') {
            break;
        }
        if (!(x_ >= limit && text[i] == ' ')) {
            put(static_cast<unsigned char>(text[i]));
        }
        ++i;
    }
}

std::vector<std::string> TerminalDisplay::lines() const {
    std::vector<std::string> out(static_cast<std::size_t>(rows_));
    for (int y = 0; y < rows_; ++y) {
        std::string& line = out[static_cast<std::size_t>(y)];
        for (int x = 0; x < columns_; ++x) {
            const std::uint16_t c = cell(x, y);
            const char ch = c > 0xFF && c != kBlank ? '?' : static_cast<char>(c & 0x7F);
            line += ch >= 0x20 ? ch : ' ';
        }
        while (!line.empty() && line.back() == ' ') {
            line.pop_back();
        }
    }
    return out;
}

// The font.

namespace {

// What client.dll holds after the font, should a copy of it differ there.
constexpr std::array<TerminalFont::Scheme, 4> kSchemes{{
    {0x1F7F1F, 0xA0FFA0, 0x5F005F, 0xE080E0, 0},        // Green, its odd dots purple.
    {0x7F3F00, 0xFFC080, 0x003F7F, 0x80C0FF, 0},        // Amber, its odd dots blue.
    {0x503000, 0x976000, 0x503000, 0x976000, 0x181000}, // Amber.
    {0x003F00, 0x20A730, 0x003F00, 0x20A730, 0x001800}, // Green.
}};
constexpr std::array<std::uint8_t, 45> kExtended{
    0xC0, 0xC1, 0xC4, 0xC8, 0xC9, 0xC6, 0x8C, 0xCC, 0xCD, 0xD1, 0xD2, 0xD3, 0xD6, 0xD9, 0xDA,
    0xDC, 0xDF, 0xE0, 0xE1, 0xE2, 0xE4, 0xE7, 0xE8, 0xE9, 0xEA, 0xEB, 0xE6, 0x9C, 0xEC, 0xED,
    0xEE, 0xEF, 0xF1, 0xF2, 0xF3, 0xF4, 0xF6, 0xF9, 0xFA, 0xFB, 0xFC, 0x80, 0xA3, 0xA1, 0xBF};

std::uint32_t dword(std::span<const std::uint8_t> data, std::size_t at) {
    return static_cast<std::uint32_t>(data[at]) | static_cast<std::uint32_t>(data[at + 1]) << 8 |
           static_cast<std::uint32_t>(data[at + 2]) << 16 | static_cast<std::uint32_t>(data[at + 3]) << 24;
}

} // namespace

std::optional<TerminalFont> TerminalFont::find(std::span<const std::uint8_t> dll) {
    // '@' and 'A', the 38th and 39th glyphs.
    static constexpr std::uint8_t kMark[16] = {0x38, 0x44, 0x54, 0x5C, 0x58, 0x40, 0x38, 0x00,
                                               0x10, 0x28, 0x44, 0x44, 0x7C, 0x44, 0x44, 0x00};
    const auto at = std::search(dll.begin(), dll.end(), std::begin(kMark), std::end(kMark));
    const std::size_t before = 37 * 8;
    if (at == dll.end() || static_cast<std::size_t>(at - dll.begin()) < before) {
        return std::nullopt;
    }
    const std::size_t start = static_cast<std::size_t>(at - dll.begin()) - before;
    TerminalFont font;
    if (start + font.glyphs.size() > dll.size()) {
        return std::nullopt;
    }
    std::copy_n(dll.begin() + static_cast<std::ptrdiff_t>(start), font.glyphs.size(), font.glyphs.begin());
    // The colour schemes follow the glyphs.
    font.schemes = kSchemes;
    const std::size_t schemes = start + font.glyphs.size();
    if (schemes + 80 <= dll.size() && dword(dll, schemes) == kSchemes[0].halo) {
        for (std::size_t k = 0; k < 4; ++k) {
            font.schemes[k] = {dword(dll, schemes + k * 20), dword(dll, schemes + k * 20 + 4),
                               dword(dll, schemes + k * 20 + 8), dword(dll, schemes + k * 20 + 12),
                               dword(dll, schemes + k * 20 + 16)};
        }
    }
    font.extended = kExtended;
    return font;
}

int TerminalFont::glyph(std::uint16_t cell) const {
    if (cell > 0xFF && cell != TerminalDisplay::kBlank) {
        const auto it = std::find(extended.begin(), extended.end(), static_cast<std::uint8_t>(cell >> 8));
        return it == extended.end() ? 0 : 0x65 + static_cast<int>(it - extended.begin());
    }
    const int g = (cell & 0x7F) - 0x1B;
    return g < 0 ? g + 0x40 : g;
}

std::vector<std::uint8_t> paint_terminal(const TerminalDisplay& display, const TerminalFont& font, int scheme,
                                         bool cursor) {
    constexpr int kSize = kTerminalTexture;
    constexpr int kCursorGlyph = 0x44; // '_'.
    std::vector<std::uint32_t> buffer(static_cast<std::size_t>(kSize) * kSize, 0);
    const int columns = display.columns(), rows = display.rows();
    // The text in the middle: a cell 14 texels by 16.
    const int x0 = (kSize - columns * 14) / 2, y0 = (kSize - rows * 16) / 2;
    const TerminalFont::Scheme& s = font.schemes[static_cast<std::size_t>(std::clamp(scheme, 0, 3))];
    const int cursor_x = cursor && display.cursor_shown() ? std::clamp(display.cursor_x(), 0, columns - 1) : -1;
    const int cursor_y = cursor && display.cursor_shown() ? std::clamp(display.cursor_y(), 0, rows - 1) : -1;
    const auto at = [&](int x, int y) -> std::uint32_t& {
        return buffer[static_cast<std::size_t>(std::clamp(y, 0, kSize - 1)) * kSize +
                      static_cast<std::size_t>(std::clamp(x, 0, kSize - 1))];
    };
    for (int y = 0; y < rows * 16; y += 2) {
        const int line = y0 + y, glyph_row = (y >> 1) & 7, row = y >> 4;
        // The dots: two texels each in the dot's colour, a halo to either
        // side, added where dots meet; the colours of even and odd dots
        // differ in two of the schemes (an Apple II's fringes).
        std::uint32_t halo = s.halo, dot = s.dot;
        int x = x0;
        for (int column = 0; column < columns; ++column) {
            const std::uint16_t cell = display.cell(column, row);
            int glyph = font.glyph(cell);
            std::uint8_t flip = (cell & 0x80) ? 0x00 : 0xFF; // Inverse video.
            if (row == cursor_y && column == cursor_x) {
                glyph = kCursorGlyph;
                flip = 0;
            }
            std::uint8_t bits = glyph >= 0 && glyph < static_cast<int>(TerminalFont::kGlyphs)
                                    ? static_cast<std::uint8_t>(font.glyphs[static_cast<std::size_t>(glyph * 8 + glyph_row)] ^ flip)
                                    : flip;
            for (int k = 0; k < 7; ++k) {
                if (bits & 0x80) {
                    at(x - 1, line) += halo;
                    at(x, line) += dot;
                    at(x + 1, line) = dot;
                    at(x + 2, line) = halo;
                }
                bits = static_cast<std::uint8_t>(bits << 1);
                halo ^= s.halo ^ s.halo_odd;
                dot ^= s.dot ^ s.dot_odd;
                x += 2;
            }
        }
        // The line between this one and the last: a quarter of each; and
        // the last gets the scheme's glow.
        for (int i = 0; i < columns * 14 + 3; ++i) {
            const int bx = x0 - 1 + i;
            const std::uint32_t above = at(bx, line - 2), below = at(bx, line);
            if (s.glow != 0) {
                at(bx, line - 2) = above + s.glow;
            }
            at(bx, line - 1) = ((below >> 2) & 0x3F3F3F) + ((above >> 2) & 0x3F3F3F);
        }
        // And the one under it starts as its copy (the last stays so).
        if (line + 1 < kSize) {
            std::copy_n(buffer.begin() + static_cast<std::ptrdiff_t>(line) * kSize, kSize,
                        buffer.begin() + static_cast<std::ptrdiff_t>(line + 1) * kSize);
        }
    }
    std::vector<std::uint8_t> out(buffer.size() * 4);
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        out[i * 4 + 0] = static_cast<std::uint8_t>(buffer[i] >> 16);
        out[i * 4 + 1] = static_cast<std::uint8_t>(buffer[i] >> 8);
        out[i * 4 + 2] = static_cast<std::uint8_t>(buffer[i]);
        out[i * 4 + 3] = 0xFF;
    }
    return out;
}

} // namespace openbl::game
