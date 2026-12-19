// 串口屏上位机 (纯 Win32): 下载资源和图片, 逐个演示控件
//
// 命令行自测 (不显示界面):  lcdtool.exe /test COM14 报告.txt [图片文件]
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <objidl.h>
#include <math.h>
#include <stdio.h>
#include <algorithm>
using std::min;
using std::max;
#include <gdiplus.h>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include "device.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

static const int IMG_BOOT = 0, IMG_CUSTOM = 1;      // 与 make_resources.py 一致
static const int PAGE_CUSTOM = 16, PAGE_POPUP = 23;

// ------------------------------------------------------------------ 演示页

struct Demo { const wchar_t *name, *desc; };
static const Demo demos[] = {
    { L"首页", L"开机画面。可用“下载图片为开机画面”换成自己的图。" },
    { L"文本", L"主机向变量写 GBK 字符串, 支持左、中、右对齐和底色。\r\n变量 0x1100 / 0x1120 / 0x1140 / 0x1160" },
    { L"数字", L"16/32 位整数, 可设小数位和前导零。\r\n变量 0x1200~0x1202, 32 位在 0x1204" },
    { L"图标", L"变量值决定显示第几个图标。\r\n变量 0x1300~0x1302" },
    { L"进度条", L"横向或自下而上, 可带边框。\r\n变量 0x1400~0x1402 (0~100)" },
    { L"动画", L"多帧图片循环播放; 变量非 0 播放, 写 0 停止。\r\n变量 0x1500 / 0x1501" },
    { L"矩形色块", L"变量值就是 RGB565 颜色。\r\n变量 0x1600~0x1605" },
    { L"图片", L"固定图片, 内容在资源包里, 不占变量。" },
    { L"静态文本", L"固定文字写在资源包里, 复位后仍然显示。" },
    { L"指示灯", L"0 灭, 1 亮, 2 闪烁。\r\n变量 0x1900~0x1902" },
    { L"开关状态", L"0 关, 非 0 开 (只显示状态, 本屏无触摸)。\r\n变量 0x1A00~0x1A03" },
    { L"圆弧进度", L"环形百分比, 中间可叠数字。\r\n变量 0x1B00 / 0x1B01" },
    { L"滚动文字", L"长文字横向滚动。\r\n变量 0x1C00 / 0x1C40" },
    { L"指针仪表", L"指针表盘, 超过告警值的刻度变红。\r\n变量 0x1D00 / 0x1D01" },
    { L"实时曲线", L"每写一次变量加一个点, 两条曲线。\r\n变量 0x1E00 / 0x1E01" },
    { L"表格", L"换行分行, 竖线分列, 第一行是表头。\r\n变量 0x1F00 = 高亮行, 0x1F01 起是内容" },
    { L"自定义图片", L"用“下载图片到自定义页”把电脑上的图片放到这一页。" },
    { L"绘图", L"迪文基本图形指令: 点、折线、框、填充、圆、椭圆、频谱线、异或。\r\n变量 0x2100, 0xFF00 结束" },
    { L"二维码", L"变量里的字符串生成二维码 (版本 1~10)。\r\n变量 0x2200" },
    { L"弹窗", L"把资源包里的弹窗页叠加显示, 到时间自动关。\r\n写 0x0E05 = 页号, 时间 (单位 0.1 秒)" },
    { L"动态属性", L"描述指针: 运行时改控件的位置和颜色, 移出屏幕即隐藏。\r\nSP 0x2400 / 0x2410 / 0x2420" },
    { L"透明图标/JPEG", L"PNG 透明通道叠在背景上; JPG 不解压直接存进屏里。\r\n变量 0x2500~0x2502" },
    { L"文字编码", L"变量区文字可用 GBK、UNICODE、UTF-8。\r\n写 0x0E06 = 0 / 1 / 2" },
};
static const int NDEMO = sizeof(demos) / sizeof(demos[0]);
static const int NPAGES = NDEMO + 1;                 // 最后还有一页弹窗

// 按页面写演示数据。动画、指示灯、滚动文字重复写会从头开始, 所以只在值变化时写。
class Feeder {
public:
    Feeder() : m_page(-1), m_t(0), m_enc(0) {}
    void start(int page) { m_page = page; m_t = 0; m_last.clear(); }
    bool step(Screen &s);

private:
    int m_page, m_t, m_enc;

    bool encodingDemo(Screen &s, WORD base, int t);
    bool graphDemo(Screen &s, WORD base, int t);
    std::map<WORD, WORD> m_last;

    bool put(Screen &s, WORD addr, int v)
    {
        auto it = m_last.find(addr);
        if (it != m_last.end() && it->second == WORD(v))
            return true;
        if (!s.writeWords(addr, std::vector<WORD>(1, WORD(v))))
            return false;
        m_last[addr] = WORD(v);
        return true;
    }
};

