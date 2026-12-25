"""The SWF timeline T_SwfTimeline plays: built in memory (tools/swfdraw/test_draw.py's tags) and exported as
tools/port.py assets does it (tools/swftimeline)."""
import struct
import sys
import tempfile
from pathlib import Path
from unittest import mock

TOOLS = Path(__file__).resolve().parents[2]
for folder in ("swfdraw", "swftimeline"):
    sys.path.insert(0, str(TOOLS / folder))
import export_timeline  # noqa: E402
import test_draw as fx  # noqa: E402


def named(char, depth, name, x, y):
    """PlaceObject2 with a character, a place in pixels and an instance name"""
    return fx.tag(26, struct.pack("<BHH", 0x26, depth, char) + fx.matrix(tx=x * 20, ty=y * 20) + name.encode() + b"\0")


def edit_text(cid, text):
    """DefineEditText: a read-only, not selectable box (-2, -2, 60, 20 px) with a colour and its first text"""
    return fx.tag(37, struct.pack("<H", cid) + fx.rect(-40, 1160, -40, 360) + bytes([0x8C, 0x10, 0, 0, 255, 255])
                  + b"\0" + text.encode() + b"\0")


def label(name):
    return fx.tag(43, name.encode() + b"\0")


def movie():
    ball = [label("first"), fx.place2(1, 1, fx.matrix()), fx.show_frame(),
            label("second"), fx.place2(None, 1, fx.matrix(tx=200), move=True), fx.show_frame()]
    states = [(bit, 1, 1, fx.matrix(tx=x * 20), fx.cxform()) for bit, x in ((1, 0), (2, 5), (4, 7), (8, 0))]
    panel = [named(2, 1, "ball", 100, 40), named(3, 2, "go_btn", 200, 0), named(5, 3, "label_txt", 0, 100),
             named(6, 4, "steps", 0, 200), named(7, 5, "gate", 0, 400), named(8, 6, "voice", 300, 400),
             named(10, 7, "still", 0, 500), named(14, 8, "parent_case", 0, 600), fx.show_frame()]
    # a clip whose frames start a sound (an MP3 here, number 9): frame 1 once, frame 3 twice, frame 4 stops it
    mp3 = struct.pack("<HBIh", 9, 0x28, 100, 0) + b"\xff\xfb\x90\x00x"
    voice = [fx.tag(15, struct.pack("<HB", 9, 0)), fx.show_frame(), fx.show_frame(),
             fx.tag(15, struct.pack("<HBH", 9, 0x04, 2)), fx.show_frame(), fx.tag(15, struct.pack("<HB", 9, 0x20)),
             fx.show_frame()]
    # the button's sounds (DefineButtonSound), all number 9: leaving it, twice; coming onto it; pressing it, not while it plays;
    # letting it go on it, with an envelope of one point, stops it
    heard = fx.tag(17, struct.pack("<HHBHHBHBHBB", 3, 9, 0x04, 2, 9, 0, 9, 0x10, 9, 0x28, 1) + bytes(8))
    # a frame holds only what changed (tools/swftimeline): depth 1 masks depth 2 and stays still; depth 2 comes on
    # frame 2 (x 100), moves on frame 3 (x 300) and goes on frame 4
    steps = [fx.place2(1, 1, fx.matrix(), clip=2), fx.show_frame(),
             fx.place2(1, 2, fx.matrix(tx=2000)), fx.show_frame(),
             fx.place2(None, 2, fx.matrix(tx=6000), move=True), fx.show_frame(),
             fx.tag(28, struct.pack("<H", 2)), fx.show_frame()]
    # a clip of nothing but pictures (SwfClip draws it as one picture once it stays still): squares of 20 px at x 0
    # and one at x 30; frame 2 moves that one to x 60
    # (8 pictures: a clip of fewer is not worth one, and 8 is one run of SwfClip; the first 7 lie on each other)
    still = [fx.place2(1, d, fx.matrix()) for d in range(1, 8)] + [fx.place2(1, 8, fx.matrix(tx=600)), fx.show_frame(),
             fx.place2(None, 8, fx.matrix(tx=1200), move=True), fx.show_frame()]
    # one depth, another picture on each of three frames (what a morph's frames are here)
    turn = []
    for k, char in enumerate((1, 18, 19)):
        turn += ([fx.tag(28, struct.pack("<H", 1))] if k else []) + [fx.place2(char, 1, fx.matrix()), fx.show_frame()]
    # hidden in the editor (PlaceObject3's visible field): depth 1 is shown from frame 2 on and hidden again on frame 4, depth 2
    # is hidden all the way and moves on frame 3
    def seen(depth, visible=None, char=None, m=b""):
        flags = (0x2000 if visible is not None else 0) | (0x04 if m else 0) | (0x02 if char else 0x01)
        return fx.tag(70, struct.pack("<HH", flags, depth) + (struct.pack("<H", char) if char else b"") + m +
                      (bytes([visible]) if visible is not None else b""))
    hidden = [seen(1, 0, 1, fx.matrix()), seen(2, 0, 1, fx.matrix(tx=200)), fx.show_frame(), seen(1, 1), fx.show_frame(),
              seen(2, m=fx.matrix(tx=400)), fx.show_frame(), seen(1, 0), fx.show_frame()]
    # filters of the editor: a green glow from frame 1 on, the object moved under it on frame 2; all other kinds on frame 3; none on 4
    def fixed(*v):
        return struct.pack("<%di" % len(v), *(int(x * 65536) for x in v))
    glow = bytes([1, 2, 0, 255, 0, 255]) + fixed(4, 4) + struct.pack("<hB", 512, 0x21)
    stops = bytes([2, 255, 0, 0, 0, 0, 0, 255, 255, 0, 255])
    many = (bytes([7]) + bytes([0, 1, 2, 3, 51]) + fixed(5, 6, 0, 7) + struct.pack("<hB", 256, 0xC2) +
            bytes([1]) + fixed(3, 2) + bytes([3 << 3]) + bytes([3, 10, 0, 0, 255, 0, 20, 0, 255]) + fixed(1, 2, 0, 3) + struct.pack("<hB", 128, 0x31) +
            bytes([4]) + stops + fixed(4, 5, 0, 6) + struct.pack("<hB", 256, 0x21) + bytes([5, 3, 1]) + struct.pack("<5f", 2, 1, 0, 2, 0) +
            bytes([9, 8, 7, 255, 3]) + bytes([6]) + struct.pack("<20f", *[1, 0, 0, 0, 64, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0]) +
            bytes([7]) + stops + fixed(4, 5, 0, 6) + struct.pack("<hB", 256, 0xA1))
    filters = [fx.tag(70, struct.pack("<HHH", 0x106, 1, 1) + fx.matrix(tx=400, ty=400) + glow), fx.show_frame(),
               fx.place2(None, 1, fx.matrix(tx=600, ty=400), move=True), fx.show_frame(),
               fx.tag(70, struct.pack("<HH", 0x101, 1) + many), fx.show_frame(),
               fx.tag(70, struct.pack("<HH", 0x101, 1) + b"\0"), fx.show_frame()]
    # an embedded video: frame 2 shows its picture 1 (the placement's ratio)
    film = [fx.place2(16, 1, fx.matrix()), fx.show_frame(), fx.tag(26, struct.pack("<BHH", 0x11, 1, 1)), fx.show_frame()]
    # a sound streamed from frame 2 on (SoundStreamHead, SoundStreamBlock), 40 frames
    block = fx.tag(19, struct.pack("<Hh", 1152, 0) + b"\xff\xfb\x90\x00x")
    streamed = [fx.tag(18, bytes([0x2E, 0x2E]) + struct.pack("<Hh", 1152, 0)), fx.show_frame()] + [block, fx.show_frame()] * 39
    blur = bytes([1, 1]) + bytes(9)  # count, BlurFilter, two FIXEDs and flags
    record = struct.pack("<HH", 1, 1) + fx.matrix() + fx.cxform()
    button = fx.tag(34, struct.pack("<HBH", 11, 0, 0) + bytes([0x11]) + record + blur +
                    bytes([2]) + record + bytes([0]))
    filtered = fx.tag(70, struct.pack("<HHH", 0x306, 1, 1) + fx.matrix() + blur + bytes([8]))
    return fx.swf([fx.place2(13, 3, fx.matrix()), button, fx.sprite(12, [filtered, fx.show_frame()]), fx.place2(11, 1, fx.matrix()),
                   fx.place2(12, 2, fx.matrix()), fx.shape_tag(32, 1, (0, 0, 400, 400)),
                   fx.shape_tag(32, 18, (0, 0, 200, 200)), fx.shape_tag(32, 19, (0, 0, 600, 100)), fx.sprite(20, turn, frames=3),
                   fx.sprite(2, ball, frames=2), fx.button2(3, states),
                   fx.sprite(10, still, frames=2),
                   fx.sprite(30, hidden, frames=4), fx.place2(30, 6, fx.matrix(ty=16000)),
                   fx.sprite(31, filters, frames=4), fx.place2(31, 7, fx.matrix(ty=20000)),
                   edit_text(5, "hello"), fx.sprite(6, steps, frames=4),
                   fx.sprite(7, [fx.place2(1, 1, fx.matrix(), clip=2), fx.show_frame()]), fx.tag(14, mp3),
                   fx.sprite(8, voice, frames=4), fx.sprite(14, [fx.show_frame()]), fx.sprite(4, panel), heard,
                   fx.tag(60, struct.pack("<4H2B", 16, 2, 32, 32, 0, 2)), fx.sprite(17, film, frames=2), fx.place2(17, 4, fx.matrix()), fx.place2(20, 5, fx.matrix()),
                   fx.sprite(33, streamed, frames=40), fx.place2(33, 8, fx.matrix(ty=24000)),
                   fx.shape_tag(32, 34, (0, 0, 800, 600)), fx.sprite(35, [fx.place2(34, 1, fx.matrix()), fx.show_frame()]),
                   fx.symbol_class([(4, "SwfPanelCase"), (14, "SwfParentCase"), (35, "SwfBoxCase")]), fx.show_frame(),
                   # the main timeline: three frames in two scenes (T_Scenes)
                   fx.tag(86, bytes([2, 0]) + b"Intro\0" + bytes([1]) + b"Game\0" + bytes([1, 2]) + b"boss\0"),
                   fx.show_frame(), label("boss"), fx.show_frame()])


