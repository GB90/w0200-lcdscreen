// W0200 串口屏一键烧录 (纯 Win32)
//   1. 用 J-Link 把 bootloader + 应用 (HEX) 烧进 MCU 内部 Flash
//   2. 经串口 (接 USART3) 把资源包下载到 SPI Flash
//
// 命令行 (不显示界面, 供自测):
//   flasher.exe /run <J-Link序列号|-> <COM口|-> <固件.hex|-> <资源.res.bin|-> <报告.txt>
//   用 - 表示跳过那一步。
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdio.h>
#include <string>
#include <thread>
#include <vector>
#include "device.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

enum { ID_SN = 100, ID_PORT, ID_HEX, ID_RES, ID_HEXB, ID_RESB, ID_DO_FW, ID_DO_RES, ID_GO, ID_BAR, ID_LOG, ID_REFRESH, ID_FAST };
enum { WM_LOG = WM_APP + 1, WM_PROG, WM_DONE };

static HWND g_wnd;
static std::wstring g_exeDir, g_ini;
static volatile LONG g_busy;
static int g_resBaud = 921600;  // 资源包写入波特率
static FILE *g_report;          // 命令行模式的报告

// ------------------------------------------------------------------ 公共

static std::wstring fromAnsi(const std::string &s)
{
    if (s.empty())
        return L"";
    int n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_ACP, 0, s.c_str(), (int)s.size(), &w[0], n);
    return w;
}

static std::string toAnsi(const std::wstring &w)
{
    if (w.empty())
        return "";
    int n = WideCharToMultiByte(CP_ACP, 0, w.c_str(), (int)w.size(), NULL, 0, NULL, NULL);
    std::string s(n, 0);
    WideCharToMultiByte(CP_ACP, 0, w.c_str(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

static void log(const std::wstring &s)
{
    if (g_report) {
        fprintf(g_report, "%s\n", [&] { int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, NULL, 0, NULL, NULL);
                                        static std::string t; t.assign(n, 0);
                                        WideCharToMultiByte(CP_UTF8, 0, s.c_str(), -1, &t[0], n, NULL, NULL);
                                        return t.c_str(); }());
        fflush(g_report);
    }
    if (g_wnd) {
        wchar_t *p = _wcsdup(s.c_str());
        PostMessageW(g_wnd, WM_LOG, 0, (LPARAM)p);
    }
}

static void progress(int pct)
{
    if (g_wnd)
        PostMessageW(g_wnd, WM_PROG, pct, 0);
}

static bool fileExists(const std::wstring &p)
{
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool readFile(const std::wstring &path, Bytes &out)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    DWORD size = GetFileSize(h, NULL), n = 0;
    out.resize(size);
    bool ok = ReadFile(h, out.data(), size, &n, NULL) && n == size;
    CloseHandle(h);
    return ok;
}

// ------------------------------------------------------------------ J-Link

static std::wstring findJLink()
{
    wchar_t path[MAX_PATH];
    HKEY k;
    static const wchar_t *keys[] = { L"Software\\SEGGER\\J-Link", L"Software\\WOW6432Node\\SEGGER\\J-Link" };
    for (int i = 0; i < 2; i++) {
        for (HKEY root : { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE }) {
            if (RegOpenKeyExW(root, keys[i], 0, KEY_READ, &k) != ERROR_SUCCESS)
                continue;
            DWORD n = sizeof(path), type;
            wchar_t dir[MAX_PATH] = {};
            n = sizeof(dir) - 2;
            if (RegQueryValueExW(k, L"InstallPath", NULL, &type, (BYTE *)dir, &n) == ERROR_SUCCESS && dir[0]) {
                std::wstring p = std::wstring(dir) + L"\\JLink.exe";
                if (fileExists(p)) {
                    RegCloseKey(k);
                    return p;
                }
            }
            RegCloseKey(k);
        }
    }
    // 常见安装目录, 取名字最大的 (版本最新)
    std::wstring best;
    for (const wchar_t *base : { L"C:\\Program Files\\SEGGER\\JLink*", L"C:\\Program Files (x86)\\SEGGER\\JLink*" }) {
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileW(base, &fd);
        if (h == INVALID_HANDLE_VALUE)
            continue;
        do {
            std::wstring dir = std::wstring(base).substr(0, std::wstring(base).size() - 6) + fd.cFileName;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fileExists(dir + L"\\JLink.exe") && dir > best)
                best = dir;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!best.empty())
        return best + L"\\JLink.exe";
    if (fileExists(g_exeDir + L"\\JLink.exe"))
        return g_exeDir + L"\\JLink.exe";
    return L"";
}

// 运行一个命令行程序, 把输出按行交给 onLine; 返回退出码, -1 = 启动失败
static int runCapture(const std::wstring &cmd, const std::function<void(const std::string &)> &onLine, DWORD timeoutMs)
{
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0))
        return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    std::wstring c = cmd;
    BOOL ok = CreateProcessW(NULL, &c[0], NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        return -1;
    }
    std::string buf;
    DWORD start = GetTickCount();
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail) {
            char tmp[1024];
            DWORD n = 0;
            if (ReadFile(rd, tmp, sizeof(tmp), &n, NULL) && n)
                buf.append(tmp, n);
        } else if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0) {
            DWORD n = 0;                                // 取走剩下的
            char tmp[1024];
            while (PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail && ReadFile(rd, tmp, sizeof(tmp), &n, NULL) && n)
                buf.append(tmp, n);
            for (size_t p; (p = buf.find('\n')) != std::string::npos; buf.erase(0, p + 1))
                onLine(buf.substr(0, p));
            if (!buf.empty())
                onLine(buf);
            break;
        }
        for (size_t p; (p = buf.find('\n')) != std::string::npos; buf.erase(0, p + 1))
            onLine(buf.substr(0, p));
        if (GetTickCount() - start > timeoutMs) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 2000);
            break;
        }
    }
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(rd);
    return (int)code;
}

