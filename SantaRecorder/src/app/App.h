#pragma once
#include <QString>
#include <filesystem>

#include "Profiles.h"

struct App {
    Settings settings;
    Hardware hw;
    QString dataDir;

    QString get(const char* key, const QString& fallback = QString()) const {
        return QString::fromStdString(settings.get(key, fallback.toStdString()));
    }
    int num(const char* key, int fallback, int min, int max) const {
        return settings.getInt(key, fallback, min, max);
    }
    void set(const std::string& key, const QString& value) {
        settings.set(key, value.toStdString());
        save();
    }
    void save();
    void log(const QString& message) const;
    // kind: recordings, clips, screenshots, temp
    QString defaultFolder(const QString& kind) const;
    QString folder(const QString& kind) const;
    VideoConfig config() const { return loadConfig(settings, activeProfile(settings), hw); }
};

inline std::filesystem::path toPath(const QString& s) { return std::filesystem::path(s.toStdWString()); }
inline QString fromPath(const std::filesystem::path& p) { return QString::fromStdWString(p.wstring()); }
