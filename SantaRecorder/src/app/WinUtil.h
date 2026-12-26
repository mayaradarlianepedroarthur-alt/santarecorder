#pragma once
#include <windows.h>

#include <QImage>
#include <QList>
#include <QRect>
#include <QString>

struct MonitorInfo { HMONITOR handle; QRect rect; QString name; bool primary; };
struct WindowInfo { HWND handle; QString title; QString exe; };

QList<MonitorInfo> monitors();
QList<WindowInfo> windows();
QRect virtualScreen();
QImage grabRect(const QRect& physical);
QImage grabWindow(HWND hwnd);
void setAutostart(bool enabled);

class SystemStats {
public:
    SystemStats();
    ~SystemStats();
    void update();
    double cpu = -1, gpu = -1;  // -1 = indisponível
    int ramUsedMb = 0, ramTotalMb = 0;
    static int processMemoryMb(qint64 pid);

private:
    unsigned long long idle_ = 0, total_ = 0;
    void* query_ = nullptr;
    void* counter_ = nullptr;
};
