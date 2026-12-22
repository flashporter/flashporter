"""A picture of more than 256 colours packed by squares: a palette for each square of 32x32 pixels, a byte a pixel.

The block flash/flash.h describes at PACKED_SQUARES; tools/port.py convert_png writes it into the .argb. Pixel art has
thousands of colours in all but few in one place: Big Pixel Racing's track (2880x2321, 11,201 colours) has at most 220
in a square, 6.7 MB in memory and not 25.5.
"""
import struct

SIDE = 32
SQUARES = 0x80000000
SQUARES_MIN = 128 * 128  # pixels: a smaller picture is not worth it


def squares_block(px, w, h):
    """px (ARGB ints, row by row) -> the block's bytes; None: too small, a square of more than 256 colours, or a block
    of more than half of the plain pixels (many small palettes)"""
    if w * h < SQUARES_MIN:
        return None
    index = bytearray(w * h)
    first, colours = [], []
    for y0 in range(0, h, SIDE):
        for x0 in range(0, w, SIDE):
            x1 = min(x0 + SIDE, w)
            mine = {}
            for at in range(y0 * w, min(y0 + SIDE, h) * w, w):
                row = px[at + x0:at + x1]
                for p in row:
                    if p not in mine:
                        if len(mine) == 256:
                            return None
                        mine[p] = len(mine)
                index[at + x0:at + x1] = bytes([mine[p] for p in row])
            first.append(len(colours))
            colours.extend(mine)
    words = [SQUARES | len(colours), w, h] + first + colours
    if len(words) * 4 + w * h > w * h * 2:
        return None
    return struct.pack("<%dI" % len(words), *words) + bytes(index)
