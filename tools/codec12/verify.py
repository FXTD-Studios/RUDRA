"""Run in a scratch directory with the helper, stock ffmpeg and ffprobe."""
import sys
import struct
import json
import subprocess as sp
from pathlib import Path

import numpy as np


def run(*args, data=None):
    return sp.run(args, input=data, stdout=sp.PIPE, check=True).stdout


helper = str(Path(sys.argv[1] if len(sys.argv) > 1 else 'rudra-12.exe').resolve())


def check_mxf(path, width, height, subsampling):
    # Read the CDCI picture descriptor in the header partition, independently
    # of the codec header used by ffprobe to determine decoded dimensions.
    with Path(path).open('rb') as stream:
        header = stream.read(65536)
    key = bytes.fromhex('060e2b34025301010d01010101012800')
    pos = header.index(key) + len(key)
    length = header[pos]
    pos += 1
    if length & 128:
        count = length & 127
        length = int.from_bytes(header[pos:pos + count], 'big')
        pos += count
    end = pos + length
    fields = {}
    while pos < end:
        tag, size = struct.unpack_from('>HH', header, pos)
        pos += 4
        fields[tag] = int.from_bytes(header[pos:pos + size], 'big')
        pos += size
    expected = {0x3208: height, 0x3209: width, 0x3301: 12, 0x3302: subsampling,
                0x3304: 256, 0x3305: 3760, 0x3306: 3585}
    for tag, value in expected.items():
        if fields.get(tag) != value:
            raise ValueError(f'{path} MXF tag {tag:04x} expected {value}, got {fields.get(tag)}')


def verify(codec, profile, pix, ext):
    w, h = 2048, 512
    planes = []
    for i in range(3):
        width = w // 2 if i and '422' in pix else w
        y, x = np.indices((h, width))
        low = np.minimum(256 + (y // 16) * 128 + x * 128 // width, 3840 if i else 3760)
        detail = 2048 + 1200 * np.sin(x / 9 + i) + 400 * np.cos(y / 4)
        planes.append((low, detail.round(), np.where(x % 16 < 8, 256, 3760)))
    src = np.array([np.concatenate([p[f].ravel() for p in planes])
                    for f in range(3)], dtype='<u2')
    opts = ['-qscale:v', '1'] if codec == 'prores_ks' else []
    output = f'test-{profile}.{ext}'
    run(helper, '-v', 'error', '-y', '-f', 'rawvideo',
        '-pix_fmt', pix, '-s', f'{w}x{h}', '-r', '24', '-i', 'pipe:0',
        *opts, '-c:v', codec, '-profile:v', profile, '-pix_fmt', '+' + pix, output,
        data=src.tobytes())
    if ext == 'mxf':
        check_mxf(output, w, h, 2 if '422' in pix else 1)
    meta = json.loads(run('ffprobe', '-v', 'error', '-show_streams', '-of', 'json', output))['streams'][0]
    print(output, meta['profile'], meta['pix_fmt'], meta.get('bits_per_raw_sample'))
    decoded = run('ffmpeg', '-v', 'error', '-xerror', '-i', output,
                  '-pix_fmt', '+' + pix, '-f', 'rawvideo', 'pipe:1')
    dst = np.frombuffer(decoded, '<u2').reshape(src.shape)
    err = abs(dst.astype(int) - src)
    print('mean', err.mean(axis=1), 'max', err.max(axis=1))
    for plane in np.split(dst[0], [w*h, (src.shape[1]+w*h)//2]):
        print('levels', np.unique(plane).size, plane.min(), plane.max())

    expected = {'5': 'XQ', 'dnxhr_444': 'DNXHR 444', 'dnxhr_hqx': 'DNXHR HQX'}
    if meta['profile'] != expected[profile]:
        raise ValueError('Wrong profile')
    np.testing.assert_array_equal(dst[0], src[0])
    np.testing.assert_array_equal(dst[2], src[2])
    if meta['pix_fmt'] != pix or int(meta['bits_per_raw_sample']) != 12 or err[1].mean() > 6:
        raise ValueError('Unexpected pixel format, depth or transform error')


def verify_alpha():
    # Exercise partial edge blocks, every 12-bit code and runs across slices.
    w, h = 514, 290
    pix = 'yuva444p12le'
    output = 'xq-alpha.mov'
    src = np.full((4, 4, h, w), 2048, dtype='<u2')
    src[0, 3] = np.arange(w * h).reshape(h, w) % 4096
    src[1, 3] = 0
    src[2, 3] = 4095
    src[3, 3] = np.random.default_rng(42).integers(0, 4096, (h, w))
    run(helper, '-v', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', pix,
        '-s', f'{w}x{h}', '-r', '24', '-i', 'pipe:0', '-c:v', 'prores_ks',
        '-profile:v', '5', '-qscale:v', '1', '-alpha_bits', '16',
        '-pix_fmt', '+' + pix, output, data=src.tobytes())
    decoded = run('ffmpeg', '-v', 'error', '-xerror', '-i', output,
                  '-pix_fmt', '+' + pix, '-f', 'rawvideo', 'pipe:1')
    dst = np.frombuffer(decoded, '<u2').reshape(src.shape)
    np.testing.assert_array_equal(dst, src)
    print('XQ straight alpha, all 4096 codes, transparent, opaque and random PASS')


if __name__ == '__main__':
    verify_alpha()
    verify('prores_ks', '5', 'yuv444p12le', 'mov')
    verify('dnxhd', 'dnxhr_444', 'yuv444p12le', 'mxf')
    verify('dnxhd', 'dnxhr_hqx', 'yuv422p12le', 'mxf')
