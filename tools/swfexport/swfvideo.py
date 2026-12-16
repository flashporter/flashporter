"""Embedded video of a SWF to FLV files: DefineVideoStream (60) and its VideoFrame (61) tags.

A SWF can hold a video in its timeline (Lume, a Flash 8 game, has four). The frames are the
codec's own packets, the same that an FLV file carries, so they are written out as they are,
each in an FLV video tag. Nothing is decoded or re-encoded; a player or FFmpeg can read the
result (ffmpeg -i 175.flv ...).

What differs between a SWF's VideoFrame and an FLV video tag (SWF and FLV file format
specifications, version 10):
- the FLV tag begins with a byte of frame type (1 key, 2 inter, 3 disposable) and codec id;
  the SWF has no such byte. The type is read from the packet: the H.263 picture type, the
  VP6 frame header's first bit, a screen video frame that sends every block (in screen
  video 2, none of them a difference to the frame before);
- VP6 (codec 4) and VP6 with alpha (codec 5) have one more byte in FLV: how many pixels to
  cut from the right and the bottom of the coded size (a multiple of 16) to get the shown size.

Each frame is placed at FrameNum / the movie's frame rate: an embedded video plays one of its
frames a movie frame. A frame number seen twice keeps its first packet (a movie that places a
stream in two sprites repeats its frames); two different packets for one frame are an error.
"""
import struct

CODECS = {2: "Sorenson H.263", 3: "screen video", 4: "On2 VP6", 5: "On2 VP6 with alpha", 6: "screen video 2"}

KEY, INTER, DISPOSABLE = 1, 2, 3


class Stream:
    """One DefineVideoStream and the frames found for it."""

    def __init__(self, cid, frames, width, height, codec):
        self.cid = cid
        self.declared = frames
        self.width = width
        self.height = height
        self.codec = codec
        self.packets = {}  # frame number -> the packet
        self.repeated = 0
        self.conflicts = []


def read_stream(body):
    """DefineVideoStream: id, frames, width, height, flags, codec."""
    if len(body) < 10:
        raise ValueError("DefineVideoStream of %d bytes, 10 needed" % len(body))
    cid, frames, width, height = struct.unpack_from("<HHHH", body, 0)
    return Stream(cid, frames, width, height, body[9])


def read_frame(body):
    """VideoFrame: -> (stream id, frame number, packet)."""
    if len(body) < 4:
        raise ValueError("VideoFrame of %d bytes, 4 needed" % len(body))
    sid, num = struct.unpack_from("<HH", body, 0)
    return sid, num, body[4:]


def add_frame(stream, num, packet):
    old = stream.packets.get(num)
    if old is None:
        stream.packets[num] = packet
    elif old == packet:
        stream.repeated += 1
    else:
        stream.conflicts.append(num)


