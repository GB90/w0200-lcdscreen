// 串口屏通信 (见 ..\docs\protocol.md) 和资源包里图片的替换
#pragma once
#include <windows.h>
#include <functional>
#include <map>
#include <string>
#include <vector>

typedef std::vector<BYTE> Bytes;

struct DeviceInfo {
    int fwVersion, resVersion, pages, resErr, uptime;
    unsigned flags, jedec, lcdId;
};

class Screen {
public:
    Screen() : m_h(INVALID_HANDLE_VALUE), m_baud(115200) {}
    ~Screen() { close(); }

    bool open(const std::wstring &port, int baud);
    void close();
    bool isOpen() const { return m_h != INVALID_HANDLE_VALUE; }
    bool connect(const std::wstring &port);             // 依次尝试常用波特率
    int  baud() const { return m_baud; }
    const std::wstring &error() const { return m_err; }

    bool writeVP(WORD addr, const Bytes &data);
    bool writeWords(WORD addr, const std::vector<WORD> &w);
    bool writeText(WORD addr, const std::wstring &text); // 转 GBK, 末尾补 FF FF
    bool readWords(WORD addr, int n, std::vector<WORD> &out);
    bool setPage(int page);
    bool setBacklight(int percent);
    bool setBaud(int baud);                              // 屏和电脑一起切换
    bool saveConfig();
    bool reset();
    bool info(DeviceInfo &d);

    // 下载资源包; progress(已发字节, 总字节)
    bool upgrade(const Bytes &image, int fastBaud, const std::function<void(size_t, size_t)> &progress);

private:
    HANDLE m_h;
    int m_baud;
    std::wstring m_err;
    Bytes m_rx;

    bool setPortBaud(int baud);
    bool request(const Bytes &payload, Bytes &reply, DWORD timeoutMs, int retries = 2);
    bool upCmd(BYTE sub, const Bytes &payload, Bytes &reply, DWORD timeoutMs);
    bool upgradeBody(const Bytes &image, const std::function<void(size_t, size_t)> &progress);
};

// 资源包: 读入文件, 把某几张图片换掉后生成新的包
class Package {
public:
    bool load(const std::wstring &path);
    bool loaded() const { return !m_base.empty(); }
    int  imageCount() const;
    bool imageSize(int index, int &w, int &h) const;
    void replace(int index, const std::vector<WORD> &pixels) { m_repl[index] = pixels; }
    bool build(Bytes &out, std::wstring &err) const;

private:
    Bytes m_base;
    std::map<int, std::vector<WORD> > m_repl;
};

DWORD crc32(const BYTE *p, size_t n);
std::string toGbk(const std::wstring &s);
