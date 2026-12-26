// Executa o FFmpeg de verdade com fontes de teste no lugar da captura do Windows.
#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "Media.h"

namespace fs = std::filesystem;
static int failures = 0;
#define CHECK(x) \
    do { if (!(x)) { std::printf("FALHOU linha %d: %s\n", __LINE__, #x); ++failures; } } while (0)

static std::string quote(const std::string& s) {
#ifdef _WIN32
    return "\"" + s + "\"";
#else
    std::string o = "'";
    for (char c : s) o += c == '\'' ? std::string("'\\''") : std::string(1, c);
    return o + "'";
#endif
}

static bool run(const std::string& exe, const Args& args, const std::string& tail = "") {
    std::string cmd = exe;
    for (const auto& a : args) cmd += " " + quote(a);
    cmd += tail;
    return std::system(cmd.c_str()) == 0;
}

int main(int argc, char** argv) {
    const std::string ffmpeg = argc > 1 ? argv[1] : "ffmpeg";
    const fs::path dir = fs::temp_directory_path() / "santa media 100%";
    fs::remove_all(dir);
    fs::create_directories(dir / "replay");
    const std::string d = dir.generic_string();
#ifdef _WIN32
    const std::string quiet = " > NUL";
#else
    const std::string quiet = " > /dev/null";
#endif

    const std::string pcm = d + "/audio.pcm";
    { std::ofstream(pcm, std::ios::binary) << std::string(48000 * 2 * 4 * 25, '\0'); }

    Job job;
    job.target.kind = CaptureTarget::Kind::Test;
    job.target.sourceWidth = 640;
    job.target.sourceHeight = 360;
    job.video.resolution = "original";
    job.video.fps = 30;
    job.video.preset = "fast";
    job.audio = {{pcm, "Microfone", true, true, true, true, -45, 20}, {pcm, "Sistema"}};

    auto limited = [](Args a, const std::string& seconds) {
        a.insert(a.end() - 1, {"-t", seconds});
        return a;
    };

    // Duas partes (como após uma pausa), unidas sem recodificar.
    CHECK(run(ffmpeg, limited(recordArgs(job, d, 0, 0), "1"), quiet));
    job.separateTracks = true;
    job.separateTracks = false;
    CHECK(run(ffmpeg, limited(recordArgs(job, d, 1, 0), "1"), quiet));
    { std::ofstream(dir / "list.txt") << concatList({dir / "part000_000.mkv", dir / "part001_000.mkv"}); }
    CHECK(run(ffmpeg, concatArgs(d + "/list.txt", d + "/final.mp4")));
    CHECK(fs::exists(dir / "final.mp4") && fs::file_size(dir / "final.mp4") > 1000);
    const auto sizeBefore = fs::file_size(dir / "final.mp4");
    run(ffmpeg, concatArgs(d + "/list.txt", d + "/final.mp4"), " 2>&1" + quiet);
    CHECK(fs::file_size(dir / "final.mp4") == sizeBefore);  // nunca sobrescreve
    CHECK(run(ffmpeg, remuxArgs(d + "/part000_000.mkv", d + "/remux.mov")));

    // Faixas separadas e todas as variações de controle de taxa.
    job.separateTracks = true;
    job.video.rateControl = "crf";
    CHECK(run(ffmpeg, limited(recordArgs(job, d, 2, 0), "1"), quiet));
    job.video.rateControl = "cqp";
    CHECK(run(ffmpeg, limited(recordArgs(job, d, 3, 0), "1"), quiet));

    // Divisão automática.
    CHECK(run(ffmpeg, limited(recordArgs(job, d, 4, 1), "2.5"), quiet));
    CHECK(fs::exists(dir / "part004_000.mkv") && fs::exists(dir / "part004_001.mkv"));

    // Replay Buffer de 3 s rodando por 22 s: o anel dá a volta.
    job.video.rateControl = "cbr";
    const std::string rd = (dir / "replay").generic_string();
    CHECK(run(ffmpeg, limited(replayArgs(job, rd, 3), "22"), quiet));
    const auto segs = replaySegments(dir / "replay", 3);
    CHECK(segs.size() == 3);
    size_t ringFiles = 0;
    for (const auto& e : fs::directory_iterator(dir / "replay")) ringFiles += e.path().extension() == ".ts";
    CHECK(ringFiles <= 3 + kReplayMargin);
    { std::ofstream(dir / "clip.txt") << concatList(segs); }
    CHECK(run(ffmpeg, concatArgs(d + "/clip.txt", d + "/clip.mp4")));

    // Lógica pura.
    CaptureTarget t;
    t.sourceWidth = 2560; t.sourceHeight = 1440; t.cropLeft = 1;
    VideoConfig v;
    v.resolution = "720p";
    CHECK(outputSize(v, t).height == 720 && outputSize(v, t).width % 2 == 0);
    CHECK(formatName("{app}_{data}_{hora}_{seq}", "2026-12-26", "01-00-00", 7, "") ==
          "SantaRecorder_2026-12-26_01-00-00_007");
    CHECK(formatName("a/b:{nome}", "d", "h", 1, "x?") == "a_b_x_");
    CHECK(uniquePath(dir / "final.mp4").filename() == "final_2.mp4");
    Hotkey k;
    CHECK(parseHotkey("Ctrl+Shift+R", k) && k.modifiers == 6 && k.vk == 'R');
    CHECK(parseHotkey("Ctrl+Alt+Shift+F12", k) && k.vk == 0x7B);
    CHECK(!parseHotkey("Ctrl+Alt+Shift+Meta+A", k));
    CHECK(!parseHotkey("A+B", k));
    CHECK(!parseHotkey("Ctrl", k));

    fs::remove_all(dir);
    std::printf(failures ? "%d falha(s)\n" : "Todos os testes de midia passaram\n", failures);
    return failures ? 1 : 0;
}
