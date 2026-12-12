# 资源包格式 (res.bin)

存放在 SPI Flash `0x00C00000` 起，最大 `0x003FF000` (约 4 MB)；配置在 `0x00FFF000`。
由 `tools\pack.py` 从 JSON 工程生成，通过 `dwscreen.py upgrade` 下载。

## 布局

- 偏移 0 ~ 0x0FFF: 头 (52 字节有效，其余 0xFF)，升级时最后写。
- 偏移 0x1000 起: 数据 (图片、字体、各表)，CRC32 覆盖 0x1000 到 total。

头 (小端)：`magic "LRES"`, format u16 = 1, version u16, total u32, body_crc32 u32,
n_pages u16, n_ctrl u16, n_images u16, n_fonts u16, off_pages, off_ctrl, off_images, off_fonts (u32 ×4),
default_page u16, flags u16, reserved u32 ×2。

| 表 | 每项 | 内容 |
|---|---|---|
| 页面 | 8 B | bg u16 (图片序号, 0xFFFF 无), first_ctrl u16, n u16, flags u16 |
| 图片 | 12 B | off u32, w u16, h u16, fmt u8 (0 原始 RGB565, 1 行程编码), pad×3 |
| 控件 | 32 B | type u8, flags u8, vp u16, x y w h u16, p[10] u16 |
| 字体 | 8 B | off u32, nglyph u16, height u8, pad |

字体: 先是 u16 升序编码表 (ASCII 用 Unicode，汉字用 GBK 双字节)，之后每字一个 1 bpp 点阵，
宽高均为字号，每行按字节补齐。ASCII 取左半宽。

行程编码图片: 开头 u32 行偏移 ×h (相对图片起点)，每行若干标记：
`0x80|(n-1)` + 2 字节像素 = 重复 n 个；`n-1` (<0x80) + n 个像素 = 原样。

## JSON 工程

见 `demo\demo.json`。要点：

- `fonts`: `name`, `file` (ttf 路径), `size`。`gb2312: true` 加入 GB2312 一级汉字 (3755 个), `2` 加入两级汉字和全角符号, `"gbk"` 整个 GBK; 可写在工程上或单个字体上。
- `images`: 名称 → 文件路径，或路径列表 (动画帧 / 图标组)。
- `pages`: `bg` 为图片名，`controls` 为控件数组。控件公共字段 `type`, `vp`, `x`, `y`, `w`, `h`：
  - `text`: `font`, `color`, `bg` (`transparent` 还原页面背景), `align`, `maxlen`
  - `number`: 同上，加 `int_digits`, `decimals`, `dtype`, `zero_pad`
  - `icon`: `images`；`anim`: `images`, `interval` (ms), `autorun`
  - `bar`: `min`, `max`, `color`, `track`, `border`, `dir` (`up` 自下而上)
  - `rect`, `image`
  - `label`: `text` (静态文字, GBK 编码后不超过 128 字节), `font`, `color`, `bg`, `align`
  - `led`: `size` (直径), `color`, `off`, `border`
  - `switch`: `w`, `h` (默认 48x24), `color`, `off`, `knob`
  - `arc`: `size`, `thickness`, `min`, `max`, `color`, `track`, `start` (12 点为 0, 顺时针), `sweep`
  - `scroll`: `font`, `color`, `bg`, `maxlen`, `speed` (每步像素), `interval` (ms)

控件类型号: 1 文本, 2 数字, 3 图标, 4 进度条, 5 动画, 6 矩形, 7 图片, 8 静态文本, 9 指示灯, 10 开关,
11 圆弧, 12 滚动文字。8 号的 p5/p6 是字符串在资源区内的偏移 (低/高 16 位), p4 是字节数。
13 指针仪表, 14 实时曲线, 15 表格。

- `gauge`: `size` (直径, 不超过 128), `min`, `max`, `color` (指针), `face`, `tick`, `start`, `sweep`, `warn` (告警起始值), `warn_color`
- `chart`: `w`, `h`, `min`, `max`, `series` (1 或 2), `step` (每点像素), `color`, `color2`, `bg`, `grid`
- `table`: `w`, `h`, `font`, `rows` (含表头), `widths` (各列宽, 最多 4 列), `color`, `bg`, `header`, `maxlen`

每页最多 64 个控件。新类型需要固件与资源包一起更新。

## 扩展 (本版固件)

- 头部偏移 44: `off_sp`, 每个控件一个 u16 描述指针地址; 偏移 48: `off_u2g`, u32 个数 + {unicode, gbk} 按 unicode 排序。
  旧资源包这两处为 0, 仍可使用。
- 图片格式: 0 原始 RGB565, 1 行程编码, 2 带透明度 (每像素 RGB565 + alpha), 3 基线 JPEG 原文件。
  有透明像素的 PNG/GIF 自动用 2, `.jpg` 自动用 3。JPEG 做背景时局部刷新要整图解码, 页面上有动态控件时不要用。
- 控件类型: 16 绘图 (`graph`, `words`), 17 二维码 (`qr`, `size`, `ecc`, `maxlen`), 18 实心框 (`panel`, `color`, `border`, `thickness`)。
- 页面标志 bit0: 弹窗页 (`"popup": true`)。
- 控件属性 `sp`: 描述指针地址 (占 12 个字)。

## 字体授权

演示用文泉驿微米黑 (开源，随产品分发时按其许可证要求附带说明)。
Windows 自带字体不得随产品分发。
