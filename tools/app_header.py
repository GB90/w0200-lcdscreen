"""编译后填写固件头 (偏移 0x200): 长度和 CRC32。bootloader 据此判断固件是否完整。"""
import struct
import sys
import zlib

HDR = 0x200
MAGIC = 0x31505041          # "APP1"


def patch(path):
    data = bytearray(open(path, "rb").read())
    while len(data) % 4:
        data.append(0xFF)
    if len(data) < HDR + 12 or struct.unpack_from("<I", data, HDR)[0] != MAGIC:
        raise SystemExit("%s: 偏移 0x200 处没有固件头" % path)
    struct.pack_into("<I", data, HDR + 4, len(data))
    crc = zlib.crc32(bytes(data[:HDR + 8]) + bytes(data[HDR + 12:])) & 0xFFFFFFFF
    struct.pack_into("<I", data, HDR + 8, crc)
    open(path, "wb").write(data)
    print("app header: size %d, crc %08X" % (len(data), crc))


if __name__ == "__main__":
    patch(sys.argv[1])
