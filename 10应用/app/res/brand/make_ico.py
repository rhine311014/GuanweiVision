#!/usr/bin/env python3
# 20261127 ZJH 把本目录下 guanwei_<尺寸>.png 拼成 guanwei.ico（exe 图标）。只用 Python 自带的库。
# 用法：python make_ico.py          （换了图标的 PNG 之后跑一次，再重新编译）
# 256 那张按 PNG 原样放进去，其余尺寸放成 32 位位图（老的资源编译器不认小尺寸的 PNG 图标）
import pathlib
import struct
import sys
import zlib

SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)  # 20261127 ZJH ico 里带的尺寸（100% ~ 250% 缩放都有原图）
HERE = pathlib.Path(__file__).resolve().parent


# 20261127 ZJH 读一张 8 位 RGBA、不隔行的 PNG
# 返回: (宽, 高, 自上而下的各行 RGBA 字节)
def read_png(path):
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path.name} 不是 PNG")
    pos, idat, width, height = 8, b"", 0, 0
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos : pos + 8])
        body = data[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or color != 6 or interlace != 0:
                raise ValueError(f"{path.name} 要 8 位 RGBA、不隔行的 PNG（现在是位深 {depth}、类型 {color}）")
        elif kind == b"IDAT":
            idat += body
    raw = zlib.decompress(idat)
    stride = width * 4
    rows, prev = [], bytearray(stride)
    for y in range(height):
        base = y * (stride + 1)
        mode, line = raw[base], bytearray(raw[base + 1 : base + 1 + stride])
        # 20261127 ZJH PNG 的五种行滤波还原
        for i in range(stride):
            left = line[i - 4] if i >= 4 else 0
            up = prev[i]
            up_left = prev[i - 4] if i >= 4 else 0
            if mode == 1:
                line[i] = (line[i] + left) & 255
            elif mode == 2:
                line[i] = (line[i] + up) & 255
            elif mode == 3:
                line[i] = (line[i] + (left + up) // 2) & 255
            elif mode == 4:
                p = left + up - up_left
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - up_left)
                pred = left if pa <= pb and pa <= pc else (up if pb <= pc else up_left)
                line[i] = (line[i] + pred) & 255
        rows.append(bytes(line))
        prev = line
    return width, height, rows


# 20261127 ZJH 一张图做成 ico 里的位图条目：信息头（高度写两倍）+ 自下而上的 BGRA + 1 位透明掩码
def bmp_entry(width, height, rows):
    header = struct.pack("<IiiHHIIiiII", 40, width, height * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    pixels = bytearray()
    for row in reversed(rows):
        for x in range(width):
            r, g, b, a = row[x * 4 : x * 4 + 4]
            pixels += bytes((b, g, r, a))
    mask_stride = ((width + 31) // 32) * 4
    mask = bytearray()
    for row in reversed(rows):
        line = bytearray(mask_stride)
        for x in range(width):
            if row[x * 4 + 3] == 0:  # 20261127 ZJH 全透明的点在掩码里置 1
                line[x // 8] |= 0x80 >> (x % 8)
        mask += line
    return header + bytes(pixels) + bytes(mask)


def main():
    entries = []
    for size in SIZES:
        path = HERE / f"guanwei_{size}.png"
        if not path.exists():
            print(f"缺 {path.name}", file=sys.stderr)
            return 1
        width, height, rows = read_png(path)
        if (width, height) != (size, size):
            print(f"{path.name} 应该是 {size}×{size}，实际 {width}×{height}", file=sys.stderr)
            return 1
        entries.append((size, path.read_bytes() if size >= 256 else bmp_entry(width, height, rows)))
    out = bytearray(struct.pack("<HHH", 0, 1, len(entries)))
    offset = 6 + 16 * len(entries)
    for size, blob in entries:
        out += struct.pack("<BBBBHHII", size & 255, size & 255, 0, 0, 1, 32, len(blob), offset)  # 20261127 ZJH 256 写成 0
        offset += len(blob)
    for _, blob in entries:
        out += blob
    (HERE / "guanwei.ico").write_bytes(bytes(out))
    print(f"guanwei.ico：{len(entries)} 个尺寸，{len(out)} 字节")
    return 0


if __name__ == "__main__":
    sys.exit(main())
