#include "Media.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <map>

namespace fs = std::filesystem;
using std::to_string;

namespace {
void add(Args& a, std::initializer_list<std::string> items) { a.insert(a.end(), items); }
int even(int v) { return std::max(2, v & ~1); }
bool endsWith(const std::string& s, const std::string& e) {
    return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0;
}
// O muxer "segment" interpreta %, então o % de pastas precisa ser duplicado.
std::string escapePattern(const std::string& s) {
    std::string out;
    for (char c : s) { out += c; if (c == '%') out += '%'; }
    return out;
}

std::string videoFilter(const Job& j) {
    const CaptureTarget& t = j.target;
    const VideoConfig& v = j.video;
    const Size out = outputSize(v, t);
    const std::string fps = to_string(v.fps);
    const bool software = j.encoder == "libx264" || j.encoder == "libx265";
    const std::string pix = software ? "yuv420p" : "nv12";

    if (t.kind == CaptureTarget::Kind::Test)
        return "testsrc2=size=" + to_string(out.width) + "x" + to_string(out.height) + ":rate=" + fps +
               ",realtime,format=" + pix;
    if (t.kind == CaptureTarget::Kind::AllMonitors)  // entrada gdigrab é o índice 0
        return "[0:v]scale=" + to_string(out.width) + ":" + to_string(out.height) + ":flags=" + v.scaler +
               ",fps=" + fps + ",format=" + pix;

    std::string f = "gfxcapture=";
    f += t.kind == CaptureTarget::Kind::Window ? "hwnd=" : "hmonitor=";
    f += to_string(t.handle);
    f += ":max_framerate=" + fps + ":capture_cursor=" + (t.cursor ? "1" : "0");
    if (t.cropLeft) f += ":crop_left=" + to_string(t.cropLeft);
    if (t.cropTop) f += ":crop_top=" + to_string(t.cropTop);
    if (t.cropRight) f += ":crop_right=" + to_string(t.cropRight);
    if (t.cropBottom) f += ":crop_bottom=" + to_string(t.cropBottom);
    if (v.resolution == "original")
        f += ":width=-2:height=-2";
    else
        f += ":width=" + to_string(out.width) + ":height=" + to_string(out.height);
    f += ":resize_mode=scale_aspect:scale_mode=" + v.scaler + ",fps=" + fps;
    // NVENC e AMF recebem o quadro direto da GPU; os demais precisam dele na memória.
    const bool zeroCopy = j.gpuFrames && (endsWith(j.encoder, "_nvenc") || endsWith(j.encoder, "_amf"));
    if (!zeroCopy) f += ",hwdownload,format=bgra,format=" + pix;
    return f;
}

void encoderArgs(Args& a, const Job& j, bool forceCbr) {
    const VideoConfig& v = j.video;
    const std::string& e = j.encoder;
    const std::string rc = forceCbr ? "cbr" : v.rateControl;
    const std::string rate = to_string(v.bitrateKbps) + "k";
    const std::string buf = to_string(v.bitrateKbps * 2) + "k";
    const std::string q = to_string(v.quality);
    const int level = v.preset == "fast" ? 0 : (v.preset == "quality" ? 2 : 1);

    add(a, {"-c:v", e});
    if (e == "libx264" || e == "libx265") {
        const char* presets[] = {"ultrafast", "veryfast", "medium"};
        add(a, {"-preset", presets[level]});
    } else if (endsWith(e, "_nvenc")) {
        const char* presets[] = {"p1", "p4", "p6"};
        add(a, {"-preset", presets[level]});
    } else if (endsWith(e, "_qsv")) {
        const char* presets[] = {"veryfast", "medium", "slow"};
        add(a, {"-preset", presets[level]});
    } else if (endsWith(e, "_amf")) {
        const char* presets[] = {"speed", "balanced", "quality"};
        add(a, {"-quality", presets[level]});
    }

    if (rc == "cbr") {
        add(a, {"-b:v", rate, "-maxrate", rate, "-bufsize", buf});
        if (endsWith(e, "_nvenc") || endsWith(e, "_amf")) add(a, {"-rc", "cbr"});
    } else if (endsWith(e, "_nvenc")) {
        add(a, {"-rc", "constqp", "-qp", q});
    } else if (endsWith(e, "_qsv")) {
        add(a, {"-global_quality", q});
    } else if (endsWith(e, "_amf")) {
        add(a, {"-rc", "cqp", "-qp_i", q, "-qp_p", q});
    } else {
        add(a, {rc == "crf" ? "-crf" : "-qp", q});
    }
    if (e.rfind("h264", 0) == 0 || e == "libx264") add(a, {"-profile:v", v.h264Profile});
    add(a, {"-g", to_string(v.fps * v.keyframeSec)});
}

Args common(const Job& j, bool forceCbr) {
    Args a = {"-hide_banner", "-loglevel", "warning", "-nostats", "-progress", "pipe:1", "-n"};
    const bool gdi = j.target.kind == CaptureTarget::Kind::AllMonitors;
    if (gdi)
        add(a, {"-thread_queue_size", "512", "-f", "gdigrab", "-framerate", to_string(j.video.fps),
                "-draw_mouse", j.target.cursor ? "1" : "0", "-i", "desktop"});
    for (const AudioInput& in : j.audio) {
        if (in.offsetMs != 0) add(a, {"-itsoffset", to_string(in.offsetMs / 1000.0)});
        add(a, {"-thread_queue_size", "1024", "-probesize", "32", "-analyzeduration", "0", "-f", "f32le", "-ar", to_string(j.sampleRate), "-ac",
                to_string(j.channels), "-i", in.path});
    }

    std::string graph = videoFilter(j) + "[v]";
    std::vector<std::string> labels;
    for (size_t i = 0; i < j.audio.size(); ++i) {
        const AudioInput& in = j.audio[i];
        std::string chain = "aresample=async=1";
        if (in.denoise) chain += ",afftdn";
        if (in.gate) {
            char threshold[32];
            std::snprintf(threshold, sizeof threshold, "%ddB", in.gateThresholdDb);
            chain += std::string(",agate=threshold=") + threshold;
        }
        if (in.compressor) chain += ",acompressor=threshold=-18dB:ratio=3";
        if (in.limiter) chain += ",alimiter=limit=0.95";
        const std::string label = "[a" + to_string(i) + "]";
        graph += ";[" + to_string(i + (gdi ? 1 : 0)) + ":a]" + chain + label;
        labels.push_back(label);
    }
    const bool mix = labels.size() > 1 && !j.separateTracks;
    if (mix) {
        graph += ";";
        for (const auto& l : labels) graph += l;
        graph += "amix=inputs=" + to_string(labels.size()) + ":normalize=0,alimiter=limit=0.98[mix]";
        labels = {"[mix]"};
    }
    add(a, {"-filter_complex", graph, "-map", "[v]"});
    for (const auto& l : labels) add(a, {"-map", l});
    encoderArgs(a, j, forceCbr);
    if (!labels.empty()) add(a, {"-c:a", "aac", "-b:a", to_string(j.video.audioKbps) + "k"});
    if (!mix)
        for (size_t i = 0; i < labels.size(); ++i)
            add(a, {"-metadata:s:a:" + to_string(i), "title=" + j.audio[i].title});
    return a;
}
}  // namespace

