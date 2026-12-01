#!/usr/bin/env bash
# Makes the test videos in tests/video/ and the frame checksums AVITEST
# compares against (tests/video/frames.h). Run by hand, with FFmpeg on
# PATH; the results are committed, so the build and CI need no FFmpeg.
#   CVID.AVI  Cinepak 160x120, 10 frames at 10 fps, IMA ADPCM 22050 Hz
#             mono, a 660 Hz tone
#   MSVC.AVI  Microsoft Video 1 (RGB 5-5-5) 128x96, 8 frames at 10 fps,
#             MS ADPCM 22050 Hz mono, 880 Hz
#   RLE.AVI   Microsoft RLE (8 bits) 128x96, 8 frames at 10 fps,
#             8-bit PCM 11025 Hz mono, 550 Hz
# FFmpeg's own decoders give the expected frames: Cinepak as 24-bit BGR,
# Video 1 as RGB 5-5-5 (bit 15 cleared), RLE as palette indices, all
# bottom-up as DIBs store them; AVITEST checksums its frames the same way.
# The audio checksum is over the stream's chunks as stored; the PCM one is
# over its decoding to 16-bit PCM (what MSACM32 must make): FFmpeg's for MS
# ADPCM and 8-bit PCM; for IMA ADPCM the decoder below, which follows the
# IMA / Microsoft description (the step added up from its bits; FFmpeg
# multiplies, (2d+1)*step/8, and differs by a few steps).
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out="$root/tests/video"
mkdir -p "$out"
ff() { ffmpeg -hide_banner -loglevel error -y -bitexact "$@"; }
ff -f lavfi -i testsrc=size=160x120:rate=10:duration=1 -f lavfi -i "sine=frequency=660:sample_rate=22050:duration=1" \
    -c:v cinepak -c:a adpcm_ima_wav -ac 1 -fflags +bitexact "$out/CVID.AVI"
ff -f lavfi -i testsrc=size=128x96:rate=10:duration=0.8 -f lavfi -i "sine=frequency=880:sample_rate=22050:duration=0.8" \
    -c:v msvideo1 -pix_fmt rgb555le -c:a adpcm_ms -ac 1 -fflags +bitexact "$out/MSVC.AVI"
ff -f lavfi -i "testsrc=size=128x96:rate=10:duration=0.8,format=pal8" -f lavfi -i "sine=frequency=550:sample_rate=11025:duration=0.8" \
    -c:v msrle -c:a pcm_u8 -ac 1 -fflags +bitexact "$out/RLE.AVI"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
ff -i "$out/CVID.AVI" -map 0:v -fps_mode passthrough -vf vflip -f rawvideo -pix_fmt bgr24 "$tmp/cvid.raw"
ff -i "$out/MSVC.AVI" -map 0:v -fps_mode passthrough -vf vflip -f rawvideo -pix_fmt rgb555le "$tmp/msvc.raw"
ff -i "$out/RLE.AVI" -map 0:v -fps_mode passthrough -vf vflip -f rawvideo -pix_fmt pal8 "$tmp/rle.raw"
for v in msvc rle; do
    ff -i "$out/${v^^}.AVI" -map 0:a -f s16le -c:a pcm_s16le "$tmp/$v.pcm"
done
python3 - "$out" "$tmp" <<'PY'
import struct, sys, zlib
out, tmp = sys.argv[1], sys.argv[2]
def audio(path):
    d = open(path, 'rb').read()
    i = d.index(b'idx1'); n = struct.unpack('<I', d[i+4:i+8])[0]
    movi = d.index(b'movi')
    data = b''
    for k in range(n // 16):
        cid, fl, off, sz = struct.unpack('<4sIII', d[i+8+16*k:i+24+16*k])
        if cid[2:] == b'wb':
            data += d[movi + off + 8:movi + off + 8 + sz]
    f = d.index(b'strf', d.index(b'auds'))
    return data, struct.unpack('<H', d[f+20:f+22])[0]
IMA_INDEX = [-1, -1, -1, -1, 2, 4, 6, 8] * 2
IMA_STEP = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80,
            88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598,
            658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
            3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289,
            16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767]
def ima_mono(data, align):
    out = []
    for b in range(0, len(data), align):
        blk = data[b:b+align]
        pred, idx = struct.unpack('<h', blk[0:2])[0], min(blk[2], 88)
        out.append(pred)
        for v in blk[4:]:
            for nib in (v & 15, v >> 4):
                st = IMA_STEP[idx]
                diff = (st >> 3) + (st if nib & 4 else 0) + (st >> 1 if nib & 2 else 0) + (st >> 2 if nib & 1 else 0)
                pred = max(-32768, min(32767, pred - diff if nib & 8 else pred + diff))
                idx = max(0, min(88, idx + IMA_INDEX[nib]))
                out.append(pred)
    return struct.pack('<%dh' % len(out), *out)
lines = ['/* Made by scripts/mkvideo.sh from FFmpeg\'s decoding of the AVI files in tests/video:',
         ' * CRC-32 of each frame (DIB rows, bottom up), of the audio chunks and of',
         ' * the audio decoded to 16-bit PCM. */',
         'struct vidcheck { const char *file; int w, h, bpp; unsigned frames; unsigned audio_bytes, audio_crc, pcm_bytes, pcm_crc; unsigned crc[16]; };',
         'static const struct vidcheck vidchecks[] = {']
for name, raw, w, h, bpp in (('CVID.AVI', 'cvid', 160, 120, 24), ('MSVC.AVI', 'msvc', 128, 96, 16), ('RLE.AVI', 'rle', 128, 96, 8)):
    d = open(f'{tmp}/{raw}.raw', 'rb').read()
    fs = w * h * bpp // 8 + (1024 if bpp == 8 else 0)
    crcs = []
    for k in range(len(d) // fs):
        f = d[k*fs:k*fs + w*h*bpp//8]
        if bpp == 16:
            f = b''.join(struct.pack('<H', v & 0x7FFF) for (v,) in struct.iter_unpack('<H', f))
        crcs.append(zlib.crc32(f))
    a, align = audio(f'{out}/{name}')
    pcm = ima_mono(a, align) if raw == 'cvid' else open(f'{tmp}/{raw}.pcm', 'rb').read()
    lines.append('    { "%s", %d, %d, %d, %d, %du, 0x%08xu, %du, 0x%08xu, { %s } },' % (name, w, h, bpp, len(crcs), len(a), zlib.crc32(a),
                 len(pcm), zlib.crc32(pcm),
                 ', '.join('0x%08xu' % c for c in crcs)))
lines.append('};')
open(f'{out}/frames.h', 'w').write('\n'.join(lines) + '\n')
PY
ls -l "$out"
