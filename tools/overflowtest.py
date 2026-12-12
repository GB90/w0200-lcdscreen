"""接收缓冲区溢出测试: 交替发送"会引起重绘的写"和"写不同地址的标记", 再读回标记看丢了哪些。
  python overflowtest.py COM14
"""
import struct
import sys
import time

from dwscreen import Screen, SerialTransport

N, BASE = 1500, 0x2000
t = SerialTransport(sys.argv[1], 115200)
s = Screen(t)
s.write_words(BASE, [0] * 100)
for off in range(0, N, 100):
    s.write_words(BASE + off, [0] * min(100, N - off))
s.set_page(1)
time.sleep(0.5)
frames = b"".join(s.frame(b"\x82\x10\x00" + struct.pack(">H", i % 101)) +
                  s.frame(b"\x82" + struct.pack(">HH", BASE + i, i + 1)) for i in range(N))
t.flush_input()
t.write(frames)
got, last = bytearray(), time.time()
while time.time() - last < 1.0:
    d = t.read()
    if d:
        got += d
        last = time.time()
words = []
for off in range(0, N, 0x7C):
    words += s.read_words(BASE + off, min(0x7C, N - off))
lost = sum(1 for i, w in enumerate(words) if w != i + 1)
print("发送 %d 字节, 应答 %d / %d, 丢失的标记写入 %d / %d" % (len(frames), got.count(b"\x5A\xA5\x03\x82OK"), 2 * N, lost, N))
print("固件记录的溢出字节数", s.read_words(0x0E19)[0])
s.set_page(0)
t.close()
