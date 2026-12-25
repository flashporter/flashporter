"""A SWF with what it imports from another one (ImportAssets: a runtime shared library) put into it.

    data, left = link(data, lambda url: the other SWF's bytes or None)

Flash loads the other file while the movie runs. ADAPTATION: a console loads no SWF, so the characters come in when the game folder is
made (swf2game.py): fonts, pictures and sounds, which name no other character. left: what stays an import, as (address, name).
Death in Sakkara's handwriting is a font of its shared.swf (2026-12-25).
"""
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import swfedit  # noqa: E402

ALONE = {10, 48, 75, 91, 6, 20, 21, 35, 36, 90, 14}  # DefineFont..4, DefineBits..., DefineBitsLossless.., DefineSound
OF_ONE = {13, 62, 73, 88}  # DefineFontInfo, FontInfo2, FontAlignZones, FontName: they go with their font


def named(body, at):
    """[(character id, name)] of an ExportAssets or ImportAssets body from its count on"""
    out = []
    for _ in range(struct.unpack_from("<H", body, at)[0]):
        cid, end = struct.unpack_from("<H", body, at + 2)[0], body.index(b"\0", at + 4)
        out.append((cid, body[at + 4:end]))
        at = end - 1  # (the next id stands after the 0, at + 2)
    return out


def parse(data):
    body = swfedit.decompress(data)
    _w, _h, at = swfedit.read_rect(body, 0)
    tags, tail = swfedit.read_tags(body[at + 4:])
    return body[:at + 4], tags, tail


def link(data, get):
    head, tags, tail = parse(data)
    out, left, changed = [], [], False
    for t in tags:
        if t.code not in (57, 71):
            out.append(t)
            continue
        end = t.body.index(b"\0")
        url, stay = t.body[:end].decode("utf-8", errors="replace"), []
        other = get(url)
        theirs = parse(other)[1] if other else []
        exports = {name: cid for o in theirs if o.code == 56 for cid, name in named(o.body, 0)}
        for cid, name in named(t.body, end + (1 if t.code == 57 else 3)):
            source = exports.get(name)
            parts = [o for o in theirs if o.code in ALONE | OF_ONE and source is not None and struct.unpack_from("<H", o.body)[0] == source]
            if any(o.code in ALONE for o in parts):
                out += [swfedit.EditTag(o.code, struct.pack("<H", cid) + o.body[2:], None) for o in parts]
                changed = True
            else:
                stay.append((cid, name))
                left.append((url, name.decode("utf-8", errors="replace")))
        if stay:
            body = t.body[:end + (1 if t.code == 57 else 3)] + struct.pack("<H", len(stay)) + b"".join(struct.pack("<H", c) + n + b"\0" for c, n in stay)
            out.append(swfedit.EditTag(t.code, body, None))
    if not changed:
        return data, left
    kind = {b"FWS": "fws", b"CWS": "cws", b"ZWS": "zws"}[data[:3]]
    return swfedit.compress(head + swfedit.encode_tags(out, tail), kind, data[3]), left
