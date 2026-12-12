"""串口屏上位机: 库 + 命令行

  python dwscreen.py --port COM31 info
  python dwscreen.py --port COM31 page 2
  python dwscreen.py --port COM31 light 50
  python dwscreen.py --port COM31 text 0x1010 "水箱已满"
  python dwscreen.py --port COM31 num 0x1000 75
  python dwscreen.py --port COM31 read 0x1000 4
  python dwscreen.py --port COM31 upgrade demo\\demo.res.bin --baud 921600
  python dwscreen.py --jlink info          (不接串口, 经 J-Link 直接往固件的接收缓冲区注入, 仅用于开发测试)

帧格式、命令见 docs\\protocol.md。
"""
import argparse
import os
import re
import struct
import sys
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
RES_HDR_BYTES = 64          # 资源包扇区 0 里有内容的部分
RES_BODY = 0x1000


class ProtocolError(Exception):
    pass


def crc16(data):
    crc = 0xFFFF
    for b in data:
        crc ^= b
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


# ------------------------------------------------------------------ 传输层

class SerialTransport:
    def __init__(self, port, baud=115200):
        import serial
        self.ser = serial.Serial(port, baud, timeout=0.02)
        self.port = port

    def write(self, data):
        self.ser.write(data)

    def read(self):
        # 有多少读多少; 固定读 512 字节会让每条应答都等满 timeout
        return self.ser.read(self.ser.in_waiting or 1)

    def set_baud(self, baud):
        self.ser.baudrate = baud

    def flush_input(self):
        self.ser.reset_input_buffer()

    def close(self):
        self.ser.close()


class JLinkTransport:
    """开发测试用: 绕过串口, 经 J-Link 往固件接收环形缓冲区写入, 从发送日志读回应答。
    不会让 CPU 停下; 与真实串口走同一套协议解析代码。"""

    RX_SIZE = 16384

    def __init__(self, serial_no=69403959, map_file=None):
        import pylink
        map_file = map_file or os.path.join(HERE, "..", "firmware", "out", "screen.map")
        text = open(map_file, encoding="latin-1").read()

        def sym(name):
            return int(re.search(r"^\s+%s\s+(0x[0-9a-f]+)\s" % name, text, re.M).group(1), 16)

        self.a_rx, self.a_head, self.a_tail = sym("g_rx"), sym("g_rx_head"), sym("g_rx_tail")
        self.a_log, self.a_logn = sym("g_txlog"), sym("g_txlog_n")
        self.j = pylink.JLink(lib=pylink.library.Library(
            r"C:\Program Files\SEGGER\JLink_V794h\JLink_x64.dll"))
        self.j.open(serial_no=serial_no)
        self.j.set_tif(pylink.enums.JLinkInterfaces.SWD)
        self.j.connect("Cortex-M4", speed=4000)
        self.seen = self.j.memory_read32(self.a_logn, 1)[0]

    def write(self, data):
        data = bytes(data)
        while True:
            head, tail = self.j.memory_read32(self.a_head, 1)[0], self.j.memory_read32(self.a_tail, 1)[0]
            if head - tail + len(data) < self.RX_SIZE:
                break
            time.sleep(0.005)
        pos = head % self.RX_SIZE
        first = min(len(data), self.RX_SIZE - pos)
        self.j.memory_write8(self.a_rx + pos, list(data[:first]))
        if first < len(data):
            self.j.memory_write8(self.a_rx, list(data[first:]))
        self.j.memory_write32(self.a_head, [head + len(data)])

    def read(self):
        n = self.j.memory_read32(self.a_logn, 1)[0]
        if n == self.seen:
            time.sleep(0.003)
            return b""
        cnt = (n - self.seen) & 0xFFFFFFFF
        cnt = min(cnt, 1024)
        out = bytearray()
        for i in range(self.seen, self.seen + cnt):
            out.append(self.j.memory_read8(self.a_log + (i & 1023), 1)[0])
        self.seen = n
        return bytes(out)

    def set_baud(self, baud):
        pass

    def flush_input(self):
        self.seen = self.j.memory_read32(self.a_logn, 1)[0]

    def close(self):
        self.j.close()


# ------------------------------------------------------------------ 屏

