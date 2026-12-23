// Where rain stops (game::RainCover's grid), as the rain and the wet
// reflections read it (OpenBL's; docs/RENDERING.md#enhanced-rain). The
// includer declares `StructuredBuffer<uint4> data` and two rows of it:
// kCoverRow, the grid's corner x, y (cells, as int), its cells on a side
// (int) and a cell's size (float); kCoverStart, where its words start: the
// columns' half floats (two a word), then a bit a column (it ends on a
// surface), then a byte a column (its ground's gloss wet), the lowest first.

static const float kNone = 59000.0; // Columns at or past this have no rain.

// The ring slot of cell `c` (game::RainCover::slot_of): its place mod the
// grid's size, by floor, since `%` on a negative int compiles as unsigned.
int2 ring_cell(int2 c, int cells) {
    return c - cells * (int2)floor((float2)c / (float)cells);
}

int cover_cells() { return asint(data[kCoverRow].z); }

uint cover_word(uint word) { return data[kCoverStart + word / 4][word % 4]; }

// The slot of the column at `xy`; false out of the grid's reach.
bool cover_slot(float2 xy, out uint slot) {
    const int2 corner = asint(data[kCoverRow].xy);
    const int cells = cover_cells();
    const int2 c = (int2)floor(xy / asfloat(data[kCoverRow].w));
    const int2 rel = c - corner;
    const int2 m = ring_cell(c, cells);
    slot = (uint)(m.x + m.y * cells);
    return all(rel >= 0) && all(rel < cells);
}

// Where rain stops in the column at `xy`; kNone and over: none falls there.
float cover_floor(float2 xy) {
    uint s;
    if (!cover_slot(xy, s)) {
        return kNone + 1.0;
    }
    const uint w = cover_word(s / 2);
    return f16tof32((s & 1u) != 0 ? (w >> 16) : (w & 0xffffu));
}

// Whether rain in the column at `xy` ends on a surface (the cell in reach).
bool cover_surface(float2 xy) {
    uint s;
    cover_slot(xy, s);
    const uint cells = (uint)cover_cells();
    return ((cover_word(cells * cells / 2 + s / 32) >> (s % 32)) & 1u) != 0;
}

// How glossy the ground the column at `xy` ends on gets wet, 0..1 (0 off a
// surface; the cell in reach).
float cover_gloss(float2 xy) {
    uint s;
    cover_slot(xy, s);
    const uint cells = (uint)cover_cells();
    const uint w = cover_word(cells * cells / 2 + cells * cells / 32 + s / 4);
    return (float)((w >> (8 * (s % 4))) & 0xffu) / 255.0;
}
