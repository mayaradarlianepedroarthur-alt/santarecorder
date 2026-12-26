#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QTimer>
#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeySequenceEdit>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStorageInfo>
#include <QUrl>

#include "MainWindow.h"
#include "Media.h"

namespace {
class SortItem : public QTableWidgetItem {
public:
    SortItem(const QString& text, qint64 order) : QTableWidgetItem(text) { setData(Qt::UserRole + 1, order); }
    bool operator<(const QTableWidgetItem& o) const override {
        return data(Qt::UserRole + 1).toLongLong() < o.data(Qt::UserRole + 1).toLongLong();
    }
};
QLabel* note(QVBoxLayout* v, const QString& text) {
    auto* l = new QLabel(text);
    l->setWordWrap(true);
    v->addWidget(l);
    return l;
}
void open(const QString& path) { QDesktopServices::openUrl(QUrl::fromLocalFile(path)); }
}  // namespace

QWidget* MainWindow::buildPage(int index) {
    auto* page = new QWidget;
    auto* v = new QVBoxLayout(page);
    v->setContentsMargins(24, 20, 24, 20);
    auto* title = new QLabel(nav_->item(index)->text());
    title->setObjectName("title");
    v->addWidget(title);
    using Builder = void (MainWindow::*)(QVBoxLayout*);
    const Builder builders[] = {&MainWindow::homePage,        &MainWindow::recordingPage, &MainWindow::capturePage,
                                &MainWindow::audioPage,       &MainWindow::replayPage,    &MainWindow::keybindsPage,
                                &MainWindow::appearancePage,  &MainWindow::performancePage,
                                &MainWindow::libraryPage,     &MainWindow::streamingPage, &MainWindow::generalPage};
    if (index >= 0 && index < 11) (this->*builders[index])(v);
    if (index != 8) v->addStretch();
    return page;
}

QFormLayout* MainWindow::group(QVBoxLayout* v, const QString& title) {
    auto* box = new QGroupBox(title);
    auto* f = new QFormLayout(box);
    f->setVerticalSpacing(8);
    v->addWidget(box);
    return f;
}

QPushButton* MainWindow::button(QLayout* l, const QString& text, std::function<void()> fn) {
    auto* b = new QPushButton(text);
    connect(b, &QPushButton::clicked, this, [fn] { fn(); });
    l->addWidget(b);
    return b;
}

QComboBox* MainWindow::combo(QFormLayout* f, const QString& label, const std::string& key, const QString& fallback,
                             const Options& options, std::function<void()> then) {
    auto* c = new QComboBox;
    for (const auto& o : options) c->addItem(o.first, o.second);
    const int i = c->findData(app_.get(key.c_str(), fallback));
    c->setCurrentIndex(i < 0 ? 0 : i);
    connect(c, &QComboBox::activated, this, [this, c, key, then] {
        app_.set(key, c->currentData().toString());
        if (then) then();
    });
    f->addRow(label, c);
    return c;
}

void MainWindow::check(QFormLayout* f, const QString& label, const std::string& key, bool fallback,
                       std::function<void()> then) {
    auto* c = new QCheckBox(label);
    c->setChecked(app_.num(key.c_str(), fallback ? 1 : 0, 0, 1) == 1);
    connect(c, &QCheckBox::toggled, this, [this, key, then](bool on) {
        app_.set(key, on ? "1" : "0");
        if (then) then();
    });
    f->addRow(c);
}

void MainWindow::number(QFormLayout* f, const QString& label, const std::string& key, int fallback, int min, int max,
                        std::function<void()> then) {
    auto* s = new QSpinBox;
    s->setRange(min, max);
    s->setValue(app_.num(key.c_str(), fallback, min, max));
    connect(s, &QSpinBox::valueChanged, this, [this, key, then](int value) {
        app_.set(key, QString::number(value));
        if (then) then();
    });
    f->addRow(label, s);
}

void MainWindow::folderRow(QFormLayout* f, const QString& label, const QString& kind) {
    auto* box = new QWidget;
    auto* v = new QVBoxLayout(box);
    v->setContentsMargins(0, 0, 0, 0);
    const QString current = app_.folder(kind);
    const QString status = !QDir(current).exists() ? "  (ainda não existe ou unidade desconectada)" : "";
    auto* path = new QLabel(QDir::toNativeSeparators(current) + status);
    path->setWordWrap(true);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(path);
    auto* row = new QHBoxLayout;
    v->addLayout(row);
    button(row, "Escolher " + label.toLower(), [this, kind, current] {
        const QString dir = QFileDialog::getExistingDirectory(this, "Escolher pasta", current);
        if (dir.isEmpty()) return;
        QTemporaryFile probe(dir + "/.santa_probe_XXXXXX");
        if (!probe.open()) { QMessageBox::warning(this, "Sem permissão", "Não é possível escrever nessa pasta."); return; }
        app_.set("folder." + kind.toStdString(), dir);
        refresh();
    });
    button(row, "Abrir", [current] { QDir().mkpath(current); open(current); });
    button(row, "Restaurar padrão", [this, kind] {
        app_.set("folder." + kind.toStdString(), QString());
        refresh();
    });
    row->addStretch();
    f->addRow(label, box);
}