bool Feeder::step(Screen &s)
{
    const int t = m_t++, p = m_page;
    const WORD base = WORD(0x1000 + p * 0x100);
    auto wave = [t](double period, double phase, int lo, int hi) {
        return int(lo + (hi - lo) * (0.5 + 0.5 * sin(t / period + phase)));
    };
    bool ok = true;

    if (m_enc && p != 22) {                         // 离开编码演示页, 恢复 GBK
        if (!s.writeWords(0x0E06, std::vector<WORD>(1, 0)))
            return false;
        m_enc = 0;
    }

    switch (p) {
    case 1: {
        static const wchar_t *words[] = { L"系统运行正常", L"水箱水位偏低", L"正在远程升级", L"通讯已恢复" };
        if (t % 6 == 0) {
            wchar_t clock[32];
            SYSTEMTIME st;
            GetLocalTime(&st);
            swprintf_s(clock, L"时间 %02d:%02d:%02d", st.wHour, st.wMinute, st.wSecond);
            ok = s.writeText(base, words[(t / 6) % 4]) && s.writeText(base + 32, words[(t / 6 + 1) % 4]) &&
                 s.writeText(base + 64, clock) && s.writeText(base + 96, L"上位机下发 ABC 123");
        }
        break;
    }
    case 2: {
        unsigned u32 = 1000000u + t * 1234u;
        std::vector<WORD> w;
        w.push_back(WORD(u32 >> 16)); w.push_back(WORD(u32));
        ok = put(s, base, wave(6, 0, -500, 500)) && put(s, base + 1, wave(9, 1, 150, 380)) &&
             put(s, base + 2, t) && s.writeWords(base + 4, w);
        break;
    }
    case 3:
        for (int i = 0; i < 3 && ok; i++)
            ok = put(s, WORD(base + i), (t / 4 + i) % 3);
        break;
    case 4:
        ok = put(s, base, wave(5, 0, 0, 100)) && put(s, base + 1, (t * 3) % 101) && put(s, base + 2, wave(7, 2, 0, 100));
        break;
    case 5:
        ok = put(s, base, 1) && put(s, base + 1, (t / 12) % 2 == 0);
        break;
    case 6: {
        static const WORD col[] = { 0xF800, 0xFD20, 0xFFE0, 0x07E0, 0x04FF, 0x801F };
        if (t % 3 == 0)
            for (int i = 0; i < 6 && ok; i++)
                ok = put(s, WORD(base + i), col[(t / 3 + i) % 6]);
        break;
    }
    case 9:
        for (int i = 0; i < 3 && ok; i++)
            ok = put(s, WORD(base + i), (2 - i + t / 10) % 3);
        break;
    case 10:
        for (int i = 0; i < 4 && ok; i++)
            ok = put(s, WORD(base + i), ((t / 4) >> i) & 1);
        break;
    case 11:
        ok = put(s, base, wave(6, 0, 0, 100)) && put(s, base + 1, wave(9, 2, 10, 95));
        break;
    case 12:
        if (t == 0)
            ok = s.writeText(base, L"远程测控终端运行正常，当前无报警。下次维护时间：三月十五日") &&
                 s.writeText(base + 64, L"提示：长文字会自动从右向左滚动显示");
        break;
    case 13:
        ok = put(s, base, wave(7, 0, 5, 98)) && put(s, base + 1, wave(5, 1.5, 0, 90));
        break;
    case 14: {
        std::vector<WORD> w;
        w.push_back(WORD(wave(4, 0, 25, 85) + (t * 7) % 5));
        w.push_back(WORD(wave(6, 2, 10, 55) + (t * 3) % 4));
        ok = s.writeWords(base, w);
        break;
    }
    case 15:
        if (t == 0)
            ok = s.writeText(base + 1, L"设备|状态|读数\n1号水泵|运行|3.2 A\n2号水泵|待机|0.0 A\n风机|运行|1.8 A\n阀门A|开启|100 %\n加热器|故障|--");
        ok = ok && put(s, base, (t / 4) % 5 + 1);
        break;
    case 17:
        if (t % 4 == 0)
            ok = graphDemo(s, base, t / 4);
        break;
    case 18:
        if (t % 20 == 0) {
            SYSTEMTIME st;
            GetLocalTime(&st);
            wchar_t url[96];
            swprintf_s(url, L"https://example.com/d?id=1001&t=%02d%02d%02d", st.wHour, st.wMinute, st.wSecond);
            ok = s.writeText(base, url);
        }
        break;
    case 19:
        ok = put(s, base, t) && put(s, base + 1, (t * 4) % 101);
        if (ok && t % 24 == 6) {                    // 约 6 秒一次
            WORD pop = WORD(0x1000 + PAGE_POPUP * 0x100);
            wchar_t msg[48];
            swprintf_s(msg, L"第 %d 次报警", t / 24 + 1);
            std::vector<WORD> w;
            w.push_back(PAGE_POPUP); w.push_back(30);
            ok = s.writeText(pop, L"提示") && s.writeText(pop + 0x20, msg) && s.writeWords(0x0E05, w);
        }
        break;
    case 20: {
        static const WORD col[] = { 0xFFE0, 0x07E0, 0x07FF, 0xF81F, 0xF800 };
        std::vector<WORD> pos;
        pos.push_back(WORD(10 + (t * 8) % 120)); pos.push_back(50);
        pos.push_back(col[(t / 5) % 5]);
        if (t == 0)
            ok = s.writeText(base + 0x42, L"可移动的文本") && s.writeWords(base + 0x60, std::vector<WORD>(1, 0x04FF));
        ok = ok && s.writeWords(base + 0x40, std::vector<WORD>(1, WORD(t))) && s.writeWords(base + 0x01, pos);
        ok = ok && put(s, base + 0x13, col[(t / 4 + 2) % 5]);              // 文本变色
        ok = ok && put(s, base + 0x21, (t / 6) % 2 ? 2000 : 20 + (t / 12) % 4 * 40);    // 色块隐藏 / 换位置
        break;
    }
    case 21:
        for (int i = 0; i < 3 && ok; i++)
            ok = put(s, WORD(base + i), (t / 4 + i) % 3);
        break;
    case 22:
        if (t % 12 == 0)
            ok = encodingDemo(s, base, (t / 12) % 3);
        break;
    }
    return ok;
}

// 按指定编码写字符串 (0 GBK, 1 UNICODE 大端, 2 UTF-8)
static bool writeEncoded(Screen &s, WORD addr, const std::wstring &text, int enc)
{
    Bytes d;
    if (enc == 1) {
        for (size_t i = 0; i < text.size(); i++) {
            d.push_back(BYTE(text[i] >> 8));
            d.push_back(BYTE(text[i]));
        }
    } else {
        UINT cp = enc == 2 ? CP_UTF8 : 936;
        char buf[256];
        int n = WideCharToMultiByte(cp, 0, text.c_str(), (int)text.size(), buf, sizeof(buf), NULL, NULL);
        d.assign(buf, buf + n);
    }
    d.push_back(0xFF); d.push_back(0xFF);
    if (d.size() & 1)
        d.push_back(0xFF);
    return s.writeVP(addr, d);
}

bool Feeder::encodingDemo(Screen &s, WORD base, int enc)
{
    static const wchar_t *names[] = { L"当前编码 GBK", L"当前编码 UNICODE", L"当前编码 UTF-8" };
    if (!s.writeWords(0x0E06, std::vector<WORD>(1, WORD(enc))))
        return false;
    m_enc = enc;
    return writeEncoded(s, base, names[enc], enc) && writeEncoded(s, base + 0x20, L"温度 25℃ 湿度 60%", enc) &&
           writeEncoded(s, base + 0x60, L"二级汉字: 鑫淼焱 ★①", enc);
}

