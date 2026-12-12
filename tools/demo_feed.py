"""给演示页持续写数据: python demo_feed.py COM14 [秒数, 默认 60]
在"仪表与曲线"页 (3) 和"设备列表"页 (4) 之间每 15 秒切换一次。"""
import math
import random
import sys
import time

from dwscreen import Screen, SerialTransport

t = SerialTransport(sys.argv[1], 115200)
s = Screen(t)
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 60
s.set_text(0x1201, "设备|状态|读数\n1号水泵|运行|3.2 A\n2号水泵|待机|0.0 A\n风机|运行|1.8 A\n阀门A|开启|100 %\n加热器|故障|--")
t0, i, page = time.time(), 0, None
while time.time() - t0 < secs:
    el = time.time() - t0
    want = 3 if int(el / 15) % 2 == 0 else 4
    if want != page:
        page = want
        s.set_page(page)
    pressure = int(55 + 40 * math.sin(el / 4))
    s.write_words(0x1120, [pressure])
    s.write_words(0x1121, [int(50 + 30 * math.sin(el / 2.5) + random.randint(-4, 4)),
                           int(35 + 20 * math.cos(el / 3.5) + random.randint(-3, 3))])
    if i % 10 == 0:
        s.write_words(0x1200, [i // 10 % 5 + 1])
    i += 1
    time.sleep(0.25)
print("写了 %d 组数据, 停在第 %d 页" % (i, page))
t.close()