def child_movie():
    """a SWF the game loads (port.json "translated": {"movies"}, cases/T_SwfTimelineMovie): its ids are the game's
    SWF's (1, 2, 4, 5) with other content, so the test sees which timeline a character was read from"""
    ball = [label("open"), fx.place2(1, 1, fx.matrix()), fx.show_frame(),
            label("shut"), fx.place2(None, 1, fx.matrix(tx=800), move=True), fx.show_frame()]
    panel = [named(2, 1, "ball", 33, 7), named(5, 2, "label_txt", 0, 50), fx.show_frame()]
    return fx.swf([fx.shape_tag(32, 1, (0, 0, 2000, 1200)), fx.sprite(2, ball, frames=2), edit_text(5, "child"),
                   fx.sprite(4, panel), fx.symbol_class([(4, "SwfMovieCase")]), fx.show_frame()])


def write_movie(folder):
    """child_movie() exported as tools/port.py assets exports a loaded SWF: to its own folder"""
    with tempfile.TemporaryDirectory() as tmp:
        swf = Path(tmp) / "child.swf"
        swf.write_bytes(child_movie())
        export_timeline.export(swf, folder)


def write(folder):
    with tempfile.TemporaryDirectory() as tmp:
        swf = Path(tmp) / "case.swf"
        swf.write_bytes(movie())
        with mock.patch.object(export_timeline.video, "convert", return_value=b"SVID"):  # (its pictures are not looked at)
            export_timeline.export(swf, folder)

    # The box 34 with round corners in its picture, as its line has them when the picture is made large.
    pixels = bytearray(bytes([255, 0, 0, 255]) * (40 * 30))
    for corner in (0, 39, 29 * 40, 30 * 40 - 1):
        pixels[corner * 4 + 3] = 64
    (Path(folder) / "34.argb").write_bytes(export_timeline.output.argb_bytes(40, 30, bytes(pixels)))

    # One more than the resident set. Distinct colours catch a stale slot.
    for index in range(129):
        width = 3 if index == 128 else 256
        pixels = bytes([index + 1, 0, 0, 255]) * (width * 4)
        (Path(folder) / ("90_%d.argb" % index)).write_bytes(export_timeline.output.argb_bytes(width, 4, pixels))

    # Pre-exported 1-bit mask with NO .argb file (proves tileHit reads .mask without decoding pixels).
    # 10x3 pixels: bit 17 = (7, 1), bit 22 = (2, 2) -> byte 2 = (1 << 1) | (1 << 6) = 66.
    (Path(folder) / "91_0.mask").write_bytes(bytes([0, 0, 66, 0]))