// 一帧迪文绘图指令 (110 字左右, 一次写完); 坐标是屏幕坐标
bool Feeder::graphDemo(Screen &s, WORD base, int k)
{
    std::vector<WORD> w;
    auto add = [&w](std::initializer_list<int> v) { for (int x : v) w.push_back(WORD(x)); };

    add({ 0x0004, 1, 14, 44, 76, 84, 0x001F });                 // 填充框
    add({ 0x0003, 1, 10, 40, 80, 88, 0xFFFF });                 // 框
    add({ 0x0005, 2, 115, 64, 22, 0xF800, 115, 64, 12 + k % 8, 0xFFE0 });   // 圆
    add({ 0x0011, 1, 190, 64, 40, 20, 0x07E0 });                // 椭圆
    add({ 0x0002, 16, 0x07FF });                                // 折线
    for (int i = 0; i <= 16; i++)
        add({ 12 + i * 13, int(125 + 24 * sin((i + k) * 0.7)) });
    add({ 0x0009, 10, 0xFD20 });                                // 频谱竖线
    for (int i = 0; i < 10; i++)
        add({ 20 + i * 14, 196, int(196 - 10 - 20 * fabs(sin(i * 0.9 + k * 0.6))) });
    add({ 0x000D, 1, 160 + (k % 5) * 10, 165, 200 + (k % 5) * 10, 195, 0xFFFF });   // 异或框
    add({ 0xFF00 });
    return s.writeWords(base, w);
}

// ------------------------------------------------------------------ 图片转换

// 读图片文件, 缩放到 w x h 的 RGB565; keep = 保持比例 (空白处填黑)
static bool encodeJpeg(Gdiplus::Bitmap &bmp, Bytes &out);
static bool loadPicture(const std::wstring &path, int w, int h, bool keep, std::vector<WORD> &out,
                        Bytes *jpeg = NULL)
{
    Gdiplus::Bitmap src(path.c_str());
    if (src.GetLastStatus() != Gdiplus::Ok || !src.GetWidth() || !src.GetHeight())
        return false;
    Gdiplus::Bitmap dst(w, h, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&dst);
        g.Clear(Gdiplus::Color(255, 0, 0, 0));
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        int dw = w, dh = h;
        if (keep) {
            double k = std::min(double(w) / src.GetWidth(), double(h) / src.GetHeight());
            dw = std::max(1, int(src.GetWidth() * k + 0.5));
            dh = std::max(1, int(src.GetHeight() * k + 0.5));
        }
        g.DrawImage(&src, (w - dw) / 2, (h - dh) / 2, dw, dh);
    }
    Gdiplus::BitmapData bd;
    Gdiplus::Rect rc(0, 0, w, h);
    if (dst.LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) != Gdiplus::Ok)
        return false;
    out.resize(size_t(w) * h);
    for (int y = 0; y < h; y++) {
        const DWORD *row = (const DWORD *)((const BYTE *)bd.Scan0 + y * bd.Stride);
        for (int x = 0; x < w; x++) {
            DWORD c = row[x];
            out[size_t(y) * w + x] = WORD(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F));
        }
    }
    dst.UnlockBits(&bd);
    if (jpeg && !encodeJpeg(dst, *jpeg))
        jpeg->clear();
    return true;
}

static bool isJpegName(const std::wstring &path)
{
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos)
        return false;
    const wchar_t *ext = path.c_str() + dot;
    return _wcsicmp(ext, L".jpg") == 0 || _wcsicmp(ext, L".jpeg") == 0;
}

// GDI+ 存成基线 JPEG (质量 90)
static bool encodeJpeg(Gdiplus::Bitmap &bmp, Bytes &out)
{
    static const CLSID jpegClsid = { 0x557cf401, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    IStream *st = NULL;
    if (CreateStreamOnHGlobal(NULL, TRUE, &st) != S_OK)
        return false;
    ULONG quality = 90;
    Gdiplus::EncoderParameters ep;
    ep.Count = 1;
    ep.Parameter[0].Guid = Gdiplus::EncoderQuality;
    ep.Parameter[0].Type = Gdiplus::EncoderParameterValueTypeLong;
    ep.Parameter[0].NumberOfValues = 1;
    ep.Parameter[0].Value = &quality;
    bool ok = bmp.Save(st, &jpegClsid, &ep) == Gdiplus::Ok;
    if (ok) {
        STATSTG info;
        LARGE_INTEGER zero = {0};
        ULONG got = 0;
        ok = st->Stat(&info, STATFLAG_NONAME) == S_OK && st->Seek(zero, STREAM_SEEK_SET, NULL) == S_OK;
        if (ok) {
            out.resize((size_t)info.cbSize.QuadPart);
            ok = st->Read(out.data(), (ULONG)out.size(), &got) == S_OK && got == out.size();
        }
    }
    st->Release();
    return ok;
}

static std::wstring exeDir()
{
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(NULL, p, MAX_PATH);
    std::wstring s = p;
    return s.substr(0, s.find_last_of(L'\\') + 1);
}

// 横屏和竖屏各一个演示包
static std::wstring demoPackagePath(bool portrait = false)
{
    return exeDir() + (portrait ? L"ctrl_p.res.bin" : L"ctrl.res.bin");
}

static bool packagePortrait(const Package &pk)
{
    int w, h;
    return pk.imageSize(0, w, h) && h > w;
}

// 屏当前方向是不是竖屏 (90 / 270 度)
static bool screenPortrait(Screen &s)
{
    std::vector<WORD> v;
    return s.readWords(0x0E04, 1, v) && (v[0] & 1);
}

static std::vector<std::wstring> listPorts()
{
    std::vector<std::wstring> out;
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &k) != ERROR_SUCCESS)
        return out;
    for (DWORD i = 0;; i++) {
        wchar_t name[256], val[64];
        DWORD nn = 256, nv = sizeof(val), type;
        if (RegEnumValueW(k, i, name, &nn, NULL, &type, (BYTE *)val, &nv) != ERROR_SUCCESS)
            break;
        if (type == REG_SZ)
            out.push_back(val);
    }
    RegCloseKey(k);
    return out;
}

// ------------------------------------------------------------------ 抓屏

static bool savePng(const std::wstring &path, int w, int h, const std::vector<WORD> &px)
{
    static const CLSID png = { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    Gdiplus::Bitmap bmp(w, h, PixelFormat32bppARGB);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            WORD c = px[size_t(y) * w + x];
            bmp.SetPixel(x, y, Gdiplus::Color(255, (c >> 8) & 0xF8, (c >> 3) & 0xFC, (c << 3) & 0xF8));
        }
    return bmp.Save(path.c_str(), &png) == Gdiplus::Ok;
}