static std::wstring tempPath(const wchar_t *name)
{
    wchar_t t[MAX_PATH];
    GetTempPathW(MAX_PATH, t);
    return std::wstring(t) + name;
}

static bool writeAnsi(const std::wstring &path, const std::string &text)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return false;
    DWORD n;
    bool ok = WriteFile(h, text.data(), (DWORD)text.size(), &n, NULL) && n == text.size();
    CloseHandle(h);
    return ok;
}

// 列出连着的 J-Link 序列号
static std::vector<std::wstring> listJLinks()
{
    std::vector<std::wstring> out;
    std::wstring exe = findJLink();
    if (exe.empty())
        return out;
    std::wstring cmdf = tempPath(L"w0200_list.jlink");
    writeAnsi(cmdf, "showemulist\r\nexit\r\n");
    runCapture(L"\"" + exe + L"\" -NoGui 1 -CommandFile \"" + cmdf + L"\"", [&](const std::string &line) {
        size_t p = line.find("Serial number:");
        if (p == std::string::npos)
            return;
        std::string sn;
        for (p += 14; p < line.size() && (line[p] == ' ' || isdigit((unsigned char)line[p])); p++)
            if (line[p] != ' ')
                sn += line[p];
        if (!sn.empty())
            out.push_back(fromAnsi(sn));
    }, 20000);
    return out;
}

