"""协议回归测试。

  python selftest.py --jlink            (J-Link 注入, 不需要串口)
  python selftest.py --port COM31       (真实串口)

前提: 板上已有有效资源 (demo\\demo.res.bin)。测试结束后恢复背光和第 0 页。
"""
import argparse
import sys

sys.path.insert(0, __import__("os").path.dirname(__import__("os").path.abspath(__file__)))
from dwscreen import JLinkTransport, ProtocolError, Screen, SerialTransport

results = []


def check(name, cond, info=""):
    results.append(cond)
    print("%s  %s %s" % ("通过" if cond else "失败", name, info))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--jlink", action="store_true")
    a = ap.parse_args()
    t = JLinkTransport() if a.jlink else SerialTransport(a.port, a.baud)
    s = Screen(t)
    try:
        st = s.selftest()
        check("屏幕自检", st["lcd_ok"], "ID %06X" % st["lcd_id"])
        check("Flash 自检", st["flash_ok"], "ID %06X" % st["jedec"])
        check("资源有效", st["res_ok"], "页数 %d" % st["pages"])
        check("版本", s.version() >> 8 == 1)

        s.write_words(0x1100, [0x1234, 0xABCD, 0x0001])
        check("写后读回", s.read_words(0x1100, 3) == [0x1234, 0xABCD, 0x0001])
        check("读 0x7C 个字", len(s.read_words(0x1100, 0x7C)) == 0x7C)

        for p in (1, 2, 0):
            s.set_page(p)
            check("切页 %d" % p, s.get_page() == p)
        s.set_page(1)
        s.set_text(0x1010, "测试文本 ABC 123")
        s.write_words(0x1000, [33])
        check("文本/数字写入", s.read_words(0x1000)[0] == 33)

        s.set_backlight(40)
        check("背光 40", s.get_backlight() == 40)
        s.set_backlight(100)

        try:
            s.request(b"\x83\x00\x0F")                  # 长度不足, 应被忽略而不是崩溃
            check("畸形帧被忽略", False)
        except ProtocolError:
            check("畸形帧被忽略", True)
        t.write(b"\x00\x5A\x5A\xA5\x00\x5A\xA5\x03\xFF\xFF\xFF")     # 垃圾 + 零长度帧
        check("垃圾后仍可通信", s.version() >> 8 == 1)

        s.set_config_flags(crc=True)
        check("CRC16 模式", s.version() >> 8 == 1)
        s.set_config_flags(crc=False)
        check("关闭 CRC16", s.version() >> 8 == 1)

        info = s.res_info()
        check("升级信息", info["res_ok"], str(info))
        s.set_page(0)
    finally:
        t.close()
    print("\n%d / %d 通过" % (sum(results), len(results)))
    sys.exit(0 if all(results) else 1)


if __name__ == "__main__":
    main()
