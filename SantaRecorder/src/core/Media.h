#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "Profiles.h"

using Args = std::vector<std::string>;

struct CaptureTarget {
    enum class Kind { Monitor, Window, AllMonitors, Test };
    Kind kind = Kind::Monitor;
    std::uint64_t handle = 0;  // HMONITOR ou HWND
    int sourceWidth = 1920, sourceHeight = 1080;
    int cropLeft = 0, cropTop = 0, cropRight = 0, cropBottom = 0;
    bool cursor = true;
};

struct AudioInput {
    std::string path;  // pipe nomeado (ou arquivo nos testes)
    std::string title;
    bool denoise = false, gate = false, compressor = false, limiter = false;
    int gateThresholdDb = -45;
    int offsetMs = 0;
};

struct Job {
    CaptureTarget target;
    VideoConfig video;
    std::string encoder = "libx264";  // já resolvido
    std::vector<AudioInput> audio;
    bool separateTracks = false;
    bool gpuFrames = true;  // NVENC/AMF sem cópia para a memória
    int sampleRate = 48000, channels = 2;
};

struct Size { int width, height; };
Size croppedSize(const CaptureTarget& t);
Size outputSize(const VideoConfig& v, const CaptureTarget& t);

// Gravação em MKV. splitSeconds > 0 divide em vários arquivos.
Args recordArgs(const Job& job, const std::string& outputDir, int part, int splitSeconds);
// Replay Buffer: segmentos curtos em anel no disco.
Args replayArgs(const Job& job, const std::string& dir, int seconds);
Args concatArgs(const std::string& listFile, const std::string& output);
Args remuxArgs(const std::string& input, const std::string& output);
std::string concatList(const std::vector<std::filesystem::path>& files);

constexpr int kReplayMargin = 15;
std::vector<std::filesystem::path> replaySegments(const std::filesystem::path& dir, int seconds);

std::string formatName(const std::string& pattern, const std::string& date, const std::string& time,
                       int sequence, const std::string& custom);
std::filesystem::path uniquePath(const std::filesystem::path& wanted);

struct Hotkey {
    unsigned modifiers = 0;  // MOD_ALT=1, MOD_CONTROL=2, MOD_SHIFT=4, MOD_WIN=8
    unsigned vk = 0;
};
bool parseHotkey(const std::string& text, Hotkey& out);
