"""ATF textures (Adobe Texture Format: Stage3D's compressed textures) read and written.

The 3DS has no DXT and no JPEG-XR. Its graphics chip has ETC1, with a plane of alpha beside it, and takes at most
1024x1024. So a game's ATF files are written again when its assets are made:

  read(data)             an ATF with DXT1 or DXT5 inside, plain or compressed with JPEG-XR + LZMA (what Adobe's png2atf
                         makes) -> a PIL picture, RGBA. The JPEG-XR parts go through Windows' own codec (decode_jxr.ps1):
                         on another system such a file is an error.
  write(picture, size)   -> an ATF of the ETC1 form. A picture larger than `size` keeps its width and height in the header
                         and has its upper mip levels empty, as an ATF may have (png2atf -n): the program sees the texture
                         it knows, with the regions of its atlas where they were, and flash.display3D.textures.Texture
                         takes the first level that is there.

  python tools/atf/atf.py in.atf out.png      python tools/atf/atf.py in.png out.atf [largest side]

read() follows the reader of the Samorost 1 port by the same user as FlashPorter (samorost1-3ds/scripts/atf.py).
"""
import json
import lzma
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
RAW_COMPRESSED, RAW_COMPRESSED_ALPHA = 3, 5
DXT1_JXR, DXT5_JXR = (2, 12), (4, 13)
MODIFIERS = np.array([[2, 8], [5, 17], [9, 29], [13, 42], [18, 60], [24, 80], [33, 106], [47, 183]], np.int32)


def header(data):
    """-> (format, width, height, mip levels, version, where the first block starts)"""
    if data[:3] != b"ATF":
        raise ValueError("not an ATF file")
    new = data[6] == 255
    at = 12 if new else 6
    return data[at] & 127, 1 << data[at + 1], 1 << data[at + 2], data[at + 3], data[7] if new else 0, at + 4


def is_cubemap(data):
    if len(data) < 10 or data[:3] != b"ATF":
        return False
    at = 12 if data[6] == 255 else 6
    return bool(data[at] & 0x80)


def needs_transcode(data):
    if len(data) < 10 or data[:3] != b"ATF":
        return False
    at = 12 if data[6] == 255 else 6
    return (data[at] & 127) in DXT1_JXR + DXT5_JXR


def _blocks(data, at, count, wide):
    out = []
    for _ in range(count):
        size = int.from_bytes(data[at:at + wide], "big")
        at += wide
        if at + size > len(data):
            raise ValueError("the ATF ends inside a block")
        out.append(data[at:at + size])
        at += size
    return out


def _unlzma(data, size):
    raw = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE).decompress(
        data[:5] + struct.pack("<Q", size) + data[5:], max_length=size + 1)
    if len(raw) != size:
        raise ValueError("an ATF index block of %d bytes, not %d" % (len(raw), size))
    return raw


def _jxr(jobs):
    """[(JPEG-XR bytes, pixel format, width, height)] -> their pixels, read by Windows"""
    if sys.platform != "win32":
        raise ValueError("this ATF holds JPEG-XR pictures: they are read with Windows' own codec")
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        manifest = []
        for i, (data, fmt, w, h) in enumerate(jobs):
            (folder / ("%d.jxr" % i)).write_bytes(data)
            manifest.append({"source": str(folder / ("%d.jxr" % i)), "target": str(folder / ("%d.raw" % i)),
                             "format": fmt, "width": w, "height": h})
        (folder / "jobs.json").write_text(json.dumps(manifest), encoding="utf-8")
        subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(HERE / "decode_jxr.ps1"),
                        "-Manifest", str(folder / "jobs.json")], check=True, stdin=subprocess.DEVNULL)
        return [(folder / ("%d.raw" % i)).read_bytes() for i in range(len(jobs))]