// 命令行: lcdtool /shot COM14 目录 页号...   (按演示页送数据后把屏上画面存成 PNG)
static int runShot(const std::wstring &port, const std::wstring &dir, int count, wchar_t **pages)
{
    Screen s;
    if (!s.connect(port) || !s.setBaud(921600))
        return 2;
    s.writeWords(0x0E06, std::vector<WORD>(1, 0));
    bool portrait = screenPortrait(s);
    int w = portrait ? 240 : 320, h = portrait ? 320 : 240, rc = 0;
    Feeder fd;
    for (int i = 0; i < count; i++) {
        int p = _wtoi(pages[i]);
        std::vector<WORD> px;
        bool ok = s.setPage(p);
        fd.start(p);
        for (int k = 0; k < 9 && ok && p < NDEMO; k++) {
            ok = fd.step(s);
            Sleep(120);
        }
        Sleep(300);
        wchar_t name[32];
        swprintf_s(name, L"\\p%02d.png", p);
        if (!ok || !s.readScreen(w, h, px) || !savePng(dir + name, w, h, px))
            rc = 1;
    }
    s.setBaud(115200);
    return rc;
}

// ------------------------------------------------------------------ 固件升级

static bool readFile(const std::wstring &path, Bytes &out)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    DWORD size = GetFileSize(h, NULL), n = 0;
    bool ok = size && size <= 0x40000;
    if (ok) {
        out.resize(size);
        ok = ReadFile(h, out.data(), size, &n, NULL) && n == size;
    }
    CloseHandle(h);
    return ok;
}

// 命令行: lcdtool /fw COM14 screen.bin 报告.txt   (连不上应用时自动进恢复模式)
static int runFirmware(const std::wstring &port, const std::wstring &path, const std::wstring &report)
{
    FILE *f = NULL;
    if (_wfopen_s(&f, report.c_str(), L"w, ccs=UTF-8") || !f)
        return 2;
    Screen s;
    Bytes fw;
    bool ok = false;
    if (!readFile(path, fw)) {
        fwprintf(f, L"读不到 %s\n", path.c_str());
    } else {
        bool recover = !s.connect(port);
        fwprintf(f, L"%s\n", recover ? L"应用没有应答, 进入恢复模式 (请给屏上电)" : L"已连接, 通知应用进入升级");
        fflush(f);
        DWORD t0 = GetTickCount();
        ok = s.firmwareUpgrade(port, fw, recover, nullptr);
        if (ok)
            fwprintf(f, L"通过  固件发送 %u 字节, %u 秒\n", unsigned(fw.size()), unsigned((GetTickCount() - t0) / 1000));
        else
            fwprintf(f, L"失败  %s\n", s.error().c_str());
        DeviceInfo d;
        if (ok) {
            ok = s.connect(port) && s.info(d);
            fwprintf(f, L"%s  重启后固件 %d.%02d, 资源%s\n", ok ? L"通过" : L"失败", ok ? d.fwVersion >> 8 : 0,
                     ok ? d.fwVersion & 0xFF : 0, ok && (d.flags & 4) ? L"正常" : L"无效");
        }
    }
    fclose(f);
    return ok ? 0 : 1;
}

// ------------------------------------------------------------------ 命令行自测

static int runTest(const std::wstring &port, const std::wstring &report, const std::wstring &picture)
{
    FILE *f = NULL;
    if (_wfopen_s(&f, report.c_str(), L"w, ccs=UTF-8") || !f)
        return 2;
    int fails = 0;
    auto check = [&](const wchar_t *name, bool ok, const std::wstring &info) {
        fwprintf(f, L"%s  %s %s\n", ok ? L"通过" : L"失败", name, info.c_str());
        fflush(f);
        if (!ok)
            fails++;
        return ok;
    };
    Screen s;
    Package pk;
    Bytes img;
    std::wstring err;
    auto upload = [&](const wchar_t *what) {
        if (!pk.build(img, err))
            return check(what, false, err);
        DWORD t0 = GetTickCount();
        bool ok = s.upgrade(img, 921600, nullptr);
        wchar_t info[96];
        swprintf_s(info, L"%u KB, %u 秒", unsigned(img.size() >> 10), unsigned((GetTickCount() - t0) / 1000));
        return check(what, ok, ok ? info : s.error());
    };

    if (check(L"连接", s.connect(port), port) && check(L"载入资源包", pk.load(demoPackagePath()), demoPackagePath()) &&
        upload(L"下载演示资源包")) {
        DeviceInfo d;
        check(L"页数", s.info(d) && d.pages == NPAGES, std::to_wstring(d.pages));
        Feeder fd;
        for (int p = 0; p < NDEMO; p++) {
            bool ok = s.setPage(p);
            fd.start(p);
            for (int i = 0; i < 6 && ok; i++) {
                ok = fd.step(s);
                Sleep(150);
            }
            std::vector<WORD> cur;
            ok = ok && s.readWords(0x0014, 1, cur) && cur[0] == p;
            check(L"演示页", ok, std::to_wstring(p) + L" " + demos[p].name);
        }
        std::vector<WORD> px;
        if (!picture.empty()) {
            if (check(L"读取图片", loadPicture(picture, 320, 240, true, px), picture)) {
                pk.replace(IMG_CUSTOM, px);
                if (upload(L"下载图片到自定义页"))
                    check(L"显示自定义页", s.setPage(PAGE_CUSTOM), L"");
            }
        }
        {                                               // 新功能的读写检查
            std::vector<WORD> v, one(1, 0);
            std::vector<WORD> big(1, 0xBEEF);
            check(L"变量区上限 0xFFFF", s.writeWords(0xFFFF, big) && s.readWords(0xFFFF, 1, v) && v[0] == 0xBEEF, L"");
            s.setPage(20);
            std::vector<WORD> sp;
            check(L"描述指针内容", s.readWords(0x2400, 3, sp) && sp[0] == 0x2440 && sp[2] == 50,           // X 已被演示数据移动过
                  L"0x2400");
            s.setPage(19);
            std::vector<WORD> pop;
            pop.push_back(PAGE_POPUP); pop.push_back(5);
            check(L"弹窗打开", s.writeWords(0x0E05, pop), L"");
            Sleep(900);                                 // 等它自己关
            one[0] = 0xFFFF;
            check(L"弹窗关闭", s.writeWords(0x0E05, one) && s.readWords(0x0014, 1, v) && v[0] == 19, L"当前页不变");
            for (int e = 1; e <= 3; e++) {
                one[0] = WORD(e % 3);
                check(L"文字编码", s.writeWords(0x0E06, one) && s.readWords(0x0E06, 1, v) && v[0] == e % 3,
                      std::to_wstring(e % 3));
            }
            check(L"迪文背光读", s.readWords(0x0031, 1, v) && v[0] == 0x5A64, L"0x0031");
        }
        for (int r = 1; r <= 4; r++) {              // 90, 180, 270, 回到 0
            int rot = r & 3;
            std::wstring deg = std::to_wstring(rot * 90) + L" 度";
            std::vector<WORD> v;
            check(L"旋转", s.writeWords(0x0E04, std::vector<WORD>(1, WORD(rot))) && s.readWords(0x0E04, 1, v) && v[0] == rot, deg);
            if (!(pk.load(demoPackagePath((rot & 1) != 0)) && upload((deg + L" 下载对应演示包").c_str())))
                continue;
            bool ok = true;
            for (int p = 0; p < NDEMO && ok; p++) {
                ok = s.setPage(p);
                fd.start(p);
                for (int i = 0; i < 3 && ok; i++)
                    ok = fd.step(s);
            }
            check(L"逐页演示", ok, deg);
        }
        check(L"设备仍正常", s.info(d) && (d.flags & 4) && s.baud() == 115200, std::to_wstring(s.baud()));
    }
    fwprintf(f, L"失败 %d 项\n", fails);
    fclose(f);
    return fails ? 1 : 0;
}