class Screen:
    def __init__(self, transport, crc=False, timeout=1.0):
        self.t = transport
        self.crc = crc
        self.timeout = timeout
        self.buf = bytearray()

    # ---- 帧 ----
    def frame(self, payload):
        payload = bytes(payload)
        body = payload + (struct.pack("<H", crc16(payload)) if self.crc else b"")
        return b"\x5A\xA5" + bytes([len(body)]) + body

    def _take_frame(self):
        b = self.buf
        while len(b) >= 3:
            if b[0] != 0x5A or b[1] != 0xA5:
                del b[0]
                continue
            n = b[2]
            if len(b) < 3 + n:
                return None
            body = bytes(b[3:3 + n])
            del b[:3 + n]
            if self.crc:
                if len(body) < 3 or crc16(body[:-2]) != struct.unpack("<H", body[-2:])[0]:
                    continue
                body = body[:-2]
            return body
        return None

    def request(self, payload, timeout=None, retries=2):
        """发一帧, 收一帧应答 (应答命令字必须与请求相同)"""
        payload = bytes(payload)
        for attempt in range(retries + 1):
            self.buf.clear()
            self.t.flush_input()
            self.t.write(self.frame(payload))
            end = time.time() + (timeout or self.timeout)
            while time.time() < end:
                self.buf += self.t.read()
                f = self._take_frame()
                if f is not None and f[0] == payload[0]:
                    return f
        raise ProtocolError("没有应答: %s" % payload[:6].hex(" "))

    # ---- 变量 ----
    def write_vp(self, addr, data):
        data = bytes(data)
        if len(data) % 2:
            data += b"\x00"
        r = self.request(b"\x82" + struct.pack(">H", addr) + data)
        if r[1:3] != b"OK":
            raise ProtocolError("写变量失败 %s" % r.hex(" "))

    def write_words(self, addr, words):
        self.write_vp(addr, b"".join(struct.pack(">H", w & 0xFFFF) for w in words))

    def read_vp(self, addr, nwords=1):
        out = b""
        while nwords > 0:
            n = min(nwords, 0x7C)
            r = self.request(b"\x83" + struct.pack(">HB", addr, n))
            if r[3] != n or len(r) != 4 + 2 * n:
                raise ProtocolError("读变量应答异常 %s" % r.hex(" "))
            out += r[4:]
            addr += n
            nwords -= n
        return out

    def read_words(self, addr, nwords=1):
        d = self.read_vp(addr, nwords)
        return list(struct.unpack(">%dH" % nwords, d))

    # ---- 常用功能 ----
    def set_page(self, page):
        self.write_vp(0x0084, bytes([0x5A, 0x01]) + struct.pack(">H", page))

    def get_page(self):
        return self.read_words(0x0014)[0]

    def set_backlight(self, percent):
        self.write_vp(0x0082, bytes([percent, percent]))

    def get_backlight(self):
        return self.read_words(0x0082)[0] >> 8

    def set_text(self, addr, text, maxlen=None):
        data = text.encode("gbk")
        if maxlen and len(data) > maxlen:
            raise ValueError("文本太长: %d > %d 字节" % (len(data), maxlen))
        self.write_vp(addr, data + b"\xFF\xFF")

    def set_number(self, addr, value, dtype="int16"):
        fmt = {"int16": ">h", "uint16": ">H", "int32": ">i", "uint32": ">I"}[dtype]
        self.write_vp(addr, struct.pack(fmt, value))

    def version(self):
        return self.read_words(0x000F)[0]

    def selftest(self):
        w = self.read_words(0x0E10, 9)
        return dict(flags=w[0], jedec=(w[1] << 16) | w[2], lcd_id=(w[3] << 16) | w[4],
                    res_version=w[5], pages=w[6], res_err=w[7], uptime=w[8],
                    lcd_ok=bool(w[0] & 1), flash_ok=bool(w[0] & 2), res_ok=bool(w[0] & 4),
                    cfg_ok=bool(w[0] & 8))

    def set_config_flags(self, crc=None, no_ack=None):
        cur = self.read_words(0x0E03)[0]
        new = cur
        if crc is not None:
            new = (new | 1) if crc else (new & ~1)
        if no_ack is not None:
            new = (new | 2) if no_ack else (new & ~2)
        old_crc = self.crc
        try:
            self.write_words(0x0E03, [new])
        except ProtocolError:
            pass                        # 应答已按新模式发出, 下面用新模式确认
        if crc is not None:
            self.crc = crc
        self.read_words(0x0E03)         # 用新模式再读一次, 确认生效

    def save_config(self):
        self.write_vp(0x0E00, b"\x5A\xA5")

    def set_baud(self, baud):
        self.write_vp(0x0E01, struct.pack(">I", baud))
        time.sleep(0.05)
        self.t.set_baud(baud)
        time.sleep(0.05)

    def reset(self):
        self.write_vp(0x0004, b"\x55\xAA\x5A\xA5")

    # ---- 资源升级 ----
    def _up(self, sub, payload=b"", timeout=None):
        r = self.request(b"\x90" + bytes([sub]) + payload, timeout=timeout)
        if r[2] != 0:
            raise ProtocolError("升级命令 0x%02X 失败, 状态 %d" % (sub, r[2]))
        return r[3:]

    def res_info(self):
        r = self._up(6)
        return dict(res_version=(r[0] << 8) | r[1], res_size=struct.unpack(">I", r[2:6])[0],
                    fw_version=(r[6] << 8) | r[7], res_ok=bool(r[8]))

    def upgrade(self, image, progress=None, chunk=200):
        if image[:4] != b"LRES":
            raise ValueError("不是资源包 (缺少 LRES 标记)")
        total = struct.unpack("<I", image[8:12])[0]
        body_crc = struct.unpack("<I", image[12:16])[0]
        if total != len(image) or zlib.crc32(image[RES_BODY:]) & 0xFFFFFFFF != body_crc:
            raise ValueError("资源包自身校验失败")
        self._up(1, timeout=3)
        t0 = time.time()
        last = None
        offsets = list(range(RES_BODY, total, chunk))
        for k, off in enumerate(offsets):
            part = image[off:off + chunk]
            if off + len(part) == total:
                last = k
            if k != len(offsets) - 1 and part.count(0xFF) == len(part):
                continue                    # 全空白块不用写, 擦除后本来就是 0xFF
            self._up(2, struct.pack(">I", off) + part, timeout=3)
            if progress and k % 50 == 0:
                progress(off, total, time.time() - t0)
        self._up(2, struct.pack(">I", 0) + image[:RES_HDR_BYTES], timeout=3)    # 头最后写
        crc = struct.unpack(">I", self._up(3, struct.pack(">II", RES_BODY, total - RES_BODY), timeout=10)[:4])[0]
        if crc != body_crc:
            raise ProtocolError("写入后校验不一致: 屏上 %08X, 期望 %08X" % (crc, body_crc))
        self._up(4, timeout=10)
        return time.time() - t0