static bool flashMcu(const std::wstring &sn, const std::wstring &hex)
{
    std::wstring exe = findJLink();
    if (exe.empty()) {
        log(L"没有找到 JLink.exe。请安装 SEGGER J-Link 软件包和雅特力 AT32 补丁包");
        return false;
    }
    if (!fileExists(hex)) {
        log(L"找不到固件文件: " + hex);
        return false;
    }
    Bytes data;
    if (!readFile(hex, data) || data.size() < 100 || data[0] != ':') {
        log(L"固件文件不是 Intel HEX 格式");
        return false;
    }
    std::wstring tmpHex = tempPath(L"w0200_fw.hex");      // J-Link 命令文件用 ANSI, 中文路径容易出错, 复制到临时目录
    if (!CopyFileW(hex.c_str(), tmpHex.c_str(), FALSE)) {
        log(L"复制固件到临时目录失败");
        return false;
    }
    std::wstring cmdf = tempPath(L"w0200_flash.jlink");
    writeAnsi(cmdf, "r\r\nloadfile " + toAnsi(tmpHex) + "\r\nr\r\ng\r\nexit\r\n");
    std::wstring cmd = L"\"" + exe + L"\" -NoGui 1 -ExitOnError 1 -if SWD -speed 4000 -autoconnect 1 -device -AT32F403ACCT7";
    if (!sn.empty())
        cmd += L" -USB " + sn;
    cmd += L" -CommandFile \"" + cmdf + L"\"";
    log(L"J-Link 烧录: " + hex);
    bool ok = false, err = false, down = false;
    std::wstring why;
    int code = runCapture(cmd, [&](const std::string &raw) {
        std::string line = raw;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' '))
            line.pop_back();
        if (line.empty())
            return;
        if (line.find("O.K.") != std::string::npos && down)
            ok = true;
        if (line.find("Downloading file") != std::string::npos)
            down = true;
        bool bad = line.find("Cannot connect") != std::string::npos || line.find("Could not connect") != std::string::npos ||
                   line.find("No emulator") != std::string::npos || line.find("FAILED") != std::string::npos ||
                   line.find("ERROR:") != std::string::npos || line.find("Error:") != std::string::npos ||
                   line.find("Failed") != std::string::npos || line.find("Unknown device") != std::string::npos;
        if (bad) {
            err = true;
            if (why.empty())
                why = fromAnsi(line);
        }
        if (bad || line.find("S/N:") != std::string::npos || line.find("VTref") != std::string::npos ||
            line.find("Found Cortex") != std::string::npos || line.find("Downloading file") != std::string::npos ||
            line.find("Flash download: Bank") != std::string::npos || line.find("Total:") != std::string::npos ||
            line.find("Verifying flash") != std::string::npos && line.find("Done.") != std::string::npos)
            log(L"  " + fromAnsi(line.size() > 160 ? line.substr(line.find_last_of(']') == std::string::npos ? 0 : line.find_last_of(']') + 1) : line));
    }, 120000);
    if (code != 0 || err || !ok) {
        log(L"烧录 MCU 失败" + (why.empty() ? std::wstring() : L": " + why));
        if (code == -1)
            log(L"  无法启动 JLink.exe");
        else
            log(L"  检查: J-Link 是否连好、序列号是否对、板子是否上电、AT32 补丁包是否已安装");
        return false;
    }
    log(L"MCU 烧录完成, 已复位运行");
    return true;
}

// ------------------------------------------------------------------ 串口下载资源

static bool downloadResource(const std::wstring &port, const std::wstring &resPath)
{
    Bytes img;
    if (!readFile(resPath, img) || img.size() < 4096 || memcmp(img.data(), "LRES", 4) != 0) {
        log(L"资源文件不是有效的资源包 (.res.bin): " + resPath);
        return false;
    }
    Screen s;
    log(L"连接串口 " + port + L" ...");
    Sleep(1500);                                        // 刚烧完固件, 等它启动
    bool ok = false;
    for (int i = 0; i < 4 && !(ok = s.connect(port)); i++)
        Sleep(1000);
    if (!ok) {
        log(s.error());
        return false;
    }
    DeviceInfo d;
    if (s.info(d)) {
        wchar_t t[160];
        swprintf_s(t, L"屏已连接, 固件 %d.%02d, 屏 ID %06X, Flash ID %06X", d.fwVersion >> 8, d.fwVersion & 0xFF, d.lcdId, d.jedec);
        log(t);
        if (!(d.flags & 2)) {
            log(L"屏的 SPI Flash 没有检测到, 无法下载资源");
            return false;
        }
    }
    wchar_t t[96];
    swprintf_s(t, L"下载资源 %d KB, 波特率 %d ...", (int)(img.size() / 1024), g_resBaud);
    log(t);
    DWORD t0 = GetTickCount();
    int last = -1;
    ok = s.upgrade(img, g_resBaud, [&](size_t done, size_t total) {
        int pct = (int)(done * 100 / total);
        if (pct != last) {
            last = pct;
            progress(30 + pct * 70 / 100);
        }
    });
    if (s.fellBack())
        log(L"串口驱动不支持 921600, 已改用当前波特率下载 (会慢一些)");
    if (!ok) {
        log(L"资源下载失败: " + s.error());
        return false;
    }
    swprintf_s(t, L"资源下载完成, 用时 %d 秒", (int)((GetTickCount() - t0) / 1000));
    log(t);
    Sleep(300);
    if (s.connect(port) && s.info(d)) {
        swprintf_s(t, L"屏上资源%s, %d 页", (d.flags & 4) ? L"正常" : L"无效", d.pages);
        log(t);
        return (d.flags & 4) != 0;
    }
    return true;
}