// ------------------------------------------------------------------ 界面

enum {
    ID_PORT = 100, ID_REFRESH, ID_CONNECT, ID_INFO, ID_LIST, ID_DESC, ID_FEED, ID_TOUR, ID_DL_DEMO, ID_DL_FILE,
    ID_DL_CUSTOM, ID_DL_BOOT, ID_KEEP, ID_PROGRESS, ID_VP, ID_VAL, ID_WNUM, ID_WTEXT, ID_READ, ID_LIGHT,
    ID_RESET, ID_LOG, ID_PREVIEW, ID_ROTATE, ID_FIRMWARE
};
enum { WM_LOG = WM_APP + 1, WM_PROGRESS_, WM_STATE, WM_PAGE, WM_PREVIEW, WM_ROTATION };

static HWND g_wnd;
static HFONT g_font;
static int g_dpi = 96;
static Screen g_screen;                 // 只在工作线程里访问
static Package g_pkg;                   // 只在工作线程里访问
static std::mutex g_mtx;
static std::condition_variable g_cv;
static std::deque<std::function<void()> > g_jobs;
static std::atomic<bool> g_quit, g_busy, g_feed(true), g_tour, g_connected;
static std::atomic<int> g_demo(-1);
static Gdiplus::Image *g_preview;

static int S(int v) { return MulDiv(v, g_dpi, 96); }
static HWND item(int id) { return GetDlgItem(g_wnd, id); }

static void postLog(const std::wstring &s) { PostMessageW(g_wnd, WM_LOG, 0, (LPARAM)new std::wstring(s)); }

static void runJob(std::function<void()> fn)
{
    std::lock_guard<std::mutex> lk(g_mtx);
    g_jobs.push_back(fn);
    g_cv.notify_one();
}

// 需要已连接的任务
static void deviceJob(std::function<void()> fn)
{
    if (!g_connected) {
        postLog(L"请先连接串口");
        return;
    }
    runJob(fn);
}

static void worker()
{
    Feeder feeder;
    int fedPage = -1;
    DWORD tourAt = 0;

    while (!g_quit) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lk(g_mtx);
            g_cv.wait_for(lk, std::chrono::milliseconds(250), [] { return g_quit || !g_jobs.empty(); });
            if (!g_jobs.empty()) {
                job = g_jobs.front();
                g_jobs.pop_front();
            }
        }
        if (job) {
            job();
            continue;
        }
        if (!g_connected)
            continue;
        if (g_tour && GetTickCount() - tourAt >= 6000) {      // 自动轮播
            tourAt = GetTickCount();
            g_demo = (g_demo + 1) % NDEMO;
            fedPage = -1;
            PostMessageW(g_wnd, WM_PAGE, g_demo, 0);
        }
        int page = g_demo;
        if (page < 0)
            continue;
        if (page != fedPage) {
            if (!g_screen.setPage(page)) {
                postLog(L"切页失败: " + g_screen.error());
                g_demo = -1;
                continue;
            }
            fedPage = page;
            feeder.start(page);
        }
        if (g_feed && !feeder.step(g_screen)) {
            postLog(L"发送演示数据失败: " + g_screen.error());
            g_demo = -1;
            fedPage = -1;
        }
    }
    g_screen.close();
}

static std::wstring textOf(int id)
{
    HWND h = item(id);
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, 0);
    GetWindowTextW(h, &s[0], n + 1);
    s.resize(n);
    return s;
}

static std::wstring pickFile(const wchar_t *filter, const wchar_t *title)
{
    wchar_t path[MAX_PATH] = L"";
    OPENFILENAMEW of = { sizeof(of) };
    of.hwndOwner = g_wnd;
    of.lpstrFilter = filter;
    of.lpstrFile = path;
    of.nMaxFile = MAX_PATH;
    of.lpstrTitle = title;
    of.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&of) ? path : L"";
}

// 选固件文件并升级。已连接时让应用重启进 bootloader, 未连接时走恢复模式
static void pickFirmware()
{
    std::wstring path = pickFile(L"应用固件 screen.bin\0*.bin\0所有文件\0*.*\0\0", L"选择 screen.bin");
    if (path.empty())
        return;
    std::wstring port = textOf(ID_PORT);
    bool recover = !g_connected;
    if (port.empty()) {
        postLog(L"没有选择串口");
        return;
    }
    g_tour = false;
    g_demo = -1;
    runJob([path, port, recover] {
        Bytes fw;
        if (!readFile(path, fw) || !isFirmware(fw)) {
            postLog(L"不是这块屏的应用固件: " + path);
            return;
        }
        g_busy = true;
        PostMessageW(g_wnd, WM_STATE, 0, 0);
        postLog(recover ? L"恢复模式: 现在给屏重新上电 (30 秒内)" : L"开始固件升级 …");
        bool ok = g_screen.firmwareUpgrade(port, fw, recover, [](size_t done, size_t total) {
            PostMessageW(g_wnd, WM_PROGRESS_, WPARAM(done * 1000 / total), 0);
        });
        postLog(ok ? L"固件升级完成, 屏已重启" : L"固件升级失败: " + g_screen.error());
        if (recover)
            g_screen.close();
        g_busy = false;
        PostMessageW(g_wnd, WM_STATE, 0, 0);
    });
}

