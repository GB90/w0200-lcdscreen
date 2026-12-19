"""快速入门的主机端示例, 只依赖 pyserial。用法: python host_example.py COM14"""
import struct
import sys
import time

import serial

port = serial.Serial(sys.argv[1], 115200, timeout=0.5)


def send(payload):
    """payload = 命令 + 数据; 加上帧头和长度发出, 返回应答帧"""
    frame = b"\x5A\xA5" + bytes([len(payload)]) + payload
    port.reset_input_buffer()
    port.write(frame)
    head = port.read(3)
    reply = head + port.read(head[2]) if len(head) == 3 else head
    print("发", frame.hex(" ").upper() if sys.version_info >= (3, 8) else frame.hex())
    print("收", reply.hex(" ").upper())
    return reply


def write(vp, data):
    return send(b"\x82" + struct.pack(">H", vp) + data)


def words(*v):
    return struct.pack(">%dH" % len(v), *[x & 0xFFFF for x in v])


write(0x0084, words(0x5A01, 0))                          # 切到第 0 页
write(0x1000, words(253))                                # 温度 25.3
write(0x1001, words(72))                                 # 液位 72%
write(0x1002, words(2))                                  # 指示灯闪烁
write(0x1010, "运行正常".encode("gbk") + b"\xFF\xFF")     # 文本, FF FF 结束
send(b"\x83" + struct.pack(">HB", 0x1000, 3))            # 读回 3 个字
time.sleep(1)
write(0x1103, words(0x07E0))                             # 描述指针: 温度数字改成绿色
write(0x1020, "液位超过上限".encode("gbk") + b"\xFF\xFF")
write(0x0E05, words(1, 30))                              # 弹出第 1 页, 3 秒后自动关
