# 将程序截取的 PPM(P6) 转为 PNG, 仅用标准库
import struct, zlib, sys, os, glob

def ppm_to_png(src, dst):
    with open(src, 'rb') as f:
        data = f.read()
    # 解析 P6 头
    parts = data.split(b'\n', 3)
    assert parts[0].strip() == b'P6'
    w, h = map(int, parts[1].split())
    maxv = int(parts[2])
    px = parts[3]
    assert maxv == 255 and len(px) == w * h * 3
    raw = b''.join(b'\x00' + px[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(tag, payload):
        c = struct.pack('>I', len(payload)) + tag + payload
        return c + struct.pack('>I', zlib.crc32(tag + payload) & 0xffffffff)
    png = b'\x89PNG\r\n\x1a\n'
    png += chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
    png += chunk(b'IDAT', zlib.compress(raw, 6))
    png += chunk(b'IEND', b'')
    with open(dst, 'wb') as f:
        f.write(png)
    print('png:', dst)

if __name__ == '__main__':
    folder = sys.argv[1] if len(sys.argv) > 1 else '.'
    for p in sorted(glob.glob(os.path.join(folder, '*.ppm'))):
        ppm_to_png(p, os.path.splitext(p)[0] + '.png')