def _colours(ends, indices):
    """the colour blocks of DXT (as DXT5 reads them: always four colours) -> (blocks, 16, 3)"""
    v = ends.astype(np.uint32)
    c = np.stack([((v >> 11) * 255 + 15) // 31, ((v >> 5 & 63) * 255 + 31) // 63, ((v & 31) * 255 + 15) // 31], -1)
    palette = np.empty((v.shape[1], 4, 3), np.uint32)
    palette[:, 0], palette[:, 1] = c[0], c[1]
    palette[:, 2], palette[:, 3] = (2 * c[0] + c[1]) // 3, (c[0] + 2 * c[1]) // 3
    row = np.arange(v.shape[1])
    return np.stack([palette[row, indices >> (2 * i) & 3] for i in range(16)], 1).astype(np.uint8)


def _alphas(ends, bits):
    a0, a1 = ends.astype(np.uint32)
    palette = np.zeros((len(a0), 8), np.uint32)
    palette[:, 0], palette[:, 1] = a0, a1
    for i in range(2, 8):
        five = ((6 - i) * a0 + (i - 1) * a1) // 5 if i < 6 else 0 if i == 6 else 255
        palette[:, i] = np.where(a0 > a1, ((8 - i) * a0 + (i - 1) * a1) // 7, five)
    mask = np.zeros(len(a0), np.uint64)
    for i in range(6):
        mask |= bits[:, i].astype(np.uint64) << np.uint64(8 * i)
    row = np.arange(len(a0))
    return np.stack([palette[row, (mask >> np.uint64(3 * i) & np.uint64(7)).astype(np.intp)] for i in range(16)], 1).astype(np.uint8)


def read(data):
    fmt, w, h, _mips, version, at = header(data)
    wide = 4 if version else 3
    n = (w // 4) * (h // 4)
    alpha = fmt in DXT5_JXR
    if fmt in DXT5_JXR + DXT1_JXR and w >= 4 and h >= 4:
        parts = _blocks(data, at, 4 if alpha else 2, wide)
        jobs = [(parts[-1], "Bgr565", w // 4, h // 2)]
        if alpha:
            jobs.append((parts[1], "Gray8", w // 4, h // 2))
        pixels = _jxr(jobs)
        ends = np.frombuffer(pixels[0], "<u2").reshape(2, n)
        rgb = _colours(ends, np.frombuffer(_unlzma(parts[-2], n * 4), "<u4"))
        if alpha:
            a = _alphas(np.frombuffer(pixels[1], np.uint8).reshape(2, n),
                        np.frombuffer(_unlzma(parts[0], n * 6), np.uint8).reshape(n, 6))
        else:
            a = np.full((n, 16), 255, np.uint8)
    else:
        raise ValueError("ATF format %d (%dx%d) is not read here" % (fmt, w, h))
    px = np.concatenate([rgb, a[:, :, None]], 2).reshape(h // 4, w // 4, 4, 4, 4)
    return Image.fromarray(px.transpose(0, 2, 1, 3, 4).reshape(h, w, 4).copy(), "RGBA")


def read_cube(data):
    """Decode all 6 faces of a cubemap DXT1/DXT5 JPEG-XR+LZMA ATF -> [PIL.Image RGBA x 6]."""
    fmt, w, h, mips, version, at = header(data)
    if not is_cubemap(data) or w != h or w < 4 or mips < 1:
        raise ValueError("not a supported cubemap ATF (%d, %dx%d, mips=%d)" % (fmt, w, h, mips))
    alpha = fmt in DXT5_JXR
    if fmt not in DXT5_JXR + DXT1_JXR:
        raise ValueError("cubemap ATF format %d is not read here" % fmt)
    wide = 4 if version else 3
    dxt_blocks = 4 if alpha else 2
    blocks_per_mip = dxt_blocks + 6 + (2 if version >= 3 else 0)
    pos = at
    face_parts = []
    for _face in range(6):
        mip0 = None
        for m in range(mips):
            parts = []
            for _b in range(blocks_per_mip):
                size = int.from_bytes(data[pos:pos + wide], "big")
                pos += wide
                if pos + size > len(data):
                    raise ValueError("the cubemap ATF ends inside a block")
                parts.append(data[pos:pos + size])
                pos += size
            if m == 0:
                mip0 = parts[:dxt_blocks]
        face_parts.append(mip0)
    jobs = []
    for parts in face_parts:
        jobs.append((parts[-1], "Bgr565", w // 4, h // 2))
        if alpha:
            jobs.append((parts[1], "Gray8", w // 4, h // 2))
    pixels = _jxr(jobs)
    n = (w // 4) * (h // 4)
    out = []
    step = 2 if alpha else 1
    for i, parts in enumerate(face_parts):
        ends = np.frombuffer(pixels[i * step], "<u2").reshape(2, n)
        rgb = _colours(ends, np.frombuffer(_unlzma(parts[-2], n * 4), "<u4"))
        if alpha:
            a = _alphas(np.frombuffer(pixels[i * step + 1], np.uint8).reshape(2, n),
                        np.frombuffer(_unlzma(parts[0], n * 6), np.uint8).reshape(n, 6))
        else:
            a = np.full((n, 16), 255, np.uint8)
        px = np.concatenate([rgb, a[:, :, None]], 2).reshape(h // 4, w // 4, 4, 4, 4)
        out.append(Image.fromarray(px.transpose(0, 2, 1, 3, 4).reshape(h, w, 4).copy(), "RGBA"))
    return out


def _half(px, base, weight):
    """one half of every block: px (n, 8, 3), its colour (n, 3) -> (error, table, index of every pixel)"""
    n = len(px)
    best = np.full(n, np.inf, np.float32)
    table, index = np.zeros(n, np.int32), np.zeros((n, 8), np.int32)
    for t, (small, large) in enumerate(MODIFIERS):
        tried = np.clip(base[:, None, :] + np.array([small, large, -small, -large], np.int32)[None, :, None], 0, 255)
        d = px[:, :, None, :].astype(np.float32) - tried[:, None, :, :].astype(np.float32)
        e = (d * d).sum(-1) * weight[:, :, None]
        which = e.argmin(-1)
        total = np.take_along_axis(e, which[:, :, None], 2)[:, :, 0].sum(-1)
        better = total < best
        best[better], table[better], index[better] = total[better], t, which[better]
    return best, table, index


def etc1(rgb, weight=None):
    """a picture (h, w, 3), its sides multiples of 4 -> its ETC1 blocks. weight (h, w): how much a pixel counts"""
    h, w, _ = rgb.shape
    px = rgb.reshape(h // 4, 4, w // 4, 4, 3).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 3).astype(np.int32)
    n = len(px)
    wt = np.ones((n, 16), np.float32) if weight is None else \
        weight.reshape(h // 4, 4, w // 4, 4).transpose(0, 2, 1, 3).reshape(-1, 16).astype(np.float32)
    order = {0: ([0, 1, 4, 5, 8, 9, 12, 13], [2, 3, 6, 7, 10, 11, 14, 15]), 1: (list(range(8)), list(range(8, 16)))}
    best, words = np.full(n, np.inf, np.float32), np.zeros((n, 2), np.uint64)
    for flip, halves in order.items():
        mean = []
        for half in halves:
            ww = wt[:, half][:, :, None] + 1e-3
            mean.append((px[:, half] * ww).sum(1) / ww.sum(1))
        five = [np.clip(np.rint(m * 31 / 255), 0, 31).astype(np.int32) for m in mean]
        four = [np.clip(np.rint(m * 15 / 255), 0, 15).astype(np.int32) for m in mean]
        step = five[1] - five[0]
        near = ((step >= -4) & (step <= 3)).all(-1)          # the second colour as a step from the first
        base = [np.where(near[:, None], a << 3 | a >> 2, b << 4 | b) for a, b in zip(five, four)]
        error, hi, msb, lsb = 0, np.zeros(n, np.uint64), np.zeros(n, np.uint64), np.zeros(n, np.uint64)
        for i, half in enumerate(halves):
            e, table, index = _half(px[:, half], base[i], wt[:, half])
            error = error + e
            hi |= table.astype(np.uint64) << np.uint64(5 if i == 0 else 2)
            for k, p in enumerate(half):
                bit = np.uint64((p % 4) * 4 + p // 4)
                msb |= (index[:, k] >> 1).astype(np.uint64) << bit
                lsb |= (index[:, k] & 1).astype(np.uint64) << bit
        for c in range(3):
            stepped = five[0][:, c] << 3 | step[:, c] & 7
            hi |= np.where(near, stepped, four[0][:, c] << 4 | four[1][:, c]).astype(np.uint64) << np.uint64(24 - 8 * c)
        hi |= near.astype(np.uint64) << np.uint64(1) | np.uint64(flip)
        better = error < best
        best[better] = error[better]
        words[better, 0], words[better, 1] = hi[better], (msb << np.uint64(16) | lsb)[better]
    return words.astype(">u4").tobytes()


def write(picture, size=1024):
    """-> an ATF of ETC1 (with an alpha plane when the picture needs one), see the top"""
    w, h = picture.size
    if w & w - 1 or h & h - 1 or min(w, h) < 4:
        raise ValueError("a texture of %dx%d: its sides must be powers of 2, 4 or more" % (w, h))
    picture = picture.convert("RGBA")
    empty = 0
    while max(w, h) >> empty > size:
        empty += 1
    alpha = bool((np.asarray(picture)[:, :, 3] < 255).any())
    nothing = bytes(4)
    body, level = (nothing * 4) * empty, empty
    while level == empty or min(w, h) >> level >= 8:          # smaller ones: the 3DS shows a stage smaller than it was made
        side = (max(4, w >> level), max(4, h >> level))
        px = np.asarray(picture if side == picture.size else picture.resize(side, Image.Resampling.BOX))
        blocks = etc1(px[:, :, :3], np.where(px[:, :, 3] > 0, 1.0, 1e-3))
        if alpha:
            blocks += etc1(np.repeat(px[:, :, 3:4], 3, 2))
        body += nothing * 2 + len(blocks).to_bytes(4, "big") + blocks + nothing
        level += 1
    head = bytes([RAW_COMPRESSED_ALPHA if alpha else RAW_COMPRESSED, w.bit_length() - 1, h.bit_length() - 1, level])
    return b"ATF" + bytes(3) + bytes([255, 3]) + (len(head) + len(body)).to_bytes(4, "big") + head + body


def write_cube(faces, size=256):
    """6 PIL images -> a cubemap ATF of ETC1 blocks (version 3, 4 GPU slots per mip per face)."""
    if len(faces) != 6:
        raise ValueError("a cubemap needs 6 faces")
    w = min(faces[0].size[0], size)
    if w & (w - 1) or w < 8:
        raise ValueError("cubemap side %d must be a power of 2 >= 8" % w)
    nothing = bytes(4)
    levels = 0
    s = w
    while s >= 8:
        levels += 1
        s >>= 1
    body = bytearray()
    for face in faces:
        im = face.convert("RGBA")
        if im.size != (w, w):
            im = im.resize((w, w), Image.Resampling.BOX)
        for lv in range(levels):
            side = w >> lv
            cur = im if side == w else im.resize((side, side), Image.Resampling.BOX)
            px = np.asarray(cur)
            blocks = etc1(px[:, :, :3])
            body += nothing * 2 + len(blocks).to_bytes(4, "big") + blocks + nothing
    head = bytes([0x80 | RAW_COMPRESSED, w.bit_length() - 1, w.bit_length() - 1, levels])
    return b"ATF" + bytes(3) + bytes([255, 3]) + (len(head) + len(body)).to_bytes(4, "big") + head + bytes(body)


def transcode(data, max_2d=1024, max_cube=256):
    """Transcode a JPEG-XR+LZMA DXT ATF (2D or cubemap) into ETC1/ETC1A4 ATF."""
    if is_cubemap(data):
        return write_cube(read_cube(data), size=max_cube)
    return write(read(data), size=max_2d)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    src, dst = Path(sys.argv[1]), Path(sys.argv[2])
    if src.suffix.lower() == ".atf":
        read(src.read_bytes()).save(dst)
    else:
        dst.write_bytes(write(Image.open(src), int(sys.argv[3]) if len(sys.argv) > 3 else 1024))


if __name__ == "__main__":
    main()