// 在工作线程里: 下载当前的包
static void uploadPackage(const Package &pk, const std::wstring &what)
{
    Bytes img;
    std::wstring err;
    if (!pk.build(img, err)) {
        postLog(err);
        return;
    }
    g_busy = true;
    PostMessageW(g_wnd, WM_STATE, 0, 0);
    wchar_t msg[160];
    swprintf_s(msg, L"开始下载%s, %u KB …", what.c_str(), unsigned(img.size() >> 10));
    postLog(msg);
    DWORD t0 = GetTickCount();
    bool ok = g_screen.upgrade(img, 921600, [](size_t done, size_t total) {
        PostMessageW(g_wnd, WM_PROGRESS_, WPARAM(done * 1000 / total), 0);
    });
    if (g_screen.fellBack())
        postLog(L"串口驱动不支持 921600, 已改用当前波特率下载 (会慢一些)");
    if (ok) {
        swprintf_s(msg, L"下载完成, 用时 %u 秒", unsigned((GetTickCount() - t0) / 1000));
        postLog(msg);
        PostMessageW(g_wnd, WM_PROGRESS_, 1000, 0);
    } else {
        postLog(L"下载失败: " + g_screen.error() + L"  (屏上会显示“未找到资源文件”, 重新下载即可)");
    }
    g_busy = false;
    PostMessageW(g_wnd, WM_STATE, 0, 0);
}

static void downloadPicture(int index)
{
    std::wstring path = pickFile(L"图片 (png jpg bmp gif)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif\0所有文件\0*.*\0\0", L"选择图片");
    if (path.empty())
        return;
    bool keep = Button_GetCheck(item(ID_KEEP)) == BST_CHECKED;
    PostMessageW(g_wnd, WM_PREVIEW, 0, (LPARAM)new std::wstring(path));
    g_tour = false;
    g_demo = -1;
    deviceJob([path, index, keep]() {
        bool portrait = screenPortrait(g_screen);
        if ((!g_pkg.loaded() || packagePortrait(g_pkg) != portrait) && !g_pkg.load(demoPackagePath(portrait))) {
            postLog(L"找不到演示资源包 " + demoPackagePath(portrait));
            return;
        }
        std::vector<WORD> px;
        Bytes jpg;
        int w, h;
        if (!g_pkg.imageSize(index, w, h) || !loadPicture(path, w, h, keep, px, isJpegName(path) ? &jpg : NULL)) {
            postLog(L"图片读取失败: " + path);
            return;
        }
        g_pkg.replace(index, px, jpg);
        uploadPackage(g_pkg, L"图片");
        if (!g_screen.setPage(index == IMG_BOOT ? 0 : PAGE_CUSTOM))
            postLog(g_screen.error());
        else
            PostMessageW(g_wnd, WM_PAGE, index == IMG_BOOT ? 0 : PAGE_CUSTOM, 0);
    });
}

static void doConnect()
{
    if (g_connected) {
        g_connected = false;
        g_demo = -1;
        g_tour = false;
        runJob([] { g_screen.close(); PostMessageW(g_wnd, WM_STATE, 0, 0); postLog(L"已断开"); });
        return;
    }
    std::wstring port = textOf(ID_PORT);
    if (port.empty()) {
        postLog(L"没有选择串口");
        return;
    }
    runJob([port] {
        if (!g_screen.connect(port)) {
            postLog(g_screen.error());
            return;
        }
        g_connected = true;
        g_screen.writeWords(0x0E06, std::vector<WORD>(1, 0));    // 上位机按 GBK 下发文字
        DeviceInfo d;
        wchar_t s[256];
        if (g_screen.info(d)) {
            swprintf_s(s, L"已连接 %s %d  固件 %d.%02d  屏 %06X  Flash %06X  资源%s, %d 页", port.c_str(), g_screen.baud(),
                       d.fwVersion >> 8, d.fwVersion & 0xFF, d.lcdId, d.jedec, (d.flags & 4) ? L"正常" : L"无效", d.pages);
            postLog(s);
            if (d.pages != NPAGES)
                postLog(L"屏上不是控件演示资源包, 看演示前请先点“下载演示资源包”");
        }
        std::vector<WORD> rot;
        if (g_screen.readWords(0x0E04, 1, rot))
            PostMessageW(g_wnd, WM_ROTATION, rot[0], 0);
        PostMessageW(g_wnd, WM_STATE, 0, 0);
    });
}

static void refreshPorts()
{
    HWND c = item(ID_PORT);
    std::wstring old = textOf(ID_PORT);
    ComboBox_ResetContent(c);
    std::vector<std::wstring> ports = listPorts();
    for (size_t i = 0; i < ports.size(); i++)
        ComboBox_AddString(c, ports[i].c_str());
    if (ComboBox_SelectString(c, -1, old.c_str()) == CB_ERR)
        ComboBox_SetCurSel(c, 0);
}