QLabel* MainWindow::stat(QFormLayout* f, const QString& label, const char* id) {
    auto* l = new QLabel("—");
    labels_[id] = l;
    f->addRow(label, l);
    return l;
}

void MainWindow::meter(QFormLayout* f, const QString& label, AudioSource& source) {
    auto* bar = new QProgressBar;
    bar->setRange(0, 100);
    bar->setTextVisible(false);
    bars_.append({bar, &source});
    f->addRow(label, bar);
}

void MainWindow::homePage(QVBoxLayout* v) {
    auto* f = group(v, "Gravação");
    auto* state = stat(f, "Estado", "state");
    state->setObjectName("rec");
    stat(f, "Duração", "time");
    auto* profile = new QComboBox;
    profile->addItems({"Modo Leve", "Modo Normal (recomendado)", "Modo Streaming (qualidade)", "Modo Personalizado"});
    profile->setCurrentIndex(int(activeProfile(app_.settings)));
    connect(profile, &QComboBox::activated, this, [this](int i) {
        setActiveProfile(app_.settings, Profile(i));
        app_.save();
        refresh();
    });
    f->addRow("Perfil", profile);
    auto* row = new QHBoxLayout;
    const auto s = recorder_.state();
    button(row, "● Iniciar", [this] { perform("start"); })->setEnabled(s == Recorder::State::Idle);
    if (s == Recorder::State::Paused) button(row, "▶ Continuar", [this] { perform("resume"); });
    else button(row, "❚❚ Pausar", [this] { perform("pause"); })->setEnabled(s == Recorder::State::Recording);
    button(row, "■ Parar", [this] { perform("stop"); })
        ->setEnabled(s == Recorder::State::Recording || s == Recorder::State::Paused);
    button(row, "Salvar clipe", [this] { perform("clip"); })->setEnabled(recorder_.replayActive());
    f->addRow(row);

    auto* m = group(v, "Indicadores");
    const std::pair<const char*, const char*> items[] = {
        {"FPS", "fps"}, {"Resolução", "resolution"}, {"Bitrate", "bitrate"}, {"CPU", "cpu"},
        {"GPU (3D)", "gpu"}, {"RAM", "ram"}, {"Microfone", "mic"}, {"Áudio do sistema", "system"},
        {"Disco", "disk"}, {"Replay Buffer", "replay"}};
    for (const auto& [label, id] : items) stat(m, label, id);

    auto* p = group(v, "Pré-visualização");
    const bool on = app_.config().preview;
    auto* row2 = new QHBoxLayout;
    button(row2, on ? "Desativar" : "Ativar", [this, on] { perform(on ? "preview_hide" : "preview_show"); });
    button(row2, "Maximizar", [this] { openPreviewWindow(false); });
    button(row2, "Tela cheia", [this] { openPreviewWindow(true); });
    f = p;
    f->addRow(row2);
    if (on) {
        auto* label = new QLabel;
        label->setAlignment(Qt::AlignCenter);
        label->setMinimumSize(320, 180);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        label->setFixedHeight(300);
        previewLabel_ = label;
        f->addRow(label);
        f->addRow("Fonte", new QLabel(app_.get("capture.mode", "monitor") == "window"
                                          ? app_.get("capture.window.title")
                                          : app_.get("capture.mode", "monitor")));
    }
}