Size croppedSize(const CaptureTarget& t) {
    return {even(t.sourceWidth - t.cropLeft - t.cropRight), even(t.sourceHeight - t.cropTop - t.cropBottom)};
}

Size outputSize(const VideoConfig& v, const CaptureTarget& t) {
    const Size src = croppedSize(t);
    if (v.resolution == "original") return src;
    if (v.resolution == "custom") return {even(v.width), even(v.height)};
    const int h = std::stoi(v.resolution);  // "720p" -> 720
    return {even(static_cast<int>(static_cast<long long>(src.width) * h / src.height)), h};
}

Args recordArgs(const Job& job, const std::string& dir, int part, int splitSeconds) {
    Args a = common(job, false);
    char name[32];
    std::snprintf(name, sizeof name, "part%03d", part);
    if (splitSeconds > 0)
        add(a, {"-f", "segment", "-segment_time", to_string(splitSeconds), "-reset_timestamps", "1",
                "-segment_format", "matroska", "-force_key_frames",
                "expr:gte(t,n_forced*" + to_string(splitSeconds) + ")",
                escapePattern(dir) + "/" + name + "_%03d.mkv"});
    else
        add(a, {"-f", "matroska", dir + "/" + name + "_000.mkv"});
    return a;
}

Args replayArgs(const Job& job, const std::string& dir, int seconds) {
    Job j = job;
    j.separateTracks = false;
    j.video.keyframeSec = 1;
    Args a = common(j, true);
    std::replace(a.begin(), a.end(), std::string("-n"), std::string("-y"));  // o anel se sobrescreve
    add(a, {"-force_key_frames", "expr:gte(t,n_forced*1)", "-f", "segment", "-segment_time", "1",
            "-segment_wrap", to_string(seconds + kReplayMargin), "-segment_format", "mpegts",
            "-segment_list", dir + "/list.csv", "-segment_list_type", "csv", "-segment_list_size",
            to_string(seconds + 1), "-segment_list_flags", "live", escapePattern(dir) + "/seg%05d.ts"});
    return a;
}

Args concatArgs(const std::string& list, const std::string& output) {
    Args a = {"-hide_banner", "-loglevel", "error", "-n", "-f", "concat", "-safe", "0", "-i", list,
              "-map", "0", "-c", "copy"};
    if (endsWith(output, ".mp4") || endsWith(output, ".mov")) add(a, {"-movflags", "+faststart"});
    a.push_back(output);
    return a;
}

Args remuxArgs(const std::string& input, const std::string& output) {
    Args a = {"-hide_banner", "-loglevel", "error", "-n", "-i", input, "-map", "0", "-c", "copy"};
    if (endsWith(output, ".mp4") || endsWith(output, ".mov")) add(a, {"-movflags", "+faststart"});
    a.push_back(output);
    return a;
}