static HWND make(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id, DWORD ex = 0)
{
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, S(x), S(y), S(w), S(h), g_wnd,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

static void button(const wchar_t *text, int x, int y, int w, int id) { make(L"BUTTON", text, WS_TABSTOP, x, y, w, 28, id); }
static void group(const wchar_t *text, int x, int y, int w, int h) { make(L"BUTTON", text, BS_GROUPBOX | WS_CLIPSIBLINGS, x, y, w, h, 0); }

static void createControls()
{
    make(L"STATIC", L"串口", 0, 12, 17, 36, 20, 0);
    make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, 50, 13, 110, 200, ID_PORT);
    button(L"刷新", 168, 12, 60, ID_REFRESH);
    button(L"连接", 236, 12, 80, ID_CONNECT);
    button(L"设备信息", 324, 12, 90, ID_INFO);
    button(L"复位屏", 422, 12, 80, ID_RESET);
    make(L"STATIC", L"屏幕方向", 0, 520, 17, 60, 20, 0);
    make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 584, 13, 100, 160, ID_ROTATE);
    static const wchar_t *rots[] = { L"0°  横屏", L"90°  竖屏", L"180° 横屏", L"270° 竖屏" };
    for (int i = 0; i < 4; i++)
        ComboBox_AddString(item(ID_ROTATE), rots[i]);
    ComboBox_SetCurSel(item(ID_ROTATE), 0);

    group(L"控件演示 (点选即切到对应页)", 12, 48, 180, 380);
    make(L"LISTBOX", L"", LBS_NOTIFY | WS_BORDER | WS_VSCROLL | WS_TABSTOP, 22, 70, 160, 290, ID_LIST);
    for (int i = 0; i < NDEMO; i++) {
        wchar_t s[48];
        swprintf_s(s, L"%2d. %s", i, demos[i].name);
        ListBox_AddString(item(ID_LIST), s);
    }
    make(L"BUTTON", L"发送演示数据", BS_AUTOCHECKBOX | WS_TABSTOP, 22, 366, 160, 22, ID_FEED);
    Button_SetCheck(item(ID_FEED), BST_CHECKED);
    make(L"BUTTON", L"自动轮播 (每页 6 秒)", BS_AUTOCHECKBOX | WS_TABSTOP, 22, 394, 160, 22, ID_TOUR);

    group(L"说明", 202, 48, 520, 90);
    make(L"STATIC", L"连接串口, 下载演示资源包, 然后在左边选一项。", 0, 214, 70, 496, 60, ID_DESC);

    // 先建的控件在上层, 预览框要在分组框之前建
    make(L"STATIC", L"", SS_OWNERDRAW | WS_CLIPSIBLINGS, 548, 204, 160, 120, ID_PREVIEW);
    group(L"下载", 202, 146, 520, 196);
    button(L"下载演示资源包", 214, 170, 150, ID_DL_DEMO);
    button(L"下载资源包文件…", 374, 170, 150, ID_DL_FILE);
    button(L"固件升级…", 534, 170, 110, ID_FIRMWARE);
    button(L"下载图片到自定义页…", 214, 208, 180, ID_DL_CUSTOM);
    button(L"下载图片为开机画面…", 214, 244, 180, ID_DL_BOOT);
    make(L"BUTTON", L"图片保持比例", BS_AUTOCHECKBOX | WS_TABSTOP, 214, 282, 140, 22, ID_KEEP);
    Button_SetCheck(item(ID_KEEP), BST_CHECKED);
    make(PROGRESS_CLASSW, L"", 0, 214, 314, 310, 16, ID_PROGRESS);
    SendMessageW(item(ID_PROGRESS), PBM_SETRANGE32, 0, 1000);

    group(L"手动读写", 202, 350, 520, 78);
    make(L"STATIC", L"变量", 0, 214, 378, 30, 20, 0);
    make(L"EDIT", L"0x1100", ES_AUTOHSCROLL | WS_TABSTOP, 246, 375, 66, 23, ID_VP, WS_EX_CLIENTEDGE);
    make(L"EDIT", L"你好", ES_AUTOHSCROLL | WS_TABSTOP, 320, 375, 140, 23, ID_VAL, WS_EX_CLIENTEDGE);
    button(L"写数值", 468, 373, 62, ID_WNUM);
    button(L"写文本", 534, 373, 62, ID_WTEXT);
    button(L"读", 600, 373, 40, ID_READ);
    make(L"STATIC", L"背光", 0, 214, 404, 30, 18, 0);
    make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 246, 401, 394, 22, ID_LIGHT);
    SendMessageW(item(ID_LIGHT), TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(item(ID_LIGHT), TBM_SETPOS, TRUE, 100);

    make(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, 12, 438, 710, 110, ID_LOG, WS_EX_CLIENTEDGE);
}

static void onCommand(int id, int code)
{
    switch (id) {
    case ID_REFRESH: refreshPorts(); break;
    case ID_CONNECT: doConnect(); break;
    case ID_ROTATE:
        if (code == CBN_SELCHANGE) {
            int rot = ComboBox_GetCurSel(item(ID_ROTATE));
            deviceJob([rot] {
                if (!g_screen.writeWords(0x0E04, std::vector<WORD>(1, WORD(rot))) || !g_screen.saveConfig()) {
                    postLog(g_screen.error());
                    return;
                }
                wchar_t s[128];
                swprintf_s(s, L"屏幕方向 %d 度, 已保存。横竖屏切换后请点“下载演示资源包”换对应的排版", rot * 90);
                postLog(s);
            });
        }
        break;
    case ID_INFO:
        deviceJob([] {
            DeviceInfo d;
            std::vector<WORD> pg, ov;
            wchar_t s[200];
            if (g_screen.info(d) && g_screen.readWords(0x0014, 1, pg) && g_screen.readWords(0x0E19, 1, ov)) {
                swprintf_s(s, L"固件 %d.%02d  资源版本 %d  %d 页  当前页 %d  运行 %d 秒  接收溢出 %d 字节",
                           d.fwVersion >> 8, d.fwVersion & 0xFF, d.resVersion, d.pages, pg[0], d.uptime, ov[0]);
                postLog(s);
            } else {
                postLog(g_screen.error());
            }
        });
        break;
    case ID_RESET:
        g_tour = false;
        g_demo = -1;
        deviceJob([] { postLog(g_screen.reset() ? L"已发送复位" : g_screen.error()); });
        break;
    case ID_LIST:
        if (code == LBN_SELCHANGE) {
            int i = ListBox_GetCurSel(item(ID_LIST));
            if (i >= 0) {
                SetWindowTextW(item(ID_DESC), demos[i].desc);
                if (g_connected)
                    g_demo = i;
                else
                    postLog(L"请先连接串口");
            }
        }
        break;
    case ID_FEED: g_feed = Button_GetCheck(item(ID_FEED)) == BST_CHECKED; break;
    case ID_TOUR: g_tour = Button_GetCheck(item(ID_TOUR)) == BST_CHECKED; break;
    case ID_DL_DEMO:
        g_tour = false;
        g_demo = -1;
        deviceJob([] {
            bool portrait = screenPortrait(g_screen);
            if (!g_pkg.load(demoPackagePath(portrait)))
                postLog(L"找不到演示资源包 " + demoPackagePath(portrait));
            else
                uploadPackage(g_pkg, portrait ? L"竖屏演示资源包" : L"演示资源包");
        });
        break;
    case ID_DL_FILE: {
        std::wstring path = pickFile(L"资源包 (*.bin)\0*.bin\0所有文件\0*.*\0\0", L"选择 pack.py 生成的资源包");
        if (path.empty())
            break;
        g_tour = false;
        g_demo = -1;
        deviceJob([path] {
            Package pk;
            if (!pk.load(path))
                postLog(L"不是有效的资源包: " + path);
            else
                uploadPackage(pk, L"资源包");
        });
        break;
    }
    case ID_FIRMWARE: pickFirmware(); break;
    case ID_DL_CUSTOM: downloadPicture(IMG_CUSTOM); break;
    case ID_DL_BOOT: downloadPicture(IMG_BOOT); break;
    case ID_WNUM:
    case ID_WTEXT:
    case ID_READ: {
        std::wstring a = textOf(ID_VP), v = textOf(ID_VAL);
        WORD addr = WORD(wcstoul(a.c_str(), NULL, 0));
        g_demo = -1;            // 手动操作时停掉演示数据
        g_tour = false;
        Button_SetCheck(item(ID_TOUR), BST_UNCHECKED);
        if (id == ID_WNUM)
            deviceJob([addr, v] {
                long n = wcstol(v.c_str(), NULL, 0);
                postLog(g_screen.writeWords(addr, std::vector<WORD>(1, WORD(n))) ? L"已写数值" : g_screen.error());
            });
        else if (id == ID_WTEXT)
            deviceJob([addr, v] { postLog(g_screen.writeText(addr, v) ? L"已写文本" : g_screen.error()); });
        else
            deviceJob([addr] {
                std::vector<WORD> w;
                if (!g_screen.readWords(addr, 4, w)) {
                    postLog(g_screen.error());
                    return;
                }
                wchar_t s[80];
                swprintf_s(s, L"0x%04X: %04X %04X %04X %04X", addr, w[0], w[1], w[2], w[3]);
                postLog(s);
            });
        break;
    }
    }
}