void MainWindow::recordingPage(QVBoxLayout* v) {
    const Profile p = activeProfile(app_.settings);
    note(v, "Editando o perfil ativo. Cada perfil guarda as próprias configurações. "
            "Mudanças valem a partir da próxima gravação.");
    const VideoConfig c = app_.config();
    auto save = [this, p](std::function<void(VideoConfig&)> change) {
        VideoConfig cfg = loadConfig(app_.settings, p, app_.hw);
        change(cfg);
        storeConfig(app_.settings, p, cfg);
        app_.save();
    };
    auto pick = [this, save](QFormLayout* f, const QString& label, const Options& options, const QString& current,
                             std::function<void(VideoConfig&, const QString&)> change) {
        auto* box = new QComboBox;
        for (const auto& o : options) box->addItem(o.first, o.second);
        box->setCurrentIndex(std::max(0, box->findData(current)));
        connect(box, &QComboBox::activated, this, [box, save, change] {
            const QString value = box->currentData().toString();
            save([&](VideoConfig& cfg) { change(cfg, value); });
        });
        f->addRow(label, box);
    };
    auto spin = [this, save](QFormLayout* f, const QString& label, int value, int min, int max,
                             std::function<void(VideoConfig&, int)> change) {
        auto* s = new QSpinBox;
        s->setRange(min, max);
        s->setValue(value);
        connect(s, &QSpinBox::valueChanged, this, [save, change](int n) {
            save([&](VideoConfig& cfg) { change(cfg, n); });
        });
        f->addRow(label, s);
    };
    auto str = [](const std::string& s) { return QString::fromStdString(s); };

    auto* f = group(v, "Vídeo");
    pick(f, "Resolução",
         {{"Original da tela", "original"}, {"480p", "480p"}, {"720p", "720p"}, {"1080p", "1080p"},
          {"1440p", "1440p"}, {"2160p (4K)", "2160p"}, {"Personalizada", "custom"}},
         str(c.resolution), [](VideoConfig& x, const QString& s) { x.resolution = s.toStdString(); });
    spin(f, "Largura personalizada", c.width, 128, 7680, [](VideoConfig& x, int n) { x.width = n; });
    spin(f, "Altura personalizada", c.height, 128, 4320, [](VideoConfig& x, int n) { x.height = n; });
    Options rates;
    for (int r : {24, 30, 48, 60, 90, 120}) rates.append({QString("%1 FPS").arg(r), QString::number(r)});
    pick(f, "FPS", rates, QString::number(c.fps), [](VideoConfig& x, const QString& s) { x.fps = s.toInt(); });
    pick(f, "Algoritmo de escala", {{"Bilinear", "bilinear"}, {"Bicúbico", "bicubic"}, {"Ponto", "point"}},
         str(c.scaler), [](VideoConfig& x, const QString& s) { x.scaler = s.toStdString(); });
    pick(f, "Formato", {{"MKV", "mkv"}, {"MP4", "mp4"}, {"MOV", "mov"}}, str(c.container),
         [](VideoConfig& x, const QString& s) { x.container = s.toStdString(); });

    f = group(v, "Codificação");
    Options enc = {{"Automático", "auto"}, {"Somente hardware", "hardware"}, {"Software (x264)", "software"}};
    for (const QString& e : recorder_.encoders()) enc.append({e, e});
    pick(f, "Codificador", enc, str(c.encoder), [](VideoConfig& x, const QString& s) { x.encoder = s.toStdString(); });
    pick(f, "Controle de taxa", {{"Bitrate constante (CBR)", "cbr"}, {"CQP (qualidade)", "cqp"}, {"CRF (software)", "crf"}},
         str(c.rateControl), [](VideoConfig& x, const QString& s) { x.rateControl = s.toStdString(); });
    spin(f, "Bitrate (kbps)", c.bitrateKbps, 500, 150000, [](VideoConfig& x, int n) { x.bitrateKbps = n; });
    spin(f, "Qualidade CQP/CRF (menor = melhor)", c.quality, 0, 51, [](VideoConfig& x, int n) { x.quality = n; });
    pick(f, "Preset de velocidade", {{"Rápido", "fast"}, {"Equilibrado", "balanced"}, {"Qualidade", "quality"}},
         str(c.preset), [](VideoConfig& x, const QString& s) { x.preset = s.toStdString(); });
    pick(f, "Perfil H.264", {{"High", "high"}, {"Main", "main"}, {"Baseline", "baseline"}}, str(c.h264Profile),
         [](VideoConfig& x, const QString& s) { x.h264Profile = s.toStdString(); });
    spin(f, "Intervalo de keyframes (s)", c.keyframeSec, 1, 10, [](VideoConfig& x, int n) { x.keyframeSec = n; });
    spin(f, "Bitrate de áudio (kbps)", c.audioKbps, 64, 320, [](VideoConfig& x, int n) { x.audioKbps = n; });

    f = group(v, "Arquivos");
    number(f, "Dividir a cada (minutos, 0 = não)", "storage.split_min", 0, 0, 600);
    auto* row = new QHBoxLayout;
    button(row, "Restaurar padrão deste perfil", [this, p] {
        storeConfig(app_.settings, p, defaultConfig(p, app_.hw));
        app_.save();
        refresh();
    });
    button(row, "Converter MKV para MP4 (sem recodificar)…", [this] {
        const QString in = QFileDialog::getOpenFileName(this, "MKV", app_.folder("recordings"), "Matroska (*.mkv)");
        if (in.isEmpty()) return;
        const QString out = fromPath(uniquePath(toPath(in.left(in.size() - 4) + ".mp4")));
        QStringList args;
        for (const auto& a : remuxArgs(in.toStdString(), out.toStdString())) args << QString::fromStdString(a);
        auto* proc = new QProcess(this);
        connect(proc, &QProcess::finished, this, [this, proc, out](int code) {
            if (code == 0) QMessageBox::information(this, "Conversão concluída", out);
            else QMessageBox::warning(this, "Falha", QString::fromUtf8(proc->readAllStandardError()));
            proc->deleteLater();
        });
        proc->start(Recorder::ffmpeg(), args);
    });
    row->addStretch();
    f->addRow(row);
}

