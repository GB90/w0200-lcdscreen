# 串口屏上位机 (Win32)

`bin\lcdtool.exe` + `bin\ctrl.res.bin` + `bin\ctrl_p.res.bin` 放在一起即可运行, 不需要 Python 和运行库。

## 使用

1. 串口接屏的 USART3 (TX→PB11, RX←PB10, GND), 选端口点"连接" (自动尝试 115200 / 921600 / 460800 / 9600)。
2. 点"下载演示资源包" (约 512 KB, 16 秒)。屏上原有资源会被替换。
3. 左边列表点一项, 屏切到该控件的演示页, 并持续发送数据; 或勾选"自动轮播"。
4. "下载图片到自定义页 / 为开机画面": 选 png / jpg / bmp / gif, 缩放到 320x240 后随资源包一起下载。
   同一次运行里两张图都保留; 重新点"下载演示资源包"或重启软件后恢复默认图。
5. "下载资源包文件…" 下载 `tools\pack.py` 生成的任意资源包。

右上角"屏幕方向"选 0 / 90 / 180 / 270 度, 立即生效并保存在屏里。0 和 180 度用横屏演示包,
90 和 270 度用竖屏演示包: 横竖切换后点一次"下载演示资源包"。

## 固件升级

点"固件升级…"选 `firmware\out\screen.bin`。已连接时直接升级; 屏没有应答时先点按钮选文件, 再给屏上电。
传输中断不会变砖, 屏停在 bootloader, 重新发一次即可。

命令行: `bin\lcdtool.exe /fw COM14 screen.bin 报告.txt`, 抓屏: `bin\lcdtool.exe /shot COM14 目录 页号...`

手动读写会停掉演示数据。下载中途断开, 屏上显示 NO RESOURCE, 重新下载即可。
假定屏的 CRC16 和"关闭应答"两个选项都没开启。

## 编译

```
python make_resources.py     # 生成 res\ctrl.res.bin (改了演示页才需要)
build.bat                    # Visual C++ 2015, 生成 bin\
```

命令行自测: `bin\lcdtool.exe /test COM14 报告.txt [图片]` (会下载演示包并改屏幕方向, 结束时回到横屏)

## 源码

`main.cpp` 界面和演示数据, `device.cpp` 串口协议、Ymodem 与换图, `make_resources.py` 演示页定义。
变量地址约定: 第 n 页从 0x1000 + n*0x100 开始, 两边要一致。
