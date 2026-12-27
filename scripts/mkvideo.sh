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
#   MPEG1.MPG MPEG-1 system stream: video 160x120, 25 frames at 25 fps
#             (I, P and B pictures), Layer II 32000 Hz mono, 1650 Hz
#   STEREO.MPG MPEG-1 system stream: video 200x90 (not whole macroblocks),
#             30 frames at 29.97 fps, three B pictures in a row, Layer II
#             44100 Hz stereo, 440 Hz
#   TONE.MP2  a Layer II elementary stream, 48000 Hz stereo, 1000 Hz
#   JOINT.MP3 Layer III, 44100 Hz joint stereo at 96 kbit/s: a tone that
#             goes up on one side, a click ten times a second (short
#             blocks) on both; an ID3v2 tag before it
#   LOW.MP3   Layer III, 11025 Hz mono at 16 kbit/s (MPEG 2.5), the same
#   MP3.WAV   Layer III in a WAV file, 22050 Hz mono at 32 kbit/s
#   IV32.AVI  Intel Indeo 3, made by scripts/mkiv32.py (FFmpeg has no
#             encoder for it), with its checksums in iv32.h
# FFmpeg's own decoders give the expected frames: Cinepak as 24-bit BGR,
# Video 1 as RGB 5-5-5 (bit 15 cleared), RLE as palette indices, all
# bottom-up as DIBs store them; AVITEST checksums its frames the same way.
# The audio checksum is over the stream's chunks as stored; the PCM one is
# over its decoding to 16-bit PCM (what MSACM32 must make): FFmpeg's for MS
# ADPCM and 8-bit PCM; for IMA ADPCM the decoder below, which follows the
# IMA / Microsoft description (the step added up from its bits; FFmpeg
# multiplies, (2d+1)*step/8, and differs by a few steps).
# For the MPEG files, <name>.REF holds what FFmpeg decodes, cut down:
# the average R, G, B of every 8 x 8 block of every frame (BT.601 YCbCr to
# RGB as MPGFILE converts) and every 16th 16-bit sample of the sound. The
# decoders may round differently (the IDCT, the synthesis filter), so the
# tests (tests/host/mpgtest.c, AVITEST) allow a small difference.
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
ff -f lavfi -i testsrc=size=160x120:rate=25:duration=1 -f lavfi -i "sine=frequency=1650:sample_rate=32000:duration=1" \
    -c:v mpeg1video -b:v 300k -g 6 -bf 2 -c:a mp2 -b:a 64k -ac 1 -f mpeg "$out/MPEG1.MPG"
ff -f lavfi -i testsrc=size=200x90:rate=30000/1001:duration=1 -f lavfi -i "sine=frequency=440:sample_rate=44100:duration=1" \
    -c:v mpeg1video -b:v 2M -g 12 -bf 3 -c:a mp2 -b:a 192k -ac 2 -f mpeg "$out/STEREO.MPG"
ff -f lavfi -i "sine=frequency=1000:sample_rate=48000:duration=0.3" -c:a mp2 -b:a 128k -ac 2 "$out/TONE.MP2"
sweep='0.3*sin(2*PI*(300+2000*t)*t)'
click='if(lt(mod(t,0.1),0.004),0.5*sin(2*PI*3000*t),0)'
mp3() { ff -f lavfi -i "aevalsrc='$1':s=$2:d=1" -c:a libmp3lame -b:a "$3" -write_xing 0 -metadata title=win98rw "${@:4}"; }
mp3 "$sweep+$click|0.2*sin(2*PI*700*t)+$click" 44100 96k -joint_stereo 1 "$out/JOINT.MP3"
mp3 "$sweep+$click" 11025 16k "$out/LOW.MP3"
mp3 "$sweep+$click" 22050 32k "$out/MP3.WAV"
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
for v in MPEG1.MPG STEREO.MPG TONE.MP2 JOINT.MP3 LOW.MP3 MP3.WAV; do
    if [[ $v == *.MPG ]]; then
        ff -i "$out/$v" -map 0:v -fps_mode passthrough -f rawvideo -pix_fmt yuv420p "$tmp/$v.yuv"
    fi
    ff -flags2 +skip_manual -i "$out/$v" -map 0:a -f s16le -c:a pcm_s16le "$tmp/$v.pcm"
done
python3 - "$out" "$tmp" <<'PY'
# <name>.REF: "MREF", then u32 width, height, frames, channels, samples (per
# channel), the block averages (frames x rows x columns x R G B; blocks at
# the right and bottom edges average what they hold), the samples (every
# 16th of the interleaved s16)
import struct, subprocess, sys
out, tmp = sys.argv[1], sys.argv[2]
def clip(v): return 0 if v < 0 else 255 if v > 255 else v
for name in ('MPEG1.MPG', 'STEREO.MPG', 'TONE.MP2', 'JOINT.MP3', 'LOW.MP3', 'MP3.WAV'):
    w = h = n = 0
    blocks = b''
    if name.endswith('.MPG'):
        w, h = map(int, subprocess.check_output(['ffprobe', '-v', 'error', '-select_streams', 'v', '-show_entries', 'stream=width,height',
                                                 '-of', 'csv=p=0', f'{out}/{name}']).decode().split(',')[:2])
        yuv = open(f'{tmp}/{name}.yuv', 'rb').read()
        cw, ch = (w + 1) // 2, (h + 1) // 2
        fs = w * h + 2 * cw * ch
        n = len(yuv) // fs
        for k in range(n):
            Y = yuv[k*fs:k*fs + w*h]; U = yuv[k*fs + w*h:k*fs + w*h + cw*ch]; V = yuv[k*fs + w*h + cw*ch:(k+1)*fs]
            for by in range(0, h, 8):
                for bx in range(0, w, 8):
                    s = [0, 0, 0]; c = 0
                    for y in range(by, min(by + 8, h)):
                        for x in range(bx, min(bx + 8, w)):
                            l = 298 * (Y[y*w + x] - 16) + 128
                            u = U[(y//2)*cw + x//2] - 128; v = V[(y//2)*cw + x//2] - 128
                            s[0] += clip((l + 409*v) >> 8); s[1] += clip((l - 100*u - 208*v) >> 8); s[2] += clip((l + 516*u) >> 8)
                            c += 1
                    blocks += bytes((t + c // 2) // c for t in s)
    pcm = open(f'{tmp}/{name}.pcm', 'rb').read()
    chans = int(subprocess.check_output(['ffprobe', '-v', 'error', '-select_streams', 'a', '-show_entries', 'stream=channels',
                                         '-of', 'csv=p=0', f'{out}/{name}']).decode().split(',')[0])
    samples = struct.unpack('<%dh' % (len(pcm) // 2), pcm)
    ref = b'MREF' + struct.pack('<5I', w, h, n, chans, len(samples) // chans) + blocks + struct.pack('<%dh' % len(samples[::16]), *samples[::16])
    open(f'{out}/{name.split(".")[0]}.REF', 'wb').write(ref)
PY
python3 "$root/scripts/mkiv32.py" "$out"
ls -l "$out"