void MainWindow::capturePage(QVBoxLayout* v) {
    auto* f = group(v, "O que gravar");
    combo(f, "Fonte", "capture.mode", "monitor",
          {{"Monitor", "monitor"}, {"Janela específica", "window"}, {"Todos os monitores", "all"},
           {"Região personalizada", "region"}}, [this] { refresh(); });
    const QString mode = app_.get("capture.mode", "monitor");
    if (mode == "monitor" || mode == "region") {
        Options list = {{"Monitor principal", ""}};
        int i = 1;
        for (const auto& m : monitors())
            list.append({QString("Monitor %1 — %2×%3%4").arg(i++).arg(m.rect.width()).arg(m.rect.height())
                             .arg(m.primary ? " (principal)" : ""), m.name});
        combo(f, "Monitor", "capture.monitor", "", list);
    }
    if (mode == "window") {
        auto* box = new QComboBox;
        const auto all = windows();
        box->addItem("Selecione uma janela…");
        for (const auto& w : all) box->addItem(w.title + "  [" + w.exe + "]");
        for (int i = 0; i < all.size(); ++i)
            if (all[i].title == app_.get("capture.window.title") && all[i].exe == app_.get("capture.window.exe"))
                box->setCurrentIndex(i + 1);
        connect(box, &QComboBox::activated, this, [this, all](int i) {
            if (i <= 0 || i > all.size()) return;
            app_.set("capture.window.title", all[i - 1].title);
            app_.set("capture.window.exe", all[i - 1].exe);
            refresh();
        });
        f->addRow("Janela", box);
        f->addRow("Selecionada", new QLabel(app_.get("capture.window.title", "nenhuma")));
        auto* row = new QHBoxLayout;
        button(row, "Atualizar lista", [this] { refresh(); });
        row->addStretch();
        f->addRow(row);
    }
    check(f, "Mostrar o cursor", "capture.cursor", true);
    if (mode == "region") {
        auto* g = group(v, "Região (pixels do monitor)");
        number(g, "Posição X", "capture.region.x", 0, 0, 7680);
        number(g, "Posição Y", "capture.region.y", 0, 0, 4320);
        number(g, "Largura", "capture.region.w", 1280, 128, 7680);
        number(g, "Altura", "capture.region.h", 720, 128, 4320);
        auto* row = new QHBoxLayout;
        auto monitorRect = [this] {
            QRect r = virtualScreen();
            for (const auto& m : monitors()) {
                const QString name = app_.get("capture.monitor");
                if (name.isEmpty() ? m.primary : m.name == name) r = m.rect;
            }
            return r;
        };
        button(row, "Selecionar na tela", [this, monitorRect] {
            QRect r;
            if (!selectRegion(monitorRect(), r)) return;
            app_.set("capture.region.x", QString::number(r.x()));
            app_.set("capture.region.y", QString::number(r.y()));
            app_.set("capture.region.w", QString::number(r.width()));
            app_.set("capture.region.h", QString::number(r.height()));
            refresh();
        });
        button(row, "Centralizar", [this, monitorRect] {
            const QRect m = monitorRect();
            app_.set("capture.region.x", QString::number(std::max(0, (m.width() - app_.num("capture.region.w", 1280, 128, 7680)) / 2)));
            app_.set("capture.region.y", QString::number(std::max(0, (m.height() - app_.num("capture.region.h", 720, 128, 4320)) / 2)));
            refresh();
        });
        row->addStretch();
        g->addRow(row);
    }
    if (mode == "window" || mode == "monitor") {
        auto* g = group(v, "Cortar bordas (pixels)");
        number(g, "Esquerda", "capture.crop.left", 0, 0, 4000);
        number(g, "Topo", "capture.crop.top", 0, 0, 4000);
        number(g, "Direita", "capture.crop.right", 0, 0, 4000);
        number(g, "Base", "capture.crop.bottom", 0, 0, 4000);
    }
    note(v, "A proporção é sempre mantida ao redimensionar. Efeitos de clique no cursor não são suportados.");

    auto* s = group(v, "Screenshots");
    combo(s, "Capturar", "shot.source", "monitor",
          {{"Monitor selecionado", "monitor"}, {"Tela inteira (todos)", "all"}, {"Região", "region"}});
    combo(s, "Formato", "shot.format", "png", {{"PNG", "png"}, {"JPEG", "jpg"}});
    check(s, "Abrir a imagem após capturar", "shot.open", false);
    folderRow(s, "Pasta de screenshots", "screenshots");
    auto* row = new QHBoxLayout;
    button(row, "Capturar agora", [this] { takeScreenshot(false); });
    button(row, "Capturar região", [this] { takeScreenshot(true); });
    row->addStretch();
    s->addRow(row);
}

void MainWindow::audioPage(QVBoxLayout* v) {
    auto levels = [this] { recorder_.applyAudioLevels(); };
    auto restart = [this] { recorder_.restartAudio(); };
    auto devices = [](bool input) {
        Options o = {{"Padrão do Windows", ""}};
        for (const auto& d : audioDevices(input)) o.append({d.name, d.id});
        return o;
    };
    note(v, "Mixer: os medidores mostram o nível real de cada fonte. Silenciar e volume valem na hora; "
            "ativar fontes, filtros e sincronização valem na próxima gravação.");
    struct Source { const char* prefix; const char* title; AudioSource* source; bool input; };
    for (const Source& s : {Source{"audio.mic.", "Microfone", &recorder_.mic, true},
                            Source{"audio.system.", "Áudio do sistema", &recorder_.system, false}}) {
        const std::string p = s.prefix;
        auto* f = group(v, s.title);
        check(f, "Incluir na gravação", p + "enabled", true);
        combo(f, s.input ? "Dispositivo de entrada" : "Dispositivo de saída", p + "device", "", devices(s.input), restart);
        meter(f, "Nível", *s.source);
        auto* slider = new QSlider(Qt::Horizontal);
        slider->setRange(0, 100);
        slider->setValue(app_.settings.getInt(p + "volume", 100, 0, 100));
        connect(slider, &QSlider::valueChanged, this, [this, p, levels](int n) {
            app_.set(p + "volume", QString::number(n));
            levels();
        });
        f->addRow("Volume", slider);
        number(f, "Ganho (dB)", p + "gain_db", 0, -20, 30, levels);
        check(f, "Silenciar", p + "muted", false, levels);
        check(f, "Supressão de ruído", p + "denoise", false);
        check(f, "Gate de ruído", p + "gate", false);
        number(f, "Sensibilidade do gate (dB)", p + "gate_db", -45, -80, -10);
        check(f, "Compressor", p + "compressor", false);
        check(f, "Limitador", p + "limiter", false);
        number(f, "Sincronização (ms, + atrasa o áudio)", p + "offset_ms", 0, -2000, 2000);
        if (s.input) check(f, "Ouvir o microfone (use fones)", p + "monitor", false, levels);
    }
    auto* f = group(v, "Formato");
    combo(f, "Taxa de amostragem", "audio.rate", "48000", {{"48000 Hz", "48000"}, {"44100 Hz", "44100"}}, restart);
    combo(f, "Canais", "audio.channels", "2", {{"Estéreo", "2"}, {"Mono", "1"}}, restart);
    check(f, "Gravar microfone e sistema em faixas separadas", "audio.separate", false);
    auto* row = new QHBoxLayout;
    button(row, "Tocar som de teste", [] { MessageBeep(MB_OK); });
    button(row, "Atualizar dispositivos", [this] { recorder_.restartAudio(); refresh(); });
    row->addStretch();
    f->addRow(row);
    note(v, "Captura do áudio de um único aplicativo: ainda não implementada.");
}