def _bits(data, at, n):
    """n bits of data from bit `at`, MSB first; None past the end."""
    if (at + n + 7) // 8 > len(data):
        return None
    v = int.from_bytes(data[at // 8:(at + n + 7) // 8], "big")
    return (v >> (-(at + n) % 8)) & ((1 << n) - 1)


def h263_type(packet):
    """The FLV frame type of a Sorenson H.263 picture, or None when its header cannot be read."""
    if _bits(packet, 0, 17) != 1:  # the picture start code
        return None
    size = _bits(packet, 30, 3)  # after the version (5) and the temporal reference (8)
    at = 33 + {0: 16, 1: 32}.get(size, 0)  # a custom size: two 8-bit or two 16-bit numbers
    kind = _bits(packet, at, 2)
    return {0: KEY, 1: INTER, 2: DISPOSABLE}.get(kind)


def screen_type(packet, version=1):
    """Screen video (codec 3) and screen video 2 (codec 6): a key frame sends every block (a block of size 0
    is unchanged). In version 2 a block's first byte also says when it is a difference to the frame before
    (HasDiffBlocks, 0x04) or compressed with it (ZlibPrimeCompressPrevious, 0x01). A version 2 frame with a
    palette or an I-frame image (the flags byte after the sizes) is not read: None."""
    if len(packet) < 4 + (version == 2):
        return None
    bw, w = _bits(packet, 0, 4), _bits(packet, 4, 12)
    bh, h = _bits(packet, 16, 4), _bits(packet, 20, 12)
    bw, bh = (bw + 1) * 16, (bh + 1) * 16
    blocks = ((w + bw - 1) // bw) * ((h + bh - 1) // bh)
    at = 4
    if version == 2:
        if packet[4] & 0x03:  # HasIFrameImage, HasPaletteInfo
            return None
        at = 5
    kind = KEY
    for _ in range(blocks):
        if at + 2 > len(packet):
            return None
        size = struct.unpack_from(">H", packet, at)[0]
        if size and at + 2 >= len(packet):
            return None
        if size == 0 or (version == 2 and packet[at + 2] & 0x05):
            kind = INTER
        at += 2 + size
    return kind if at == len(packet) else None


def frame_type(codec, packet, first):
    """-> (FLV frame type, read from the packet or not)."""
    kind = None
    if codec == 2:
        kind = h263_type(packet)
    elif codec == 4 and packet:
        kind = INTER if packet[0] & 0x80 else KEY
    elif codec == 5 and len(packet) > 3:  # OffsetToAlpha (UI24), then the VP6 frame
        kind = INTER if packet[3] & 0x80 else KEY
    elif codec in (3, 6):
        kind = screen_type(packet, 1 if codec == 3 else 2)
    if kind is not None:
        return kind, True
    return (KEY if first else INTER), False


def _amf_string(s):
    b = s.encode("utf-8")
    return struct.pack(">H", len(b)) + b


def _flv_tag(kind, ms, data):
    ms = max(0, int(ms))
    head = struct.pack(">B", kind) + len(data).to_bytes(3, "big") + (ms & 0xFFFFFF).to_bytes(3, "big")
    head += bytes([(ms >> 24) & 0xFF]) + b"\0\0\0"
    return head + data + struct.pack(">I", 11 + len(data))


def flv_bytes(stream, frame_rate):
    """-> (the FLV file, notes)."""
    rate = frame_rate if frame_rate and frame_rate > 0 else 12.0
    notes = ["%s, %dx%d, %d of %d frames" % (CODECS.get(stream.codec, "codec %d" % stream.codec),
                                             stream.width, stream.height, len(stream.packets), stream.declared)]
    if not frame_rate or frame_rate <= 0:
        notes.append("the movie has no frame rate: 12 frames a second taken")
    if stream.repeated:
        notes.append("%d repeated frames left out" % stream.repeated)
    if stream.codec not in CODECS:
        notes.append("codec %d is not in the SWF specification: the packets as they are" % stream.codec)
    nums = sorted(stream.packets)
    duration = (nums[-1] + 1) / rate if nums else 0.0
    meta = b"\x02" + _amf_string("onMetaData") + b"\x08" + struct.pack(">I", 5)
    for key, value in (("duration", duration), ("width", stream.width), ("height", stream.height),
                       ("framerate", rate), ("videocodecid", stream.codec)):
        meta += _amf_string(key) + b"\x00" + struct.pack(">d", float(value))
    meta += b"\x00\x00\x09"
    out = bytearray(b"FLV\x01\x01" + struct.pack(">I", 9) + b"\0\0\0\0")  # video only; PreviousTagSize0
    out += _flv_tag(18, 0, meta)
    guessed = 0
    keys = 0
    for i, num in enumerate(nums):
        packet = stream.packets[num]
        kind, read = frame_type(stream.codec, packet, i == 0)
        guessed += 0 if read else 1
        keys += 1 if kind == KEY else 0
        extra = b""
        if stream.codec in (4, 5):
            extra = bytes([((-stream.width) % 16) << 4 | ((-stream.height) % 16)])
        out += _flv_tag(9, round(num * 1000 / rate), bytes([kind << 4 | (stream.codec & 0xF)]) + extra + packet)
    notes.append("%d key frames" % keys)
    if guessed:
        notes.append("%d frame types not read from the packet (the first as a key frame, the rest as inter)" % guessed)
    return bytes(out), notes
