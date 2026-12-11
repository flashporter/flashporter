"""The SWF timeline T_SwfTimeline plays: built in memory (tools/swfdraw/test_draw.py's tags) and exported as
tools/port.py assets does it (tools/swftimeline)."""
import struct
import sys
import tempfile
from pathlib import Path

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
             fx.show_frame()]
    return fx.swf([fx.shape_tag(32, 1, (0, 0, 400, 400)), fx.sprite(2, ball, frames=2), fx.button2(3, states),
                   edit_text(5, "hello"), fx.sprite(4, panel), fx.symbol_class([(4, "SwfPanelCase")]), fx.show_frame()])


def write(folder):
    with tempfile.TemporaryDirectory() as tmp:
        swf = Path(tmp) / "case.swf"
        swf.write_bytes(movie())
        export_timeline.export(swf, folder)