void MainWindow::replayPage(QVBoxLayout* v) {
    note(v, "Guarda apenas os últimos segundos, em um anel de arquivos no disco (a RAM não cresce com a duração). "
            "Enquanto ativo, usa o codificador continuamente.");
    auto restart = [this] {
        if (recorder_.replayActive()) { recorder_.stopReplay(); recorder_.startReplay(); }
    };
    auto* f = group(v, "Replay Buffer");
    check(f, "Ativar Replay Buffer", "replay.enabled", false, [this] {
        if (app_.num("replay.enabled", 0, 0, 1)) recorder_.startReplay();
        else recorder_.stopReplay();
    });
    stat(f, "Estado", "replay");
    combo(f, "Duração", "replay.seconds", "30",
          {{"15 segundos", "15"}, {"30 segundos", "30"}, {"60 segundos", "60"}, {"120 segundos", "120"},
           {"300 segundos", "300"}}, [this, restart] { restart(); refresh(); });
    number(f, "Duração personalizada (s)", "replay.seconds", 30, 5, 3600);
    combo(f, "Resolução", "replay.resolution", "",
          {{"Do perfil", ""}, {"720p", "720p"}, {"1080p", "1080p"}, {"1440p", "1440p"}, {"Original", "original"}});
    combo(f, "FPS", "replay.fps", "0", {{"Do perfil", "0"}, {"30", "30"}, {"60", "60"}, {"120", "120"}});
    number(f, "Qualidade: bitrate kbps (0 = do perfil)", "replay.bitrate_kbps", 0, 0, 150000);
    number(f, "Limite de disco do buffer (MB)", "replay.limit_mb", 4096, 200, 200000);
    folderRow(f, "Pasta de clipes", "clips");
    auto* row = new QHBoxLayout;
    button(row, "Aplicar e reiniciar", [restart] { restart(); });
    button(row, "Salvar clipe agora", [this] { recorder_.saveReplay(); });
    row->addStretch();
    f->addRow(row);
}

void MainWindow::keybindsPage(QVBoxLayout* v) {
    note(v, "Clique no campo e pressione a combinação: até 3 modificadores (Ctrl, Alt, Shift, Win) + 1 tecla.");
    for (const QString& e : hotkeyErrors_) note(v, "⚠ " + e);
    auto* f = group(v, "Atalhos globais");
    for (int i = 0; i < kActionCount; ++i) {
        const std::string key = std::string("hotkey.") + kActions[i].id;
        auto* row = new QHBoxLayout;
        auto* edit = new QKeySequenceEdit(QKeySequence(app_.get(key.c_str(), kActions[i].key), QKeySequence::PortableText));
        edit->setMaximumSequenceLength(1);
        connect(edit, &QKeySequenceEdit::editingFinished, this, [this, edit, key] {
            const QString text = edit->keySequence().toString(QKeySequence::PortableText);
            if (text == app_.get(key.c_str(), "\x01")) return;
            app_.set(key, text);
            registerHotkeys();
            refresh();
        });
        row->addWidget(edit);
        button(row, "Apagar", [this, key] {
            app_.set(key, QString());
            registerHotkeys();
            refresh();
        });
        f->addRow(kActions[i].label, row);
    }
    auto* row = new QHBoxLayout;
    button(row, "Restaurar atalhos padrão", [this] {
        for (int i = 0; i < kActionCount; ++i)
            app_.settings.set(std::string("hotkey.") + kActions[i].id, kActions[i].key);
        app_.save();
        registerHotkeys();
        refresh();
    });
    row->addStretch();
    v->addLayout(row);
}