# ------------------------------------------------------------------ 命令行

def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--jlink", action="store_true", help="经 J-Link 注入 (开发测试)")
    ap.add_argument("--crc", action="store_true", help="通信使用 CRC16")
    ap.add_argument("cmd")
    ap.add_argument("args", nargs="*")
    ap.add_argument("--fast-baud", type=int, default=0, help="升级时临时切换到更高波特率")
    a = ap.parse_args()

    if a.jlink:
        t = JLinkTransport()
    elif a.port:
        t = SerialTransport(a.port, a.baud)
    else:
        sys.exit("需要 --port COMx 或 --jlink")
    s = Screen(t, crc=a.crc)
    num = lambda v: int(v, 0)
    try:
        c, g = a.cmd, a.args
        if c == "info":
            st = s.selftest()
            print("固件版本 %d.%02d  资源版本 %d  页数 %d  运行 %d 秒" % (
                s.version() >> 8, s.version() & 0xFF, st["res_version"], st["pages"], st["uptime"]))
            print("屏幕 ID %06X (%s)  Flash ID %06X (%s)  资源 %s  当前页 %d  背光 %d%%" % (
                st["lcd_id"], "正常" if st["lcd_ok"] else "异常", st["jedec"],
                "正常" if st["flash_ok"] else "异常", "正常" if st["res_ok"] else "无效(错误码 %d)" % st["res_err"],
                s.get_page(), s.get_backlight()))
        elif c == "page":
            s.set_page(num(g[0]))
        elif c == "rotate":
            s.write_words(0x0E04, [num(g[0]) // 90])
        elif c == "light":
            s.set_backlight(num(g[0]))
        elif c == "text":
            s.set_text(num(g[0]), g[1].replace("\\n", "\n"))
        elif c == "num":
            s.set_number(num(g[0]), num(g[1]), g[2] if len(g) > 2 else "int16")
        elif c == "read":
            print(" ".join("%04X" % w for w in s.read_words(num(g[0]), num(g[1]) if len(g) > 1 else 1)))
        elif c == "write":
            s.write_words(num(g[0]), [num(x) for x in g[1:]])
        elif c == "save":
            s.save_config()
        elif c == "reset":
            s.reset()
        elif c == "baud":
            s.set_baud(num(g[0]))
        elif c == "upgrade":
            image = open(g[0], "rb").read()
            if a.fast_baud:
                s.set_baud(a.fast_baud)

            def prog(off, total, t_s):
                print("\r  %5.1f%%  %d / %d KB  %.0f s" % (off * 100 / total, off >> 10, total >> 10, t_s),
                      end="", flush=True)
            try:
                dt = s.upgrade(image, prog)
            finally:
                if a.fast_baud:
                    s.set_baud(a.baud)
            print("\n升级完成, 用时 %.0f 秒" % dt)
        else:
            sys.exit("未知命令 %s" % c)
    finally:
        t.close()


if __name__ == "__main__":
    main()