// 一键: 返回是否全部成功
static bool runAll(const std::wstring &sn, const std::wstring &port, const std::wstring &hex, const std::wstring &res)
{
    bool ok = true;
    progress(2);
    if (!hex.empty()) {
        ok = flashMcu(sn, hex);
        progress(30);
    }
    if (ok && !res.empty()) {
        if (port.empty()) {
            log(L"没有选择串口");
            ok = false;
        } else {
            ok = downloadResource(port, res);
        }
    }
    progress(ok ? 100 : 0);
    log(ok ? L"==== 全部完成 ====" : L"==== 失败, 见上面的提示 ====");
    return ok;
}

// ------------------------------------------------------------------ 界面

static HFONT g_font;

static HWND item(int id) { return GetDlgItem(g_wnd, id); }

static std::wstring textOf(int id)
{
    wchar_t b[1024];
    GetWindowTextW(item(id), b, 1024);
    return b;
}

static HWND mk(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id, DWORD ex = 0)
{
    HWND c = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_wnd, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

static std::wstring iniGet(const wchar_t *key, const wchar_t *def)
{
    wchar_t b[1024];
    GetPrivateProfileStringW(L"flash", key, def, b, 1024, g_ini.c_str());
    return b;
}

static void iniSave()
{
    WritePrivateProfileStringW(L"flash", L"sn", textOf(ID_SN).c_str(), g_ini.c_str());
    WritePrivateProfileStringW(L"flash", L"port", textOf(ID_PORT).c_str(), g_ini.c_str());
    WritePrivateProfileStringW(L"flash", L"hex", textOf(ID_HEX).c_str(), g_ini.c_str());
    WritePrivateProfileStringW(L"flash", L"fast", Button_GetCheck(item(ID_FAST)) ? L"1" : L"0", g_ini.c_str());
    WritePrivateProfileStringW(L"flash", L"res", textOf(ID_RES).c_str(), g_ini.c_str());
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

static void fillCombo(int id, const std::vector<std::wstring> &items, const std::wstring &want)
{
    HWND c = item(id);
    std::wstring cur = want.empty() ? textOf(id) : want;
    ComboBox_ResetContent(c);
    for (auto &s : items)
        ComboBox_AddString(c, s.c_str());
    if (ComboBox_SelectString(c, -1, cur.c_str()) == CB_ERR) {
        if (!cur.empty())
            SetWindowTextW(c, cur.c_str());
        else if (!items.empty())
            ComboBox_SetCurSel(c, 0);
    }
}

static void refresh()
{
    fillCombo(ID_PORT, listPorts(), L"");
    if (g_busy)
        return;
    std::thread([] {
        std::vector<std::wstring> *l = new std::vector<std::wstring>(listJLinks());
        PostMessageW(g_wnd, WM_APP + 9, 0, (LPARAM)l);
    }).detach();
}

static std::wstring browse(const wchar_t *filter, const std::wstring &cur)
{
    wchar_t f[MAX_PATH] = {};
    wcsncpy_s(f, cur.c_str(), _TRUNCATE);
    OPENFILENAMEW o = { sizeof(o) };
    o.hwndOwner = g_wnd;
    o.lpstrFilter = filter;
    o.lpstrFile = f;
    o.nMaxFile = MAX_PATH;
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    return GetOpenFileNameW(&o) ? std::wstring(f) : cur;
}

static void go()
{
    if (InterlockedExchange(&g_busy, 1))
        return;
    iniSave();
    std::wstring sn = textOf(ID_SN), port = textOf(ID_PORT);
    std::wstring hex = Button_GetCheck(item(ID_DO_FW)) ? textOf(ID_HEX) : L"";
    std::wstring res = Button_GetCheck(item(ID_DO_RES)) ? textOf(ID_RES) : L"";
    g_resBaud = Button_GetCheck(item(ID_FAST)) ? 921600 : 115200;
    if (hex.empty() && res.empty()) {
        log(L"没有勾选任何步骤");
        g_busy = 0;
        return;
    }
    EnableWindow(item(ID_GO), FALSE);
    SetWindowTextW(item(ID_LOG), L"");
    std::thread([=] {
        bool ok = runAll(sn, port, hex, res);
        PostMessageW(g_wnd, WM_DONE, ok, 0);
    }).detach();
}

static void layout(int w, int h)
{
    int bar = 8, y = 150;
    MoveWindow(item(ID_BAR), bar, 122, w - 2 * bar, 18, TRUE);
    MoveWindow(item(ID_LOG), bar, y, w - 2 * bar, h - y - bar, TRUE);
}

static LRESULT CALLBACK proc(HWND hw, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_CREATE: {
        g_wnd = hw;
        g_font = CreateFontW(-14, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft YaHei UI");
        mk(L"STATIC", L"J-Link 序列号", 0, 10, 12, 100, 20, 0);
        mk(L"COMBOBOX", L"", CBS_DROPDOWN | WS_VSCROLL | WS_TABSTOP, 112, 8, 150, 200, ID_SN);
        mk(L"STATIC", L"串口 (接 USART3)", 0, 280, 12, 110, 20, 0);
        mk(L"COMBOBOX", L"", CBS_DROPDOWN | WS_VSCROLL | WS_TABSTOP, 392, 8, 100, 200, ID_PORT);
        mk(L"BUTTON", L"刷新", BS_PUSHBUTTON | WS_TABSTOP, 502, 7, 60, 24, ID_REFRESH);
        mk(L"BUTTON", L"① 烧录固件", BS_AUTOCHECKBOX | WS_TABSTOP, 10, 42, 100, 22, ID_DO_FW);
        mk(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 112, 42, 380, 22, ID_HEX, WS_EX_CLIENTEDGE);
        mk(L"BUTTON", L"浏览…", BS_PUSHBUTTON | WS_TABSTOP, 502, 41, 60, 24, ID_HEXB);
        mk(L"BUTTON", L"② 下载资源", BS_AUTOCHECKBOX | WS_TABSTOP, 10, 74, 100, 22, ID_DO_RES);
        mk(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 112, 74, 380, 22, ID_RES, WS_EX_CLIENTEDGE);
        mk(L"BUTTON", L"浏览…", BS_PUSHBUTTON | WS_TABSTOP, 502, 73, 60, 24, ID_RESB);
        mk(L"BUTTON", L"高波特率 921600 (不勾选用 115200)", BS_AUTOCHECKBOX | WS_TABSTOP, 112, 98, 300, 20, ID_FAST);
        mk(L"BUTTON", L"一键烧录", BS_DEFPUSHBUTTON | WS_TABSTOP, 576, 8, 96, 90, ID_GO);
        mk(PROGRESS_CLASSW, L"", PBS_SMOOTH, 0, 0, 100, 18, ID_BAR);
        mk(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, 0, 0, 100, 100, ID_LOG, WS_EX_CLIENTEDGE);
        SendMessageW(item(ID_BAR), PBM_SETRANGE32, 0, 100);
        SetWindowTextW(item(ID_SN), iniGet(L"sn", L"69652797").c_str());
        SetWindowTextW(item(ID_PORT), iniGet(L"port", L"COM35").c_str());
        SetWindowTextW(item(ID_HEX), iniGet(L"hex", (g_exeDir + L"\\串口屏固件_app+boot.hex").c_str()).c_str());
        SetWindowTextW(item(ID_RES), iniGet(L"res", (g_exeDir + L"\\默认资源_GB90logo.res.bin").c_str()).c_str());
        Button_SetCheck(item(ID_DO_FW), BST_CHECKED);
        Button_SetCheck(item(ID_DO_RES), BST_CHECKED);
        Button_SetCheck(item(ID_FAST), iniGet(L"fast", L"1") == L"0" ? BST_UNCHECKED : BST_CHECKED);
        log(L"接好 J-Link 和串口后点“一键烧录”。第一步用 J-Link 写 bootloader + 应用，第二步经串口下载资源包。");
        refresh();
        return 0;
    }
    case WM_SIZE:
        layout(LOWORD(lp), HIWORD(lp));
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_GO: go(); break;
        case ID_REFRESH: refresh(); break;
        case ID_HEXB: SetWindowTextW(item(ID_HEX), browse(L"HEX 文件\0*.hex\0所有文件\0*.*\0", textOf(ID_HEX)).c_str()); break;
        case ID_RESB: SetWindowTextW(item(ID_RES), browse(L"资源包\0*.res.bin;*.bin\0所有文件\0*.*\0", textOf(ID_RES)).c_str()); break;
        }
        return 0;
    case WM_LOG: {
        wchar_t *p = (wchar_t *)lp;
        HWND e = item(ID_LOG);
        std::wstring s = p;
        free(p);
        int n = GetWindowTextLengthW(e);
        SendMessageW(e, EM_SETSEL, n, n);
        SendMessageW(e, EM_REPLACESEL, FALSE, (LPARAM)(s + L"\r\n").c_str());
        return 0;
    }
    case WM_PROG:
        SendMessageW(item(ID_BAR), PBM_SETPOS, wp, 0);
        return 0;
    case WM_DONE:
        g_busy = 0;
        EnableWindow(item(ID_GO), TRUE);
        MessageBeep(wp ? MB_OK : MB_ICONERROR);
        return 0;
    case WM_APP + 9: {
        std::vector<std::wstring> *l = (std::vector<std::wstring> *)lp;
        fillCombo(ID_SN, *l, L"");
        wchar_t t[64];
        swprintf_s(t, L"检测到 %d 个 J-Link", (int)l->size());
        log(t);
        delete l;
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hw, m, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int show)
{
    wchar_t p[MAX_PATH];
    GetModuleFileNameW(NULL, p, MAX_PATH);
    g_exeDir = p;
    g_exeDir.erase(g_exeDir.find_last_of(L'\\'));
    g_ini = g_exeDir + L"\\一键烧录.ini";

    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc >= 7 && wcscmp(argv[1], L"/run") == 0) {
        auto arg = [&](int i) { return wcscmp(argv[i], L"-") == 0 ? std::wstring() : std::wstring(argv[i]); };
        g_report = _wfopen(argv[6], L"w");
        if (argc >= 8 && wcscmp(argv[7], L"/slow") == 0)
            g_resBaud = 115200;
        bool ok = runAll(arg(2), arg(3), arg(4), arg(5));
        if (g_report)
            fclose(g_report);
        return ok ? 0 : 1;
    }

    INITCOMMONCONTROLSEX ic = { sizeof(ic), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&ic);
    WNDCLASSW wc = {};
    wc.lpfnWndProc = proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"W0200Flasher";
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    RegisterClassW(&wc);
    HWND w = CreateWindowW(L"W0200Flasher", L"W0200 串口屏一键烧录", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 700, 480,
                           NULL, NULL, inst, NULL);
    ShowWindow(w, show);
    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(w, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    return 0;
}
