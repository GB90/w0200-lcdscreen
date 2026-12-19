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

bool Screen::readScreen(int w, int h, std::vector<WORD> &px)
{
    px.assign(size_t(w) * h, 0);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x += 100) {
            int n = w - x < 100 ? w - x : 100;
            Bytes p, r;
            be16(p, x); be16(p, y); p.push_back(BYTE(n));
            if (!upCmd(0x07, p, r, 1000) || r.size() < size_t(2 * n))
                return false;
            for (int i = 0; i < n; i++)
                px[size_t(y) * w + x + i] = WORD((r[2 * i] << 8) | r[2 * i + 1]);
        }
    }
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
    m_fellBack = false;
    if (fastBaud && fastBaud != old) {
        // 先只试电脑这一侧: 驱动不支持就别动屏的波特率, 否则两边对不上要重新上电
        if (!setPortBaud(fastBaud)) {
            setPortBaud(old);
            m_fellBack = true;
            fastBaud = 0;
        } else {
            setPortBaud(old);
        }
    }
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

// ------------------------------------------------------------------ 固件升级 (Ymodem-1K)

bool isFirmware(const Bytes &fw)
{
    return fw.size() > 0x20C && fw.size() <= 0x3C000 && le32(&fw[0x200]) == 0x31505041 &&
           le32(&fw[0x204]) == fw.size();
}

int Screen::getByte(DWORD timeoutMs)
{
    DWORD end = GetTickCount() + timeoutMs;
    do {
        BYTE b;
        DWORD n = 0;
        if (!ReadFile(m_h, &b, 1, &n, NULL))
            return -1;
        if (n)
            return b;
    } while ((int)(GetTickCount() - end) < 0);
    return -1;
}

bool Screen::putBytes(const void *p, size_t n)
{
    DWORD done = 0;
    return WriteFile(m_h, p, (DWORD)n, &done, NULL) && done == n;
}

// 等到 accept 里的某个字节; 其他字节丢掉。超时返回 -1
int Screen::waitFor(const char *accept, DWORD timeoutMs)
{
    DWORD end = GetTickCount() + timeoutMs;
    while ((int)(GetTickCount() - end) < 0) {
        int c = getByte(20);
        if (c > 0 && strchr(accept, c))
            return c;
    }
    return -1;
}

bool Screen::sendBlock(BYTE seq, const BYTE *data, size_t len)
{
    Bytes f;
    f.push_back(len == 128 ? 0x01 : 0x02);
    f.push_back(seq);
    f.push_back(BYTE(~seq));
    f.insert(f.end(), data, data + len);
    WORD crc = 0;
    for (size_t i = 0; i < len; i++) {
        crc ^= WORD(data[i] << 8);
        for (int k = 0; k < 8; k++)
            crc = (crc & 0x8000) ? WORD((crc << 1) ^ 0x1021) : WORD(crc << 1);
    }
    f.push_back(BYTE(crc >> 8));
    f.push_back(BYTE(crc));

    for (int attempt = 0; attempt < 6; attempt++) {
        if (!putBytes(f.data(), f.size())) {
            m_err = L"串口发送失败";
            return false;
        }
        int c = waitFor("\x06\x15\x18", 5000);
        if (c == 0x06)
            return true;
        if (c == 0x18) {
            m_err = L"屏中止了升级 (看屏上的提示)";
            return false;
        }
    }
    m_err = L"数据包一直没有被确认";
    return false;
}

bool Screen::ymodem(const Bytes &fw, const std::function<void(size_t, size_t)> &progress)
{
    BYTE head[128] = {0};
    int n = sprintf_s((char *)head, sizeof(head), "screen.bin");
    sprintf_s((char *)head + n + 1, sizeof(head) - n - 1, "%u", unsigned(fw.size()));
    if (!sendBlock(0, head, sizeof(head)))
        return false;
    if (waitFor("C", 5000) < 0) {
        m_err = L"屏没有开始接收";
        return false;
    }
    BYTE block[1024], seq = 1;
    for (size_t off = 0; off < fw.size(); off += sizeof(block), seq++) {
        size_t k = fw.size() - off < sizeof(block) ? fw.size() - off : sizeof(block);
        memset(block, 0x1A, sizeof(block));
        memcpy(block, &fw[off], k);
        if (!sendBlock(seq, block, sizeof(block)))
            return false;
        if (progress)
            progress(off + k, fw.size());
    }
    const BYTE eot = 0x04;
    for (int i = 0;; i++) {                     // 第一次 EOT 应答 NAK, 第二次 ACK
        putBytes(&eot, 1);
        int c = waitFor("\x06\x15\x18", 5000);
        if (c == 0x06)
            break;
        if (c == 0x18 || i >= 3) {
            m_err = L"屏没有确认结束";
            return false;
        }
    }
    if (waitFor("C\x18", 5000) != 'C') {
        m_err = L"屏校验固件失败";
        return false;
    }
    memset(head, 0, sizeof(head));              // 空文件名 = 没有下一个文件
    return sendBlock(0, head, sizeof(head));
}

bool Screen::firmwareUpgrade(const std::wstring &port, const Bytes &fw, bool recover,
                             const std::function<void(size_t, size_t)> &progress)
{
    if (!isFirmware(fw)) {
        m_err = L"不是这块屏的应用固件 (要用 firmware\\build.bat 生成的 screen.bin)";
        return false;
    }
    int old = m_baud;
    if (!recover) {                             // 让正在运行的应用重启进 bootloader
        Bytes d;
        d.push_back(0x5A); d.push_back(0xA5);
        if (!writeVP(0x0E07, d))
            return false;
        Sleep(50);
        if (!setPortBaud(115200))
            return false;
        PurgeComm(m_h, PURGE_RXCLEAR);
    } else {
        if (!open(port, 115200))
            return false;
        bool found = false;
        DWORD end = GetTickCount() + 30000;
        while (!found && (int)(GetTickCount() - end) < 0) {
            putBytes("BOOT", 4);
            found = getByte(20) == 'C';
        }
        if (!found) {
            m_err = L"30 秒内没有等到 bootloader, 请在点击后给屏重新上电";
            close();
            return false;
        }
        Sleep(200);
        PurgeComm(m_h, PURGE_RXCLEAR);
    }
    if (waitFor("C", 6000) < 0) {
        m_err = L"没有进入 bootloader";
        setPortBaud(old);
        return false;
    }
    bool ok = ymodem(fw, progress);
    if (ok)
        Sleep(2500);                            // 屏显示 DONE 后重启
    setPortBaud(old);
    return ok;
}

// ------------------------------------------------------------------ 资源包

bool Package::load(const std::wstring &path)
{
    m_base.clear();
    m_repl.clear();
    m_jpeg.clear();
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
        auto jt = m_jpeg.find(it->first);
        if (jt != m_jpeg.end() && !jt->second.empty() && jt->second.size() < rle.size()) {
            rle = jt->second;
            fmt = 3;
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
