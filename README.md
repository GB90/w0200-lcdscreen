# LcdScreen: AT32F403A 串口屏 (兼容迪文 DGUS II 帧, 无触摸)

硬件: AT32F403ACCT7 + ST7789 320x240 (8080 并口) + 16 MB SPI Flash + USART3。

- `firmware/` 固件 (Keil ARMCC5, `build.bat` 编译, `flash.bat` 烧录, J-Link S/N 在脚本里)
- `tools/` `pack.py` 资源打包, `dwscreen.py` 上位机/命令行, `selftest.py` 回归测试
- `demo/` 演示工程生成脚本 (需要 SpiFlashDump 导出的素材和文泉驿字体)
- `docs/` 协议与资源格式

生成物 (`out/`、`font8x16.h`、`demo/img` 等) 不入库, 见 .gitignore。
