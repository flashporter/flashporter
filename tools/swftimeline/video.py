"""An embedded video of a SWF (DefineVideoStream) as the engine plays it (flash/video_decode.c): MPEG-1 pictures.

The SWF's own codecs (Sorenson H.263, screen video, VP6) are too slow or missing on the 3DS, so FFmpeg decodes them here
and writes MPEG-1 without B pictures. A group (a key picture and those after it) is at most GROUP pictures long, and one
starts wherever the timeline jumps to: a jump then decodes one picture.

The file, little endian: "SVID", then u32 width, height (of the coded pictures), pictures, groups, frames; for each frame
of the video a u16: which picture it shows (a frame the SWF does not have shows the one before it), padded to 4 bytes;
for each group and one past the last (u32 its first picture, u32 where its bytes start in the file); the groups.
"""
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "swfexport"))
import swfvideo  # noqa: E402

MAGIC = b"SVID"
GROUP = 12
QUALITY = 3  # FFmpeg's quantizer: 2 is the best it takes, 31 the worst
SEQUENCE, PICTURE = b"\0\0\1\xb3", b"\0\0\1\0"


class VideoError(ValueError):
    pass


def coded_size(width, height, stage_width, stage_height, screen=(400, 240)):
    """as large as the picture is on the top screen when the stage fills it, never larger than the video; even numbers"""
    scale = min(1.0, screen[0] / max(1, stage_width), screen[1] / max(1, stage_height))
    return max(16, round(width * scale / 2) * 2), max(16, round(height * scale / 2) * 2)


def groups_of(data):
    """[(pictures, bytes)] of an MPEG-1 video stream: each begins with a sequence header"""
    starts, at = [], data.find(SEQUENCE)
    while at >= 0:
        starts.append(at)
        at = data.find(SEQUENCE, at + 4)
    out = []
    for a, b in zip(starts, starts[1:] + [len(data)]):
        group = data[a:b]
        out.append((group.count(PICTURE), group))
    return out


def file_bytes(width, height, shown, groups):
    """shown: for each frame the picture it shows"""
    pictures = sum(n for n, _ in groups)
    head = MAGIC + struct.pack("<5I", width, height, pictures, len(groups), len(shown))
    table = struct.pack("<%dH" % len(shown), *shown)
    table += bytes(-len(table) % 4)
    at = len(head) + len(table) + 8 * (len(groups) + 1)
    index, first = b"", 0
    for n, group in groups:
        index += struct.pack("<2I", first, at)
        first += n
        at += len(group)
    index += struct.pack("<2I", first, at)
    return head + table + index + b"".join(g for _, g in groups)


def encode(source, count, size, cuts=()):
    """the video file `source` (count pictures) as MPEG-1 groups; cuts: pictures that begin a group"""
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg is None:
        raise VideoError("ffmpeg not found")
    keys = sorted({0} | {c for c in cuts if 0 < c < count})
    # the picture's own number is its time: 25 a second, whatever the movie's rate is (the timeline says which is shown).
    # Colours: BT.601 with 16..235, as Flash's codecs have them and flash/video_decode.c turns them into RGB
    filters = "setpts=N/25/TB,scale=%d:%d:flags=lanczos,format=yuv420p" % size
    r = subprocess.run([ffmpeg, "-loglevel", "error", "-i", str(source), "-an", "-vf", filters, "-r", "25", "-fps_mode", "cfr",
                        "-c:v", "mpeg1video", "-q:v", str(QUALITY), "-qmin", str(QUALITY), "-qmax", str(QUALITY), "-bf", "0", "-g", str(GROUP),
                        "-sc_threshold", "1000000000", "-force_key_frames", ",".join("%.3f" % max(0, k / 25 - 0.01) for k in keys),
                        "-f", "mpeg1video", "-"], stdin=subprocess.DEVNULL, capture_output=True)
    if r.returncode != 0:
        raise VideoError("ffmpeg: %s" % r.stderr.decode("utf-8", "replace").strip()[-300:])
    groups = groups_of(r.stdout)
    if sum(n for n, _ in groups) != count:
        raise VideoError("%d pictures became %d" % (count, sum(n for n, _ in groups)))
    return groups


def convert(stream, rate, stage, jumps):
    """swfvideo.Stream -> the file's bytes. stage: (width, height); jumps: frames the timeline jumps to"""
    numbers = sorted(stream.packets)
    if not numbers:
        raise VideoError("no frames")
    shown, at = [], 0
    for n in range(max(stream.declared, numbers[-1] + 1)):
        while at + 1 < len(numbers) and numbers[at + 1] <= n:
            at += 1
        shown.append(at)
    size = coded_size(stream.width, stream.height, *stage)
    with tempfile.TemporaryDirectory() as folder:
        source = Path(folder) / "video.flv"
        flv = swfvideo.flv_bytes(stream, rate)
        source.write_bytes(flv[0] if isinstance(flv, tuple) else flv)
        groups = encode(source, len(numbers), size, [shown[j] for j in jumps if j < len(shown)])
    return file_bytes(*size, shown, groups)