static void appendLog(const std::wstring &s)
{
    HWND e = item(ID_LOG);
    if (GetWindowTextLengthW(e) > 20000)
        SetWindowTextW(e, L"");
    int n = GetWindowTextLengthW(e);
    Edit_SetSel(e, n, n);
    Edit_ReplaceSel(e, (s + L"\r\n").c_str());
}

static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_CREATE:
        g_wnd = h;
        createControls();
        refreshPorts();
        return 0;
    case WM_COMMAND:
        onCommand(LOWORD(w), HIWORD(w));
        return 0;
    case WM_HSCROLL:
        if ((HWND)l == item(ID_LIGHT) && LOWORD(w) == SB_ENDSCROLL && g_connected) {
            int v = (int)SendMessageW(item(ID_LIGHT), TBM_GETPOS, 0, 0);
            deviceJob([v] { if (!g_screen.setBacklight(v)) postLog(g_screen.error()); });
        }
        return 0;
    case WM_LOG: {
        std::wstring *s = (std::wstring *)l;
        appendLog(*s);
        delete s;
        return 0;
    }
    case WM_PROGRESS_:
        SendMessageW(item(ID_PROGRESS), PBM_SETPOS, w, 0);
        return 0;
    case WM_STATE: {
        SetWindowTextW(item(ID_CONNECT), g_connected ? L"断开" : L"连接");
        static const int ids[] = { ID_CONNECT, ID_DL_DEMO, ID_DL_FILE, ID_DL_CUSTOM, ID_DL_BOOT, ID_LIST, ID_WNUM,
                                   ID_WTEXT, ID_READ, ID_RESET, ID_INFO, ID_TOUR, ID_ROTATE, ID_FIRMWARE };
        for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++)
            EnableWindow(item(ids[i]), !g_busy);
        return 0;
    }
    case WM_ROTATION:
        ComboBox_SetCurSel(item(ID_ROTATE), (int)w);
        return 0;
    case WM_PAGE:
        ListBox_SetCurSel(item(ID_LIST), (int)w);
        SetWindowTextW(item(ID_DESC), demos[w].desc);
        return 0;
    case WM_PREVIEW: {
        std::wstring *p = (std::wstring *)l;
        delete g_preview;
        g_preview = Gdiplus::Image::FromFile(p->c_str());
        delete p;
        InvalidateRect(item(ID_PREVIEW), NULL, TRUE);
        return 0;
    }
    case WM_DRAWITEM: {
        const DRAWITEMSTRUCT *di = (const DRAWITEMSTRUCT *)l;
        if (di->CtlID != ID_PREVIEW)
            break;
        RECT r = di->rcItem;
        FillRect(di->hDC, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        if (g_preview && g_preview->GetLastStatus() == Gdiplus::Ok) {
            Gdiplus::Graphics g(di->hDC);
            double k = std::min(double(r.right - r.left) / g_preview->GetWidth(),
                                double(r.bottom - r.top) / g_preview->GetHeight());
            int dw = int(g_preview->GetWidth() * k), dh = int(g_preview->GetHeight() * k);
            g.DrawImage(g_preview, int((r.right - dw) / 2), int((r.bottom - dh) / 2), dw, dh);
        } else {
            SetTextColor(di->hDC, RGB(150, 150, 150));
            SetBkMode(di->hDC, TRANSPARENT);
            SelectObject(di->hDC, g_font);
            DrawTextW(di->hDC, L"图片预览", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        return TRUE;
    }
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)w, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_BTNFACE);
    case WM_CLOSE:
        if (g_busy && MessageBoxW(h, L"正在下载, 现在退出屏上的资源会不完整。确定退出吗?", L"提示", MB_YESNO) != IDYES)
            return 0;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
    Gdiplus::GdiplusStartupInput gi;
    ULONG_PTR token;
    Gdiplus::GdiplusStartup(&token, &gi, NULL);

    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc >= 5 && wcscmp(argv[1], L"/shot") == 0) {
        int rc = runShot(argv[2], argv[3], argc - 4, argv + 4);
        Gdiplus::GdiplusShutdown(token);
        return rc;
    }
    if (argc >= 5 && wcscmp(argv[1], L"/fw") == 0) {
        int rc = runFirmware(argv[2], argv[3], argv[4]);
        Gdiplus::GdiplusShutdown(token);
        return rc;
    }
    if (argc >= 4 && wcscmp(argv[1], L"/test") == 0) {
        int rc = runTest(argv[2], argv[3], argc > 4 ? argv[4] : L"");
        Gdiplus::GdiplusShutdown(token);
        return rc;
    }

    SetProcessDPIAware();
    HDC dc = GetDC(NULL);
    g_dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(NULL, dc);
    INITCOMMONCONTROLSEX ic = { sizeof(ic), ICC_BAR_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&ic);
    g_font = CreateFontW(-S(12), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");

    WNDCLASSW wc = {0};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"LcdTool";
    RegisterClassW(&wc);
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT r = { 0, 0, S(734), S(560) };
    AdjustWindowRect(&r, style, FALSE);
    HWND h = CreateWindowExW(0, wc.lpszClassName, L"串口屏上位机 — 资源下载与控件演示", style, CW_USEDEFAULT, CW_USEDEFAULT,
                             r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    std::thread th(worker);
    ShowWindow(h, show);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(h, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    g_quit = true;
    g_cv.notify_one();
    th.join();
    delete g_preview;
    Gdiplus::GdiplusShutdown(token);
    return 0;
}
