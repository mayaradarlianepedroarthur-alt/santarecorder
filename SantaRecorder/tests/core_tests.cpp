#include <cstdio>
#include <fstream>

#include "Profiles.h"

namespace fs = std::filesystem;
static int failures = 0;
#define CHECK(x) \
    do { if (!(x)) { std::printf("FALHOU linha %d: %s\n", __LINE__, #x); ++failures; } } while (0)

int main() {
    const fs::path dir = fs::temp_directory_path() / "santarecorder_tests";
    fs::remove_all(dir);
    const fs::path file = dir / "sub" / "settings.cfg";
    Hardware hw;

    Settings a(file);
    CHECK(a.load() == Settings::LoadResult::Missing);
    CHECK(activeProfile(a) == Profile::Normal);

    // Perfis independentes e persistentes.
    VideoConfig light = loadConfig(a, Profile::Light, hw);
    light.fps = 48;
    storeConfig(a, Profile::Light, light);
    setActiveProfile(a, Profile::Streaming);
    a.set("folder.recordings", "D:\\Vídeos=meus\ngravações");
    CHECK(a.save());

    Settings b(file);
    CHECK(b.load() == Settings::LoadResult::Loaded);
    CHECK(activeProfile(b) == Profile::Streaming);
    CHECK(loadConfig(b, Profile::Light, hw).fps == 48);
    CHECK(loadConfig(b, Profile::Normal, hw).fps == defaultConfig(Profile::Normal, hw).fps);
    CHECK(b.get("folder.recordings") == "D:\\Vídeos=meusgravações");

    // Sobrescrever um arquivo existente cria o backup.
    CHECK(b.save());
    CHECK(fs::exists(dir / "sub" / "settings.cfg.bak"));
    CHECK(!fs::exists(dir / "sub" / "settings.cfg.tmp"));

    // Arquivo truncado: recupera do backup e preserva o danificado.
    { std::ofstream(file, std::ios::trunc) << "# SantaRecorder settings v1\nprofile.act"; }
    Settings c(file);
    CHECK(c.load() == Settings::LoadResult::FromBackup);
    CHECK(activeProfile(c) == Profile::Streaming);
    CHECK(fs::exists(dir / "sub" / "settings.cfg.corrupt"));

    // Sem backup válido.
    fs::remove(dir / "sub" / "settings.cfg.bak");
    Settings d(file);
    CHECK(d.load() == Settings::LoadResult::Corrupt);

    // Valores inválidos são contidos.
    d.set("profile.custom.fps", "9999");
    d.set("profile.custom.bitrate_kbps", "abc");
    d.set("profile.custom.resolution", "999p");
    d.set("profile.custom.width", "1281");
    d.set("profile.active", "-5");
    const VideoConfig bad = loadConfig(d, Profile::Custom, hw);
    CHECK(bad.fps == 120);
    CHECK(bad.bitrateKbps == defaultConfig(Profile::Custom, hw).bitrateKbps);
    CHECK(bad.resolution == defaultConfig(Profile::Custom, hw).resolution);
    CHECK(bad.width == 1280);
    CHECK(activeProfile(d) == Profile::Light);

    // Adaptação ao hardware.
    Hardware weak{4, 6000, 2560, 1440, 60};
    Hardware strong{16, 32000, 2560, 1440, 144};
    CHECK(defaultConfig(Profile::Light, weak).fps == 30);
    CHECK(defaultConfig(Profile::Streaming, weak).resolution == "1080p");
    CHECK(defaultConfig(Profile::Streaming, strong).fps == 120);

    fs::remove_all(dir);
    std::printf(failures ? "%d falha(s)\n" : "Todos os testes passaram\n", failures);
    return failures ? 1 : 0;
}
