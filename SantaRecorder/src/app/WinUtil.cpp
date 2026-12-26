#include "WinUtil.h"

#include <dwmapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <vector>

QList<MonitorInfo> monitors() {
    QList<MonitorInfo> list;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (GetMonitorInfoW(m, &info)) {
            const RECT& r = info.rcMonitor;
            reinterpret_cast<QList<MonitorInfo>*>(p)->append(
                {m, QRect(r.left, r.top, r.right - r.left, r.bottom - r.top),
                 QString::fromWCharArray(info.szDevice), (info.dwFlags & MONITORINFOF_PRIMARY) != 0});
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&list));
    return list;
}

QList<WindowInfo> windows() {
    QList<WindowInfo> list;
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (!IsWindowVisible(h) || pid == GetCurrentProcessId()) return TRUE;
        int cloaked = 0;
        DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        wchar_t title[512];
        const int n = GetWindowTextW(h, title, 512);
        if (cloaked || n <= 0 || (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;
        QString exe;
        if (HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            wchar_t path[MAX_PATH];
            DWORD size = MAX_PATH;
            if (QueryFullProcessImageNameW(proc, 0, path, &size))
                exe = QFileInfo(QString::fromWCharArray(path, static_cast<int>(size))).fileName();
            CloseHandle(proc);
        }
        reinterpret_cast<QList<WindowInfo>*>(p)->append({h, QString::fromWCharArray(title, n), exe});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&list));
    return list;
}

QRect virtualScreen() {
    return QRect(GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                 GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
}

namespace {
template <typename Draw>
QImage capture(int w, int h, Draw draw) {
    if (w <= 0 || h <= 0) return {};
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);
    const bool ok = draw(screen, mem);
    SelectObject(mem, old);
    QImage img(w, h, QImage::Format_RGB32);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    const bool copied = ok && GetDIBits(mem, bmp, 0, h, img.bits(), &bi, DIB_RGB_COLORS) == h;
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return copied ? img : QImage();
}
}  // namespace

QImage grabRect(const QRect& r) {
    return capture(r.width(), r.height(), [&](HDC screen, HDC mem) {
        return BitBlt(mem, 0, 0, r.width(), r.height(), screen, r.x(), r.y(), SRCCOPY | CAPTUREBLT) != 0;
    });
}

QImage grabWindow(HWND hwnd) {
    RECT r{};
    if (!IsWindow(hwnd) || IsIconic(hwnd) || !GetClientRect(hwnd, &r)) return {};
    // 1 = PW_CLIENTONLY, 2 = PW_RENDERFULLCONTENT
    return capture(r.right, r.bottom, [&](HDC, HDC mem) { return PrintWindow(hwnd, mem, 1 | 2) != 0; });
}

void setAutostart(bool enabled) {
    QSettings run("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run", QSettings::NativeFormat);
    if (enabled)
        run.setValue("SantaRecorder",
                     "\"" + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\"");
    else
        run.remove("SantaRecorder");
}

SystemStats::SystemStats() {
    PDH_HQUERY q = nullptr;
    PDH_HCOUNTER c = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &q) == ERROR_SUCCESS) {
        query_ = q;
        if (PdhAddEnglishCounterW(q, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &c) == ERROR_SUCCESS)
            counter_ = c;
        PdhCollectQueryData(q);
    }
}

SystemStats::~SystemStats() {
    if (query_) PdhCloseQuery(static_cast<PDH_HQUERY>(query_));
}

void SystemStats::update() {
    FILETIME idle, kernel, user;
    if (GetSystemTimes(&idle, &kernel, &user)) {
        auto u = [](const FILETIME& f) {
            return (static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime;
        };
        const auto i = u(idle), t = u(kernel) + u(user);
        if (total_ && t > total_) cpu = 100.0 * (1.0 - double(i - idle_) / double(t - total_));
        idle_ = i;
        total_ = t;
    }
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        ramTotalMb = int(mem.ullTotalPhys >> 20);
        ramUsedMb = int((mem.ullTotalPhys - mem.ullAvailPhys) >> 20);
    }
    gpu = -1;
    if (!counter_) return;
    PdhCollectQueryData(static_cast<PDH_HQUERY>(query_));
    DWORD size = 0, count = 0;
    const auto counter = static_cast<PDH_HCOUNTER>(counter_);
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, nullptr) != PDH_MORE_DATA) return;
    std::vector<char> buffer(size);
    auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &size, &count, items) != ERROR_SUCCESS) return;
    double sum = 0;
    for (DWORD i = 0; i < count; ++i) sum += items[i].FmtValue.doubleValue;
    gpu = sum > 100 ? 100 : sum;
}

int SystemStats::processMemoryMb(qint64 pid) {
    int mb = 0;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid))) {
        PROCESS_MEMORY_COUNTERS c{};
        if (GetProcessMemoryInfo(p, &c, sizeof(c))) mb = int(c.WorkingSetSize >> 20);
        CloseHandle(p);
    }
    return mb;
}
