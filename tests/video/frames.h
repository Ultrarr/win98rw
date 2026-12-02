/* Made by scripts/mkvideo.sh from FFmpeg's decoding of the AVI files in tests/video:
 * CRC-32 of each frame (DIB rows, bottom up), of the audio chunks and of
 * the audio decoded to 16-bit PCM. */
struct vidcheck { const char *file; int w, h, bpp; unsigned frames; unsigned audio_bytes, audio_crc, pcm_bytes, pcm_crc; unsigned crc[16]; };
static const struct vidcheck vidchecks[] = {
    { "CVID.AVI", 160, 120, 24, 10, 11264u, 0x6e9aa162u, 44902u, 0x17f9757du, { 0x4a3ed3aau, 0x34c701cdu, 0x192f96fdu, 0x1d52b682u, 0xa0389035u, 0xe1ff389eu, 0x6294b69au, 0x078112a5u, 0x5042f944u, 0x612c7b33u } },
    { "MSVC.AVI", 128, 96, 16, 8, 9216u, 0x1fc2829bu, 36648u, 0xb1e8437du, { 0xa7a77bd0u, 0xeca26732u, 0x99322064u, 0xc88ec3b6u, 0xd8f6d33du, 0xb9a3d0dau, 0xee3e3f9eu, 0x665e988bu } },
    { "RLE.AVI", 128, 96, 8, 8, 8820u, 0xd9343805u, 17640u, 0x133fd5b8u, { 0x22bfc79eu, 0x8aeceb0eu, 0xc25928f8u, 0x14963219u, 0xd652c191u, 0x1774a898u, 0x0a7652bau, 0x04e0412fu } },
};
