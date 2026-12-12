"""真实串口的扩展测试: 波特率、配置保存/复位、0x80/0x81、关闭应答、CRC 错误、连续发送压力。

  python serialtest.py COM14

结束时把配置恢复为 115200 / CRC 关 / 应答开 / 背光 100 并保存。
"""
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dwscreen import ProtocolError, Screen, SerialTransport, crc16

results = []


def check(name, cond, info=""):
    results.append(bool(cond))
    print("%s  %s %s" % ("通过" if cond else "失败", name, info), flush=True)


def raw(t, data, wait=0.3):
    """发原始字节, 返回 wait 秒内收到的全部内容"""
    t.flush_input()
    t.write(data)
    end, out = time.time() + wait, b""
    while time.time() < end:
        out += t.read()
    return out


def burst(t, s, n):
    """不等应答连续写 n 帧, 返回 (收到的应答数, 最后的值, 耗时)"""
    frames = b"".join(s.frame(b"\x82\x10\x00" + struct.pack(">H", i % 101)) for i in range(n))
    t.flush_input()
    t0 = time.time()
    t.write(frames)
    got, last = bytearray(), time.time()
    while time.time() - last < 1.0:
        d = t.read()
        if d:
            got += d
            last = time.time()
    dt = last - t0
    return got.count(b"\x5A\xA5\x03\x82OK"), s.read_words(0x1000)[0], dt


def main():
    port = sys.argv[1]
    t = SerialTransport(port, 115200)
    s = Screen(t)
    try:
        check("连接 115200", s.version() == 0x0100)

        for baud in (9600, 460800, 921600):
            try:
                s.set_baud(baud)
                ok = s.version() == 0x0100 and len(s.read_words(0x1100, 0x7C)) == 0x7C
            except ProtocolError as e:
                ok = False
                print("     ", e)
            check("波特率 %d" % baud, ok)
            s.set_baud(115200)
        check("切回 115200", s.version() == 0x0100)

        # 0x80 / 0x81 (DGUS I 寄存器)
        s.request(b"\x80\x01\x1E")
        r = s.request(b"\x81\x01\x01")
        check("0x80/0x81 背光 30", r[3] == 30, r.hex(" "))
        s.request(b"\x80\x03\x00\x01")
        time.sleep(0.2)
        r = s.request(b"\x81\x03\x02")
        check("0x80/0x81 页面 1", r[3:5] == b"\x00\x01", r.hex(" "))

        # 保存配置后复位
        s.set_backlight(60)
        s.set_baud(460800)
        s.save_config()
        time.sleep(0.2)
        s.reset()
        time.sleep(2.0)
        t.flush_input()
        try:
            ok = s.get_backlight() == 60 and s.read_words(0x0E18)[0] < 10
        except ProtocolError:
            ok = False
        check("复位后保持波特率 460800 和背光 60", ok)
        check("自检: 配置有效", s.selftest()["cfg_ok"])
        s.set_baud(115200)
        s.set_backlight(100)
        s.save_config()

        # 关闭写应答
        raw(t, s.frame(b"\x82\x0E\x03\x00\x02"))          # 开启后本身就不应答
        d = raw(t, s.frame(b"\x82\x11\x00\x55\x66"))
        check("关闭应答后写命令无回复", d == b"", d.hex(" "))
        check("关闭应答后数据已写入", s.read_words(0x1100)[0] == 0x5566)
        t.write(s.frame(b"\x82\x0E\x03\x00\x00"))
        time.sleep(0.2)

        # CRC 模式下错误的 CRC 应被丢弃
        s.set_config_flags(crc=True)
        p = b"\x82\x11\x00\x99\x99"
        bad = b"\x5A\xA5" + bytes([len(p) + 2]) + p + struct.pack("<H", crc16(p) ^ 0x1234)
        d = raw(t, bad)
        check("错误 CRC 被丢弃", d == b"" and s.read_words(0x1100)[0] == 0x5566, d.hex(" "))
        s.set_config_flags(crc=False)

        # 超出变量区
        s.write_words(0x5000, [0x1234])
        check("超范围地址 0x5000 (现状: 应答 OK 但读回 0)", s.read_words(0x5000)[0] == 0)

        # 连续发送
        for page, n in ((1, 200), (1, 3000), (0, 3000)):
            s.set_page(page)
            time.sleep(0.5)
            before = s.read_words(0x0E19)[0]
            acks, val, dt = burst(t, s, n)
            lost = s.read_words(0x0E19)[0] - before
            check("第 %d 页连续写 %d 帧: 全部应答, 或丢失有计数" % (page, n),
                  (acks == n and val == (n - 1) % 101) or lost > 0,
                  "应答 %d/%d, %.1f 秒, 溢出字节 %d" % (acks, n, dt, lost))
    finally:
        try:                                    # 恢复默认配置
            s.crc = False
            raw(t, s.frame(b"\x82\x0E\x03\x00\x00"))      # 先保证应答打开
            s.set_backlight(100)
            s.write_words(0x0E03, [0])
            s.save_config()
            s.set_page(0)
        except ProtocolError as e:
            print("恢复默认配置失败:", e)
        t.close()
    print("\n%d / %d 通过" % (sum(results), len(results)))


if __name__ == "__main__":
    main()