void MainWindow::appearancePage(QVBoxLayout* v) {
    auto clearColors = [this](const QString& base) {
        app_.settings.set("theme.base", base.toStdString());
        for (int i = 0; i < kColorCount; ++i) app_.settings.set(std::string("theme.color.") + kColors[i].id, "");
        app_.save();
        applyTheme();
        refresh();
    };
    auto* f = group(v, "Tema");
    auto* row = new QHBoxLayout;
    button(row, "Escuro", [clearColors] { clearColors("dark"); });
    button(row, "Claro", [clearColors] { clearColors("light"); });
    button(row, "Restaurar original", [clearColors] { clearColors("dark"); });
    button(row, "Salvar tema…", [this] {
        const QString file = QFileDialog::getSaveFileName(this, "Salvar tema", app_.dataDir, "Tema (*.santatheme)");
        if (file.isEmpty()) return;
        Settings theme(toPath(file));
        theme.set("theme.base", app_.settings.get("theme.base", "dark"));
        for (int i = 0; i < kColorCount; ++i) {
            const std::string k = std::string("theme.color.") + kColors[i].id;
            theme.set(k, app_.settings.get(k));
        }
        if (!theme.save()) QMessageBox::warning(this, "Tema", "Não foi possível salvar.");
    });
    button(row, "Carregar tema…", [this] {
        const QString file = QFileDialog::getOpenFileName(this, "Carregar tema", app_.dataDir, "Tema (*.santatheme)");
        if (file.isEmpty()) return;
        Settings theme(toPath(file));
        if (theme.load() != Settings::LoadResult::Loaded) { QMessageBox::warning(this, "Tema", "Arquivo inválido."); return; }
        app_.settings.set("theme.base", theme.get("theme.base", "dark"));
        for (int i = 0; i < kColorCount; ++i) {
            const std::string k = std::string("theme.color.") + kColors[i].id;
            app_.settings.set(k, theme.get(k));
        }
        app_.save();
        applyTheme();
        refresh();
    });
    f->addRow(row);
    auto* colors = group(v, "Cores (paleta completa, HEX e RGB)");
    const bool light = app_.get("theme.base", "dark") == "light";
    for (int i = 0; i < kColorCount; ++i) {
        const std::string key = std::string("theme.color.") + kColors[i].id;
        QString current = app_.get(key.c_str());
        if (current.isEmpty()) current = light ? kColors[i].light : kColors[i].dark;
        auto* b = new QPushButton(current);
        b->setStyleSheet(QString("background:%1; color:%2;").arg(current,
                         QColor(current).lightness() > 128 ? "black" : "white"));
        connect(b, &QPushButton::clicked, this, [this, key, current] {
            const QColor c = QColorDialog::getColor(QColor(current), this, "Escolher cor");
            if (!c.isValid()) return;
            app_.set(key, c.name());
            applyTheme();
            refresh();
        });
        colors->addRow(kColors[i].label, b);
    }
}

void MainWindow::performancePage(QVBoxLayout* v) {
    auto* f = group(v, "Tempo real");
    const std::pair<const char*, const char*> items[] = {
        {"CPU", "cpu"}, {"GPU (3D)", "gpu"}, {"RAM", "ram"}, {"FPS do codificador", "fps"},
        {"Bitrate", "bitrate"}, {"Quadros descartados", "dropped"}, {"Codificador", "encoder"},
        {"Espaço disponível", "disk"}, {"Replay Buffer", "replay"}};
    for (const auto& [label, id] : items) stat(f, label, id);
    auto* h = group(v, "Hardware detectado");
    h->addRow("Processadores lógicos", new QLabel(QString::number(app_.hw.logicalCores)));
    h->addRow("Memória", new QLabel(QString("%1 MB").arg(app_.hw.ramMb)));
    h->addRow("Tela principal", new QLabel(QString("%1×%2 a %3 Hz").arg(app_.hw.screenWidth)
                                               .arg(app_.hw.screenHeight).arg(app_.hw.refreshHz)));
    auto* e = new QLabel(recorder_.encoders().join(", "));
    e->setWordWrap(true);
    h->addRow("Codificadores que funcionam", e);
    note(v, "Toda gravação consome recursos; o impacto em jogos varia conforme o computador.");
}

