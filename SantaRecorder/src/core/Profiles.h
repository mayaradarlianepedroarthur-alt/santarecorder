#pragma once
#include <string>

#include "Settings.h"

enum class Profile { Light = 0, Normal, Streaming, Custom };
constexpr int kProfileCount = 4;
extern const char* const kEncoders[];
extern const int kEncoderCount;

struct Hardware {
    int logicalCores = 4;
    int ramMb = 8192;
    int screenWidth = 1920;
    int screenHeight = 1080;
    int refreshHz = 60;
};

struct VideoConfig {
    std::string resolution = "1080p";  // original, 480p, 720p, 1080p, 1440p, 2160p, custom
    int width = 1920;                  // usados quando resolution == custom
    int height = 1080;
    int fps = 30;
    std::string rateControl = "cbr";  // cbr, cqp, crf
    int bitrateKbps = 8000;
    int quality = 23;               // CQP/CRF: menor = melhor
    std::string encoder = "auto";   // auto, software ou nome do encoder do FFmpeg
    std::string preset = "balanced";  // fast, balanced, quality
    std::string h264Profile = "high"; // baseline, main, high
    int keyframeSec = 2;
    std::string scaler = "bilinear";  // point, bilinear, bicubic
    std::string container = "mkv";  // mkv, mp4, mov
    int audioKbps = 160;
    bool preview = false;
};

const char* profileKey(Profile p);
VideoConfig defaultConfig(Profile p, const Hardware& hw);
VideoConfig loadConfig(const Settings& s, Profile p, const Hardware& hw);
void storeConfig(Settings& s, Profile p, const VideoConfig& c);
Profile activeProfile(const Settings& s);
void setActiveProfile(Settings& s, Profile p);