std::string concatList(const std::vector<fs::path>& files) {
    std::string out;
    for (const fs::path& f : files) {
        out += "file '";
        for (char c : f.generic_u8string()) {
            if (c == '\'') out += "'\\''";
            else out += c;
        }
        out += "'\n";
    }
    return out;
}

std::vector<fs::path> replaySegments(const fs::path& dir, int seconds) {
    std::ifstream list(dir / "list.csv");
    std::vector<fs::path> files;
    std::string line;
    int lastIndex = -1;
    while (std::getline(list, line)) {
        const std::string name = line.substr(0, line.find(','));
        if (name.rfind("seg", 0) != 0 || name.size() < 8) continue;
        lastIndex = std::atoi(name.c_str() + 3);
        files.push_back(dir / name);
    }
    if (lastIndex >= 0) {  // segmento ainda em escrita: contém o instante atual
        char next[32];
        std::snprintf(next, sizeof next, "seg%05d.ts", (lastIndex + 1) % (seconds + kReplayMargin));
        std::error_code ec;
        const auto current = dir / next;
        if (fs::exists(current, ec) && fs::file_size(current, ec) > 0 &&
            fs::last_write_time(current, ec) >= fs::last_write_time(files.back(), ec))
            files.push_back(current);
    }
    if (static_cast<int>(files.size()) > seconds) files.erase(files.begin(), files.end() - seconds);
    return files;
}

std::string formatName(const std::string& pattern, const std::string& date, const std::string& time,
                       int sequence, const std::string& custom) {
    std::string out = pattern;
    char seq[16];
    std::snprintf(seq, sizeof seq, "%03d", sequence);
    const std::pair<const char*, std::string> tokens[] = {
        {"{app}", "SantaRecorder"}, {"{data}", date}, {"{hora}", time}, {"{seq}", seq}, {"{nome}", custom}};
    for (const auto& [key, value] : tokens) {
        const std::string k = key;
        for (size_t pos = 0; (pos = out.find(k, pos)) != std::string::npos; pos += value.size())
            out.replace(pos, k.size(), value);
    }
    for (char& c : out)
        if (std::string("<>:\"/\\|?*").find(c) != std::string::npos || static_cast<unsigned char>(c) < 32) c = '_';
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    return out.empty() ? "SantaRecorder_" + date + "_" + time : out;
}

fs::path uniquePath(const fs::path& wanted) {
    std::error_code ec;
    fs::path candidate = wanted;
    for (int i = 2; fs::exists(candidate, ec); ++i) {
        candidate = wanted.parent_path() / wanted.stem();
        candidate += "_" + to_string(i);
        candidate += wanted.extension();
    }
    return candidate;
}

bool parseHotkey(const std::string& text, Hotkey& out) {
    static const std::map<std::string, unsigned> named = {
        {"SPACE", 0x20}, {"PGUP", 0x21}, {"PGDOWN", 0x22}, {"END", 0x23}, {"HOME", 0x24}, {"LEFT", 0x25},
        {"UP", 0x26}, {"RIGHT", 0x27}, {"DOWN", 0x28}, {"PRINT", 0x2C}, {"INS", 0x2D}, {"DEL", 0x2E},
        {"TAB", 0x09}, {"BACKSPACE", 0x08}, {"RETURN", 0x0D}, {"ENTER", 0x0D}, {"ESC", 0x1B},
        {"PAUSE", 0x13}, {"SCROLLLOCK", 0x91}, {",", 0xBC}, {".", 0xBE}, {"-", 0xBD}, {"=", 0xBB},
        {";", 0xBA}, {"/", 0xBF}, {"[", 0xDB}, {"]", 0xDD}};
    Hotkey k;
    int keys = 0;
    size_t start = 0;
    while (start < text.size()) {
        size_t plus = text.find('+', start);
        std::string part = text.substr(start, plus == std::string::npos ? std::string::npos : plus - start);
        start = plus == std::string::npos ? text.size() : plus + 1;
        for (char& c : part) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (++keys > 4 || part.empty()) return false;
        if (part == "CTRL") k.modifiers |= 2;
        else if (part == "ALT") k.modifiers |= 1;
        else if (part == "SHIFT") k.modifiers |= 4;
        else if (part == "META" || part == "WIN") k.modifiers |= 8;
        else {
            if (k.vk) return false;  // só uma tecla principal
            if (part.size() == 1 && std::isalnum(static_cast<unsigned char>(part[0]))) k.vk = part[0];
            else if (part.size() > 1 && part[0] == 'F' && std::isdigit(static_cast<unsigned char>(part[1]))) {
                const int n = std::atoi(part.c_str() + 1);
                if (n < 1 || n > 24) return false;
                k.vk = 0x70 + n - 1;
            } else if (named.count(part)) k.vk = named.at(part);
            else return false;
        }
    }
    if (!k.vk) return false;
    out = k;
    return true;
}