void MainWindow::libraryPage(QVBoxLayout* v) {
    auto* row = new QHBoxLayout;
    auto* search = new QLineEdit;
    search->setPlaceholderText("Pesquisar…");
    search_ = search;
    auto* filter = new QComboBox;
    filter->addItems({"Tudo", "Gravações", "Clipes"});
    filter_ = filter;
    row->addWidget(search, 1);
    row->addWidget(filter);
    button(row, "Atualizar", [this] { fillLibrary(); });
    v->addLayout(row);

    auto* table = new QTableWidget(0, 9);
    table_ = table;
    table->setHorizontalHeaderLabels({"", "Nome", "Tipo", "Duração", "Resolução", "FPS", "Tamanho", "Criado em", "Local"});
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setIconSize(QSize(96, 54));
    table->verticalHeader()->setDefaultSectionSize(58);
    table->verticalHeader()->hide();
    table->setColumnWidth(0, 104);
    table->setColumnWidth(1, 260);
    table->setSortingEnabled(true);
    v->addWidget(table, 1);
    connect(search, &QLineEdit::textChanged, this, [this] { fillLibrary(); });
    connect(filter, &QComboBox::activated, this, [this] { fillLibrary(); });

    auto selected = [table]() -> QString {
        const int r = table->currentRow();
        return r < 0 || !table->item(r, 1) ? QString() : table->item(r, 1)->data(Qt::UserRole).toString();
    };
    connect(table, &QTableWidget::cellDoubleClicked, this, [selected] { open(selected()); });
    auto* actions = new QHBoxLayout;
    button(actions, "Reproduzir / abrir", [selected] { if (!selected().isEmpty()) open(selected()); });
    button(actions, "Abrir pasta", [this, selected] {
        open(selected().isEmpty() ? app_.folder("recordings") : QFileInfo(selected()).absolutePath());
    });
    button(actions, "Renomear", [this, selected] {
        const QFileInfo f(selected());
        if (selected().isEmpty()) return;
        bool ok = false;
        const QString name = QInputDialog::getText(this, "Renomear", "Novo nome:", QLineEdit::Normal,
                                                   f.completeBaseName(), &ok);
        if (!ok || name.isEmpty()) return;
        const QString safe = QString::fromStdString(formatName(name.toStdString(), "", "", 0, ""));
        // QFile::rename nunca sobrescreve um arquivo existente.
        if (!QFile::rename(f.absoluteFilePath(), f.absolutePath() + "/" + safe + "." + f.suffix()))
            QMessageBox::warning(this, "Renomear", "Não foi possível (já existe um arquivo com esse nome?).");
        fillLibrary();
    });
    button(actions, "Excluir", [this, selected] {
        const QString path = selected();
        if (path.isEmpty()) return;
        if (QMessageBox::question(this, "Excluir", "Enviar para a Lixeira?\n" + path) != QMessageBox::Yes) return;
        if (!QFile::moveToTrash(path)) QMessageBox::warning(this, "Excluir", "Não foi possível mover para a Lixeira.");
        fillLibrary();
    });
    actions->addStretch();
    v->addLayout(actions);

    auto* box = new QVBoxLayout;
    v->addLayout(box);
    auto* f = group(box, "Pastas de armazenamento");
    folderRow(f, "Pasta de gravações", "recordings");
    folderRow(f, "Pasta de clipes", "clips");
    folderRow(f, "Pasta temporária", "temp");
    number(f, "Limite de armazenamento (GB, 0 = sem limite)", "storage.limit_gb", 0, 0, 100000);
    number(f, "Avisar quando restar menos de (GB)", "storage.warn_gb", 5, 1, 1000);
    auto nameRow = [this, f](const QString& label, const char* key, const QString& fallback) {
        auto* edit = new QLineEdit(app_.get(key, fallback));
        connect(edit, &QLineEdit::editingFinished, this, [this, edit, key] { app_.set(key, edit->text()); });
        f->addRow(label, edit);
    };
    nameRow("Nome das gravações", "names.recording", "{app}_{data}_{hora}");
    nameRow("Nome dos clipes", "names.clip", "SantaClip_{data}_{hora}");
    nameRow("Nome personalizado {nome}", "names.custom", "");
    f->addRow(new QLabel("Campos: {app} {data} {hora} {seq} {nome}"));
    fillLibrary();
}

void MainWindow::fillLibrary() {
    if (!table_) return;
    table_->setSortingEnabled(false);
    table_->setRowCount(0);
    probeQueue_.clear();
    const QString recordings = app_.folder("recordings"), clips = app_.folder("clips");
    QList<QPair<QString, QString>> folders = {{recordings, "Gravação"}};
    if (QDir(clips) != QDir(recordings)) folders.append({clips, "Clipe"});
    for (const auto& [dir, kind] : folders) {
        if (filter_ && filter_->currentIndex() == 1 && kind != "Gravação") continue;
        if (filter_ && filter_->currentIndex() == 2 && kind != "Clipe") continue;
        for (const QFileInfo& f : QDir(dir).entryInfoList({"*.mp4", "*.mkv", "*.mov"}, QDir::Files, QDir::Time)) {
            if (search_ && !f.fileName().contains(search_->text(), Qt::CaseInsensitive)) continue;
            const int r = table_->rowCount();
            table_->insertRow(r);
            const QString path = f.absoluteFilePath();
            const qint64 created = (f.birthTime().isValid() ? f.birthTime() : f.lastModified()).toSecsSinceEpoch();
            auto* name = new QTableWidgetItem(f.fileName());
            name->setData(Qt::UserRole, path);
            table_->setItem(r, 0, new QTableWidgetItem);
            table_->setItem(r, 1, name);
            table_->setItem(r, 2, new QTableWidgetItem(kind));
            for (int c = 3; c <= 5; ++c) table_->setItem(r, c, new QTableWidgetItem("…"));
            table_->setItem(r, 6, new SortItem(QString("%1 MB").arg(f.size() / 1048576.0, 0, 'f', 1), f.size()));
            table_->setItem(r, 7, new SortItem(QDateTime::fromSecsSinceEpoch(created).toString("dd/MM/yyyy HH:mm"), created));
            table_->setItem(r, 8, new QTableWidgetItem(QDir::toNativeSeparators(f.absolutePath())));
            probeQueue_ << path;
        }
    }
    table_->setSortingEnabled(true);
    probeNext();
}

