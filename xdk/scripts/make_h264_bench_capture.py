"""Encode an MLC1 capture or YUV4MPEG2 source for the offline benchmark.

    python xdk/scripts/make_h264_bench_capture.py --ffmpeg FFMPEG --source capture.bin --out DIR
        [--entropy cabac|cavlc] [--h264-preset ultrafast|superfast] [--width 1280 --height 720 --fps 60] [--kbps 10000] [--slices 8]
        [--deblock on|off] [--frames 600]

The source is a decoded MLC1 capture or a .y4m file (scaled if needed), so
CABAC and CAVLC captures of one source carry identical scenes. Encoder settings
follow a low-latency game stream: no B-frames, one reference, a single IDR
(long GOP), one-frame VBV, fixed slice count. Output: DIR/capture.bin (MLC1)
and DIR/capture-info.txt (same fields and FNV-1a fingerprint the console writes).
Synthetic: label results as re-encoded, not as a host capture.
"""
import argparse
import struct
import subprocess
import tempfile
from pathlib import Path

MAX_BYTES = 40 * 1024 * 1024


def read_mlc1(path):
    data = path.read_bytes()
    if data[:4] != b'MLC1':
        raise SystemExit('source is not MLC1')
    w, h, n = struct.unpack_from('>III', data, 4)
    off, units = 16, []
    for _ in range(n):
        ln, = struct.unpack_from('>I', data, off)
        units.append(data[off + 4:off + 4 + ln])
        off += 4 + ln
    return w, h, units


def split_access_units(stream):
    """Split Annex-B at access unit delimiters (NAL type 9)."""
    starts, i = [], 0
    while True:
        i = stream.find(b'\x00\x00\x01', i)
        if i < 0:
            break
        if i + 3 < len(stream) and (stream[i + 3] & 0x1F) == 9:
            starts.append(i - 1 if i > 0 and stream[i - 1] == 0 else i)
        i += 3
    starts.append(len(stream))
    return [stream[a:b] for a, b in zip(starts, starts[1:]) if b > a]


def split_mpeg2_pictures(stream):
    """One access unit per picture: a picture start code (00 00 01 00) with any
    sequence/extension/GOP headers that precede it."""
    starts, i, pending = [], 0, None
    while True:
        i = stream.find(b'\x00\x00\x01', i)
        if i < 0 or i + 3 >= len(stream):
            break
        code = stream[i + 3]
        if code in (0xB3, 0xB8) and pending is None:
            pending = i
        elif code == 0x00:
            starts.append(pending if pending is not None else i)
            pending = None
        i += 3
    starts.append(len(stream))
    return [stream[a:b] for a, b in zip(starts, starts[1:]) if b > a]


def fnv1a(data):
    h = 2166136261
    for b in data:
        h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--ffmpeg', required=True)
    p.add_argument('--source', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--codec', choices=('h264', 'mpeg2'), default='h264')
    p.add_argument('--entropy', choices=('cabac', 'cavlc'), default='cabac')
    p.add_argument('--h264-preset', choices=('ultrafast', 'superfast'),
                   help='x264 preset (default: superfast). For Lean use ultrafast, CAVLC and deblock off.')
    p.add_argument('--width', type=int, default=1280)
    p.add_argument('--height', type=int, default=720)
    p.add_argument('--fps', type=int, default=60)
    p.add_argument('--kbps', type=int, default=10000)
    p.add_argument('--slices', type=int, default=8)
    p.add_argument('--deblock', choices=('on', 'off'), default='on')
    p.add_argument('--frames', type=int, default=600)
    a = p.parse_args()
    if a.out.exists():
        raise SystemExit('refusing to overwrite ' + str(a.out))

    if a.codec != 'h264' and a.h264_preset is not None:
        p.error('--h264-preset applies only to H.264')
    is_y4m = a.source.suffix.lower() == '.y4m'
    params = [
        'cabac=%d' % (a.entropy == 'cabac'), 'slices=%d' % a.slices, 'bframes=0', 'ref=1',
        'keyint=%d' % (a.frames + 1), 'min-keyint=%d' % (a.frames + 1), 'scenecut=0',
        'vbv-maxrate=%d' % a.kbps, 'vbv-bufsize=%d' % max(1, a.kbps // a.fps), 'nal-hrd=none',
        'aud=1', 'repeat-headers=1', 'sliced-threads=0', 'threads=1',
    ]
    if a.deblock == 'off':
        params.append('no-deblock=1')
    with tempfile.TemporaryDirectory() as d:
        dst = Path(d) / 'out.h264'
        if is_y4m:
            source_args = ['-f', 'yuv4mpegpipe', '-i', str(a.source)]
        else:
            src = Path(d) / 'src.h264'
            _, _, units = read_mlc1(a.source)
            src.write_bytes(b''.join(units))
            source_args = ['-f', 'h264', '-i', str(src)]
        cmd = [a.ffmpeg, '-hide_banner', '-loglevel', 'error', '-y', '-r', str(a.fps), *source_args,
               '-frames:v', str(a.frames), '-vf', 'scale=%d:%d:flags=lanczos,format=yuv420p' % (a.width, a.height),
               '-c:v', 'libx264', '-preset', a.h264_preset or 'superfast', '-tune', 'zerolatency',
               '-profile:v', 'high' if a.entropy == 'cabac' else 'main', '-b:v', '%dk' % a.kbps,
               '-x264-params', ':'.join(params), '-f', 'h264', str(dst)]
        if a.codec == 'mpeg2':
            # I/P only, one I picture (long GOP). The MPEG-2 encoder needs a
            # VBV of a few pictures (it rejects a one-picture buffer).
            cmd = cmd[:cmd.index('-c:v')] + [
                '-c:v', 'mpeg2video', '-b:v', '%dk' % a.kbps, '-maxrate', '%dk' % a.kbps,
                '-bufsize', '%dk' % max(1, 4 * a.kbps // a.fps), '-bf', '0', '-g', str(a.frames + 1),
                '-sc_threshold', '1000000000', '-f', 'mpeg2video', str(dst)]
        subprocess.run(cmd, check=True)
        aus = (split_mpeg2_pictures if a.codec == 'mpeg2' else split_access_units)(dst.read_bytes())
    if not 1 <= len(aus) <= 600:
        raise SystemExit('unexpected access unit count %d' % len(aus))
    body = b''.join(struct.pack('>I', len(u)) + u for u in aus)
    blob = b'MLC1' + struct.pack('>III', a.width, a.height, len(aus)) + body
    if len(blob) > MAX_BYTES or max(len(u) for u in aus) > 2 * 1024 * 1024:
        raise SystemExit('capture exceeds MoonX360 limits')
    a.out.mkdir(parents=True)
    (a.out / 'capture.bin').write_bytes(blob)
    (a.out / 'capture-info.txt').write_text(
        'capture_bytes=%d\nfingerprint=%08x\nwidth=%d\nheight=%d\ntarget_fps=%d\nbitrate_kbps=%d\n'
        'slices_requested=%d\nencoded_slices=%d\n' % (len(blob), fnv1a(blob), a.width, a.height, a.fps, a.kbps,
                                                      a.slices, a.slices) +
        ('codec=mpeg2\n' if a.codec == 'mpeg2' else ''), newline='\n')
    print('%s: %d frames, %d bytes, %s' % (a.out, len(aus), len(blob),
          'mpeg2' if a.codec == 'mpeg2' else '%s, deblock %s' % (a.entropy, a.deblock)))


if __name__ == '__main__':
    main()
