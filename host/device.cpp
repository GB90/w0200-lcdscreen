#include "device.h"
#include <stdio.h>
#include <string.h>

static const DWORD RES_MAX = 0x3FF000, RES_BODY = 0x1000;

DWORD crc32(const BYTE *p, size_t n)
{
    static DWORD tab[256];
    if (!tab[1]) {
        for (DWORD i = 0; i < 256; i++) {
            DWORD c = i;
            for (int k = 0; k < 8; k++)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            tab[i] = c;
        }
    }
    DWORD c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++)
        c = tab[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

std::string toGbk(const std::wstring &s)
{
    if (s.empty())
        return std::string();
    int n = WideCharToMultiByte(936, 0, s.c_str(), (int)s.size(), NULL, 0, NULL, NULL);
    std::string out(n, 0);
    WideCharToMultiByte(936, 0, s.c_str(), (int)s.size(), &out[0], n, NULL, NULL);
    return out;
}

static void be16(Bytes &b, unsigned v) { b.push_back(BYTE(v >> 8)); b.push_back(BYTE(v)); }
static void be32(Bytes &b, unsigned v) { be16(b, v >> 16); be16(b, v & 0xFFFF); }
static DWORD le32(const BYTE *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((DWORD)p[3] << 24); }
static void putLe32(BYTE *p, DWORD v) { p[0] = BYTE(v); p[1] = BYTE(v >> 8); p[2] = BYTE(v >> 16); p[3] = BYTE(v >> 24); }

// ------------------------------------------------------------------ 串口

bool Screen::open(const std::wstring &port, int baud)
{
    close();
    std::wstring path = L"\\\\.\\" + port;
    m_h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (m_h == INVALID_HANDLE_VALUE) {
        m_err = L"打不开 " + port + L" (可能被别的程序占用)";
        return false;
    }
    SetupComm(m_h, 8192, 8192);
    COMMTIMEOUTS to = {0};
    to.ReadIntervalTimeout = MAXDWORD;              // 有数据立刻返回, 没有最多等 5 ms
    to.ReadTotalTimeoutMultiplier = MAXDWORD;
    to.ReadTotalTimeoutConstant = 5;
    to.WriteTotalTimeoutConstant = 2000;
    SetCommTimeouts(m_h, &to);
    return setPortBaud(baud);
}

bool Screen::setPortBaud(int baud)
{
    DCB dcb = {0};
    dcb.DCBlength = sizeof(dcb);
    if (!GetCommState(m_h, &dcb))
        return false;
    dcb.BaudRate = baud;
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_DISABLE;
    dcb.fRtsControl = RTS_CONTROL_DISABLE;
    dcb.fOutX = dcb.fInX = FALSE;
    dcb.fAbortOnError = FALSE;
    if (!SetCommState(m_h, &dcb)) {
        m_err = L"串口不支持这个波特率";
        return false;
    }
    m_baud = baud;
    return true;
}

void Screen::close()
{
    if (m_h != INVALID_HANDLE_VALUE)
        CloseHandle(m_h);
    m_h = INVALID_HANDLE_VALUE;
}

bool Screen::connect(const std::wstring &port)
{
    static const int bauds[] = { 115200, 921600, 460800, 9600 };
    if (!open(port, bauds[0]))
        return false;
    for (int i = 0; i < 4; i++) {
        setPortBaud(bauds[i]);
        Bytes p, r;
        p.push_back(0x83); be16(p, 0x000F); p.push_back(1);
        if (request(p, r, 300, 1))
            return true;
    }
    close();
    m_err = L"没有应答: 检查接线 (TX→PB11, RX←PB10, GND) 和固件";
    return false;
}

// ------------------------------------------------------------------ 帧

bool Screen::request(const Bytes &payload, Bytes &reply, DWORD timeoutMs, int retries)
{
    if (!isOpen()) {
        m_err = L"串口没有打开";
        return false;
    }
    Bytes f;
    f.push_back(0x5A); f.push_back(0xA5); f.push_back(BYTE(payload.size()));
    f.insert(f.end(), payload.begin(), payload.end());

    for (int attempt = 0; attempt <= retries; attempt++) {
        PurgeComm(m_h, PURGE_RXCLEAR);
        m_rx.clear();
        DWORD n = 0;
        if (!WriteFile(m_h, f.data(), (DWORD)f.size(), &n, NULL) || n != f.size()) {
            m_err = L"串口发送失败";
            return false;
        }
        DWORD end = GetTickCount() + timeoutMs;
        while ((int)(GetTickCount() - end) < 0) {
            BYTE buf[256];
            if (!ReadFile(m_h, buf, sizeof(buf), &n, NULL)) {
                m_err = L"串口读取失败";
                return false;
            }
            m_rx.insert(m_rx.end(), buf, buf + n);
            while (m_rx.size() >= 3) {
                if (m_rx[0] != 0x5A || m_rx[1] != 0xA5) {
                    m_rx.erase(m_rx.begin());
                    continue;
                }
                size_t len = m_rx[2];
                if (m_rx.size() < 3 + len)
                    break;
                reply.assign(m_rx.begin() + 3, m_rx.begin() + 3 + len);
                m_rx.erase(m_rx.begin(), m_rx.begin() + 3 + len);
                if (!reply.empty() && reply[0] == payload[0])
                    return true;
            }
        }
    }
    m_err = L"屏没有应答";
    return false;
}

bool Screen::writeVP(WORD addr, const Bytes &data)
{
    Bytes p, r;
    p.push_back(0x82); be16(p, addr);
    p.insert(p.end(), data.begin(), data.end());
    if (data.size() & 1)
        p.push_back(0);
    return request(p, r, 1000);
}

bool Screen::writeWords(WORD addr, const std::vector<WORD> &w)
{
    Bytes d;
    for (size_t i = 0; i < w.size(); i++)
        be16(d, w[i]);
    return writeVP(addr, d);
}

bool Screen::writeText(WORD addr, const std::wstring &text)
{
    std::string g = toGbk(text);
    if (g.size() > 240)
        g.resize(240);
    Bytes d(g.begin(), g.end());
    d.push_back(0xFF); d.push_back(0xFF);
    return writeVP(addr, d);
}

bool Screen::readWords(WORD addr, int n, std::vector<WORD> &out)
{
    Bytes p, r;
    p.push_back(0x83); be16(p, addr); p.push_back(BYTE(n));
    if (!request(p, r, 1000) || r.size() != size_t(4 + 2 * n))
        return false;
    out.clear();
    for (int i = 0; i < n; i++)
        out.push_back(WORD((r[4 + 2 * i] << 8) | r[5 + 2 * i]));
    return true;
}

bool Screen::setPage(int page)
{
    Bytes d;
    d.push_back(0x5A); d.push_back(0x01); be16(d, page);
    return writeVP(0x0084, d);
}

bool Screen::setBacklight(int percent)
{
    Bytes d(2, BYTE(percent));
    return writeVP(0x0082, d);
}

bool Screen::setBaud(int baud)
{
    Bytes d;
    be32(d, baud);
    if (!writeVP(0x0E01, d))
        return false;
    Sleep(50);
    if (!setPortBaud(baud))
        return false;
    Sleep(50);
    return true;
}

bool Screen::saveConfig()
{
    Bytes d;
    d.push_back(0x5A); d.push_back(0xA5);
    return writeVP(0x0E00, d);
}

bool Screen::reset()
{
    Bytes d;
    d.push_back(0x55); d.push_back(0xAA); d.push_back(0x5A); d.push_back(0xA5);
    return writeVP(0x0004, d);
}

bool Screen::info(DeviceInfo &d)
{
    std::vector<WORD> v, w;
    if (!readWords(0x000F, 1, v) || !readWords(0x0E10, 9, w))
        return false;
    d.fwVersion = v[0];
    d.flags = w[0];
    d.jedec = (w[1] << 16) | w[2];
    d.lcdId = (w[3] << 16) | w[4];
    d.resVersion = w[5];
    d.pages = w[6];
    d.resErr = w[7];
    d.uptime = w[8];
    return true;
}

// ------------------------------------------------------------------ 资源升级

bool Screen::upCmd(BYTE sub, const Bytes &payload, Bytes &reply, DWORD timeoutMs)
{
    Bytes p, r;
    p.push_back(0x90); p.push_back(sub);
    p.insert(p.end(), payload.begin(), payload.end());
    if (!request(p, r, timeoutMs) || r.size() < 3)
        return false;
    if (r[2] != 0) {
        wchar_t s[64];
        swprintf_s(s, L"升级命令 %02X 失败, 状态 %d", sub, r[2]);
        m_err = s;
        return false;
    }
    reply.assign(r.begin() + 3, r.end());
    return true;
}

bool Screen::upgradeBody(const Bytes &img, const std::function<void(size_t, size_t)> &progress)
{
    const size_t total = img.size(), chunk = 200;
    Bytes p, r;

    if (!upCmd(0x01, p, r, 3000))
        return false;
    for (size_t off = RES_BODY, k = 0; off < total; off += chunk, k++) {
        size_t n = total - off < chunk ? total - off : chunk;
        bool last = off + n >= total, blank = true;
        for (size_t i = 0; i < n && blank; i++)
            blank = img[off + i] == 0xFF;
        if (blank && !last)
            continue;                               // 擦除后本来就是 0xFF
        p.clear();
        be32(p, (unsigned)off);
        p.insert(p.end(), img.begin() + off, img.begin() + off + n);
        if (!upCmd(0x02, p, r, 3000))
            return false;
        if (progress && (k % 25 == 0 || last))
            progress(off + n, total);
    }
    p.clear();
    be32(p, 0);
    p.insert(p.end(), img.begin(), img.begin() + 64);   // 头最后写
    if (!upCmd(0x02, p, r, 3000))
        return false;
    p.clear();
    be32(p, RES_BODY);
    be32(p, (unsigned)(total - RES_BODY));
    if (!upCmd(0x03, p, r, 10000) || r.size() < 4)
        return false;
    DWORD got = ((DWORD)r[0] << 24) | (r[1] << 16) | (r[2] << 8) | r[3];
    if (got != le32(&img[12])) {
        m_err = L"写入后校验不一致";
        return false;
    }
    p.clear();
    return upCmd(0x04, p, r, 10000);
}

bool Screen::upgrade(const Bytes &img, int fastBaud, const std::function<void(size_t, size_t)> &progress)
{
    if (img.size() < RES_BODY || img.size() > RES_MAX || memcmp(img.data(), "LRES", 4) != 0 ||
        le32(&img[8]) != img.size() || crc32(&img[RES_BODY], img.size() - RES_BODY) != le32(&img[12])) {
        m_err = L"资源包文件无效或已损坏";
        return false;
    }
    int old = m_baud;
    if (fastBaud && fastBaud != old && !setBaud(fastBaud)) {
        setPortBaud(old);
        return false;
    }
    bool ok = upgradeBody(img, progress);
    std::wstring err = m_err;
    if (m_baud != old && !setBaud(old))
        setPortBaud(old);
    m_err = err;
    return ok;
}

// ------------------------------------------------------------------ 资源包

bool Package::load(const std::wstring &path)
{
    m_base.clear();
    m_repl.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    DWORD size = GetFileSize(h, NULL), n = 0;
    if (size >= RES_BODY && size <= RES_MAX) {
        m_base.resize(size);
        if (!ReadFile(h, m_base.data(), size, &n, NULL) || n != size || memcmp(m_base.data(), "LRES", 4) != 0)
            m_base.clear();
    }
    CloseHandle(h);
    return loaded();
}

int Package::imageCount() const
{
    return loaded() ? m_base[20] | (m_base[21] << 8) : 0;
}

bool Package::imageSize(int index, int &w, int &h) const
{
    if (index < 0 || index >= imageCount())
        return false;
    size_t e = le32(&m_base[32]) + 12 * index;
    if (e + 12 > m_base.size())
        return false;
    w = m_base[e + 4] | (m_base[e + 5] << 8);
    h = m_base[e + 6] | (m_base[e + 7] << 8);
    return true;
}

// 与 tools\pack.py 的 encode_row 相同: 0x80|(n-1) + 像素 = 重复; n-1 + n 个像素 = 原样
static void encodeRow(const WORD *row, int n, Bytes &out)
{
    std::vector<WORD> lit;
    auto flush = [&]() {
        for (size_t s = 0; s < lit.size(); s += 128) {
            size_t c = lit.size() - s < 128 ? lit.size() - s : 128;
            out.push_back(BYTE(c - 1));
            for (size_t i = 0; i < c; i++) { out.push_back(BYTE(lit[s + i])); out.push_back(BYTE(lit[s + i] >> 8)); }
        }
        lit.clear();
    };
    for (int i = 0; i < n;) {
        int j = i;
        while (j + 1 < n && row[j + 1] == row[i] && j - i < 127)
            j++;
        if (j > i) {
            flush();
            out.push_back(BYTE(0x80 | (j - i)));
            out.push_back(BYTE(row[i])); out.push_back(BYTE(row[i] >> 8));
            i = j + 1;
        } else {
            lit.push_back(row[i++]);
        }
    }
    flush();
}

bool Package::build(Bytes &out, std::wstring &err) const
{
    if (!loaded()) {
        err = L"还没有载入资源包";
        return false;
    }
    out = m_base;
    for (auto it = m_repl.begin(); it != m_repl.end(); ++it) {
        int w, h;
        if (!imageSize(it->first, w, h) || it->second.size() != size_t(w) * h) {
            err = L"图片尺寸和资源包里的位置不一致";
            return false;
        }
        const WORD *px = it->second.data();
        Bytes rle(4 * h, 0);
        for (int y = 0; y < h; y++) {
            putLe32(&rle[4 * y], (DWORD)rle.size());
            encodeRow(px + y * w, w, rle);
        }
        BYTE fmt = 1;
        if (rle.size() >= size_t(w) * h * 2) {      // 压不小就原样存
            rle.assign((const BYTE *)px, (const BYTE *)px + size_t(w) * h * 2);
            fmt = 0;
        }
        while (out.size() & 3)
            out.push_back(0xFF);
        DWORD off = (DWORD)out.size();
        out.insert(out.end(), rle.begin(), rle.end());
        BYTE *e = &out[le32(&out[32]) + 12 * it->first];
        putLe32(e, off);
        e[8] = fmt;
    }
    while (out.size() % RES_BODY)
        out.push_back(0xFF);
    if (out.size() > RES_MAX) {
        err = L"换图后资源包超过 4MB";
        return false;
    }
    putLe32(&out[8], (DWORD)out.size());
    putLe32(&out[12], crc32(&out[RES_BODY], out.size() - RES_BODY));
    return true;
}