// Lê duração/resolução/FPS e miniatura de um arquivo por vez, sem travar a janela.
void MainWindow::probeNext() {
    if (probing_ || probeQueue_.isEmpty() || !table_) return;
    const QString path = probeQueue_.takeFirst();
    const QString thumbs = app_.dataDir + "/miniaturas";
    QDir().mkpath(thumbs);
    const QString thumb = thumbs + "/" + QString::number(qHash(path + QString::number(QFileInfo(path).size()))) + ".jpg";
    auto apply = [this, path, thumb] {
        if (!table_) return;
        const QStringList info = mediaInfo_.value(path);
        table_->setSortingEnabled(false);
        for (int r = 0; r < table_->rowCount(); ++r)
            if (table_->item(r, 1)->data(Qt::UserRole).toString() == path) {
                for (int c = 0; c < 3 && c < info.size(); ++c) table_->item(r, 3 + c)->setText(info[c]);
                if (QFile::exists(thumb)) table_->item(r, 0)->setIcon(QIcon(thumb));
            }
        table_->setSortingEnabled(true);
    };
    if (mediaInfo_.contains(path) || Recorder::ffprobe().isEmpty()) {
        apply();
        QTimer::singleShot(0, this, [this] { probeNext(); });
        return;
    }
    probing_ = true;
    auto* probe = new QProcess(this);
    connect(probe, &QProcess::finished, this, [this, probe, path, thumb, apply] {
        QHash<QString, QString> values;
        for (const QString& line : QString::fromUtf8(probe->readAllStandardOutput()).split('\n')) {
            const QStringList kv = line.trimmed().split('=');
            if (kv.size() == 2) values[kv[0]] = kv[1];
        }
        probe->deleteLater();
        const int s = int(values.value("duration").toDouble());
        const QStringList rate = values.value("avg_frame_rate").split('/');
        const double fps = rate.size() == 2 && rate[1].toDouble() > 0 ? rate[0].toDouble() / rate[1].toDouble() : 0;
        mediaInfo_[path] = {QString("%1:%2").arg(s / 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0')),
                            values.value("width") + "×" + values.value("height"), QString::number(fps, 'f', 0)};
        auto* shot = new QProcess(this);
        connect(shot, &QProcess::finished, this, [this, shot, apply] {
            shot->deleteLater();
            probing_ = false;
            apply();
            probeNext();
        });
        shot->start(Recorder::ffmpeg(), {"-v", "error", "-y", "-i", path, "-frames:v", "1", "-vf", "scale=96:-2", thumb});
    });
    probe->start(Recorder::ffprobe(), {"-v", "error", "-select_streams", "v:0", "-show_entries",
                                       "stream=width,height,avg_frame_rate:format=duration", "-of",
                                       "default=noprint_wrappers=1", path});
}

void MainWindow::streamingPage(QVBoxLayout* v) {
    note(v, "W.I.P. — a transmissão ao vivo ainda não existe. Plataformas, servidor, chave, bitrate, áudio e "
            "codificador serão adicionados em uma versão futura.\n\nO perfil \"Streaming\" é apenas um perfil de "
            "qualidade de gravação.");
}

void MainWindow::generalPage(QVBoxLayout* v) {
    auto* f = group(v, "Inicialização e janela");
    check(f, "Iniciar com o Windows", "general.autostart", false,
          [this] { setAutostart(app_.num("general.autostart", 0, 0, 1) == 1); });
    check(f, "Iniciar minimizado na bandeja", "general.start_minimized", false);
    check(f, "Minimizar para a bandeja", "general.minimize_to_tray", false);
    combo(f, "Ao fechar a janela", "general.close", "tray",
          {{"Continuar na bandeja", "tray"}, {"Encerrar completamente", "quit"}});
    check(f, "Mostrar notificações", "general.notifications", true);
    check(f, "Indicar gravação no ícone da bandeja", "general.tray_rec_icon", true, [this] { updateTray(); });
    f->addRow("Idioma", new QLabel("Português (Brasil) — outros idiomas ainda não disponíveis"));

    auto* d = group(v, "Diagnóstico");
    check(d, "Modo de diagnóstico (log detalhado)", "general.diagnostic", false);
    auto* row = new QHBoxLayout;
    button(row, "Mostrar logs", [this] { open(app_.dataDir + "/santarecorder.log"); });
    button(row, "Pasta de configurações", [this] { open(app_.dataDir); });
    button(row, "Restaurar configurações", [this] {
        if (QMessageBox::question(this, "Restaurar", "Apagar todas as preferências? (Seus vídeos não são tocados.)") !=
            QMessageBox::Yes)
            return;
        app_.settings = Settings(app_.settings.file());
        app_.settings.set("setup.done", "1");
        app_.save();
        setAutostart(false);
        recorder_.restartAudio();
        registerHotkeys();
        applyTheme();
        refresh();
    });
    row->addStretch();
    d->addRow(row);
    d->addRow("Versão", new QLabel(QApplication::applicationVersion()));
    d->addRow("FFmpeg", new QLabel(Recorder::ffmpeg().isEmpty() ? "não encontrado" : Recorder::ffmpeg()));
    d->addRow("Atualizações", new QLabel("Verificação automática ainda não disponível (sem servidor)."));
    note(v, "Atalhos e tema têm botões de restauração nas abas Keybinds e Aparência.");
}
