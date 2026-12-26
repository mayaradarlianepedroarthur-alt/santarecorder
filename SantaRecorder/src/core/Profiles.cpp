#include "Profiles.h"

#include <algorithm>

const char* const kEncoders[] = {"h264_nvenc", "h264_qsv", "h264_amf", "hevc_nvenc", "hevc_qsv", "hevc_amf",
                                 "av1_nvenc",  "av1_qsv",  "av1_amf",  "libx264",    "libx265"};
const int kEncoderCount = sizeof(kEncoders) / sizeof(kEncoders[0]);

const char* profileKey(Profile p) {
    static const char* keys[] = {"light", "normal", "streaming", "custom"};
    return keys[static_cast<int>(p)];
}

VideoConfig defaultConfig(Profile p, const Hardware& hw) {
    const bool weak = hw.logicalCores <= 4 || hw.ramMb < 7500;
    const bool strong = hw.logicalCores >= 12 && hw.ramMb >= 15000;
    const int h = hw.screenHeight;
    VideoConfig c;

    switch (p) {
        case Profile::Light:
            c.resolution = h <= 720 ? "original" : "720p";
            c.fps = weak ? 30 : 60;
            c.bitrateKbps = weak ? 5000 : 7500;
            c.audioKbps = 128;
            c.preview = false;
            c.preset = "fast";
            break;
        case Profile::Normal:
        case Profile::Custom:
            c.resolution = h <= 1080 ? "original" : "1080p";
            c.fps = weak ? 30 : 60;
            c.bitrateKbps = weak ? 8000 : 12000;
            c.audioKbps = 160;
            c.preview = false;
            break;
        case Profile::Streaming:
            // Em máquina fraca não sobe a resolução acima de 1080p.
            c.resolution = (weak && h > 1080) ? "1080p" : "original";
            c.fps = weak ? 30 : (strong && hw.refreshHz >= 120 ? 120 : 60);
            c.bitrateKbps = strong ? 40000 : (weak ? 12000 : 25000);
            c.quality = 18;
            c.audioKbps = 320;
            c.preview = true;
            c.preset = "quality";
            break;
    }
    return c;
}

namespace {
std::string oneOf(const std::string& value, std::initializer_list<const char*> allowed, const std::string& fallback) {
    for (const char* a : allowed)
        if (value == a) return value;
    return fallback;
}
}  // namespace

VideoConfig loadConfig(const Settings& s, Profile p, const Hardware& hw) {
    const VideoConfig d = defaultConfig(p, hw);
    const std::string k = std::string("profile.") + profileKey(p) + ".";
    VideoConfig c;
    c.resolution = oneOf(s.get(k + "resolution", d.resolution),
                         {"original", "480p", "720p", "1080p", "1440p", "2160p", "custom"}, d.resolution);
    // Codificadores exigem dimensões pares.
    c.width = s.getInt(k + "width", d.width, 128, 7680) & ~1;
    c.height = s.getInt(k + "height", d.height, 128, 4320) & ~1;
    c.fps = s.getInt(k + "fps", d.fps, 24, 120);
    c.rateControl = oneOf(s.get(k + "rate_control", d.rateControl), {"cbr", "cqp", "crf"}, d.rateControl);
    c.bitrateKbps = s.getInt(k + "bitrate_kbps", d.bitrateKbps, 500, 150000);
    c.quality = s.getInt(k + "quality", d.quality, 0, 51);
    c.encoder = s.get(k + "encoder", d.encoder);
    bool known = c.encoder == "auto" || c.encoder == "software";
    for (int i = 0; i < kEncoderCount; ++i) known = known || c.encoder == kEncoders[i];
    if (!known) c.encoder = d.encoder;
    c.preset = oneOf(s.get(k + "preset", d.preset), {"fast", "balanced", "quality"}, d.preset);
    c.h264Profile = oneOf(s.get(k + "h264_profile", d.h264Profile), {"baseline", "main", "high"}, d.h264Profile);
    c.keyframeSec = s.getInt(k + "keyframe_sec", d.keyframeSec, 1, 10);
    c.scaler = oneOf(s.get(k + "scaler", d.scaler), {"point", "bilinear", "bicubic"}, d.scaler);
    c.container = oneOf(s.get(k + "container", d.container), {"mkv", "mp4", "mov"}, d.container);
    c.audioKbps = s.getInt(k + "audio_kbps", d.audioKbps, 64, 320);
    c.preview = s.getInt(k + "preview", d.preview ? 1 : 0, 0, 1) == 1;
    return c;
}

void storeConfig(Settings& s, Profile p, const VideoConfig& c) {
    const std::string k = std::string("profile.") + profileKey(p) + ".";
    s.set(k + "resolution", c.resolution);
    s.setInt(k + "width", c.width);
    s.setInt(k + "height", c.height);
    s.setInt(k + "fps", c.fps);
    s.set(k + "rate_control", c.rateControl);
    s.setInt(k + "bitrate_kbps", c.bitrateKbps);
    s.setInt(k + "quality", c.quality);
    s.set(k + "encoder", c.encoder);
    s.set(k + "container", c.container);
    s.set(k + "preset", c.preset);
    s.set(k + "h264_profile", c.h264Profile);
    s.setInt(k + "keyframe_sec", c.keyframeSec);
    s.set(k + "scaler", c.scaler);
    s.setInt(k + "audio_kbps", c.audioKbps);
    s.setInt(k + "preview", c.preview ? 1 : 0);
}

Profile activeProfile(const Settings& s) {
    return static_cast<Profile>(s.getInt("profile.active", static_cast<int>(Profile::Normal), 0, kProfileCount - 1));
}

void setActiveProfile(Settings& s, Profile p) { s.setInt("profile.active", static_cast<int>(p)); }
