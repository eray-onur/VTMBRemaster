#pragma once

// A terminal's screen as the original's client keeps and draws it
// (docs/scripting/computers.md#the-screen): client.dll's C_BaseTerminal, a
// grid of character cells the server writes to with nine small commands
// (place the cursor, print with word wrap between margins, clear, normal and
// inverse video, ...), painted into a 512 by 512 texture in a font of its
// own, 7 by 8 dots, each dot two texels wide with a dim line under it.

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

class TerminalDisplay {
public:
    static constexpr int kMaxColumns = 36, kMaxRows = 24; // The client's buffer.
    // A cell: the character, bit 7 set for normal video and clear for
    // inverse (0x100c8060); an accented letter in the high byte instead.
    static constexpr std::uint16_t kBlank = 0xA0A0;

    TerminalDisplay(int columns, int rows);

    int columns() const { return columns_; }
    int rows() const { return rows_; }

    // The server's commands (C_BaseTerminal's message handler, 0x100c83a0).
    // The margins: columns kept free at the left and the right, pulled in
    // until two columns and more are left between them (0x100c7e60).
    void margins(int left, int right);
    void clear();              // All blank, the cursor at the top, on the left margin.
    void cursor(int x, int y); // `x` from the left margin.
    void normal() { attribute_ = 0x80; }
    void inverse() { attribute_ = 0x00; }
    // Text, wrapped by words (0x100c7fb0): a word that would pass the right
    // margin starts a new line, unless it would not fit on one either; a
    // space at the margin is dropped. '\n' ends a line.
    void print(std::string_view text);
    // One character (0x100c8060): a newline, or a printable one written at
    // the cursor (a line full, on the next). A newline onto the last row
    // scrolls everything up a row instead, so the row above the cursor is
    // then blank.
    void put(int c);
    // The cursor shown from now on (the server's "input" command), until
    // the next command.
    void input() { cursor_shown_ = true; }

    std::uint16_t cell(int x, int y) const { return cells_[static_cast<std::size_t>(y * kMaxColumns + x)]; }
    int cursor_x() const { return x_; }
    int cursor_y() const { return y_; }
    bool cursor_shown() const { return cursor_shown_; }
    // The rows as text (an inverse character as itself, an accented one as
    // '?'), without the blanks at their ends.
    std::vector<std::string> lines() const;
    // Whether a cell is in inverse video.
    bool inverted(int x, int y) const { return (cell(x, y) & 0x80) == 0; }

private:
    void scroll(int rows);

    int columns_, rows_;
    int left_ = 0, right_ = 0, x_ = 0, y_ = 0;
    std::uint8_t attribute_ = 0x80;
    bool cursor_shown_ = false;
    std::array<std::uint16_t, kMaxColumns * kMaxRows> cells_{};
};

// The terminals' font and colours, which the original keeps in client.dll:
// 146 glyphs of 8 rows (bits 7 to 1 a row's seven dots) in the order of an
// Apple II's character set, 45 accented letters after the first 101; and
// four colour schemes (the entity's "colorscheme") of a halo and a dot
// colour for the even and the odd dots, and a glow for the lines of text.
struct TerminalFont {
    static constexpr std::size_t kGlyphs = 146;
    std::array<std::uint8_t, kGlyphs * 8> glyphs{};
    std::array<std::uint8_t, 45> extended{};
    struct Scheme {
        std::uint32_t halo = 0, dot = 0, halo_odd = 0, dot_odd = 0, glow = 0; // 0x00RRGGBB.
    };
    std::array<Scheme, 4> schemes{};

    // Out of the game's own client.dll (cl_dlls/client.dll), found by its
    // glyphs for '@' and 'A'; nothing if they are not there.
    static std::optional<TerminalFont> find(std::span<const std::uint8_t> client_dll);
    // The glyph of a cell.
    int glyph(std::uint16_t cell) const;
};

// The screen's picture (C_BaseTerminal's texture regenerator, 0x100c77f0):
// kTerminalTexture squared, RGBA, the text in the middle. `cursor`: its
// cursor shows now (it blinks, a quarter of a second on and off).
inline constexpr int kTerminalTexture = 512;
inline constexpr double kTerminalBlink = 0.25;
std::vector<std::uint8_t> paint_terminal(const TerminalDisplay& display, const TerminalFont& font, int scheme,
                                         bool cursor);

} // namespace openbl::game
