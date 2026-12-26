#include "MainWindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QStatusBar>
#include <tuple>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QScreen>
#include <QStorageInfo>
#include <QUrl>
#include <QDialog>
#include <QMouseEvent>
#include <QRubberBand>

#include "Media.h"

const ActionDef kActions[] = {
    {"start", "Iniciar gravação", "Ctrl+Shift+R"},   {"stop", "Parar gravação", "Ctrl+Shift+S"},
    {"pause", "Pausar gravação", "Ctrl+Shift+P"},    {"resume", "Continuar gravação", "Ctrl+Alt+R"},
    {"clip", "Salvar Replay Buffer", "Ctrl+Shift+F"}, {"mic_on", "Ativar microfone", ""},
    {"mic_off", "Desativar microfone", ""},          {"mic_mute", "Silenciar/reativar microfone", "Ctrl+M"},
    {"sys_on", "Ativar áudio do sistema", ""},       {"sys_mute", "Silenciar áudio do sistema", ""},
    {"preview_show", "Mostrar pré-visualização", ""}, {"preview_hide", "Esconder pré-visualização", ""},
    {"screenshot", "Tirar screenshot", "Ctrl+Shift+G"}, {"profile", "Trocar perfil", "Ctrl+Shift+Y"},
    {"folder", "Abrir pasta de gravações", ""},      {"marker", "Marcar momento importante", "Ctrl+Shift+K"},
    {"window", "Abrir/minimizar o aplicativo", "Ctrl+Shift+H"}};
const int kActionCount = sizeof(kActions) / sizeof(kActions[0]);

const ThemeColor kColors[] = {
    {"bg", "Fundo principal", "#0d0b12", "#f4f2f8"},     {"bg2", "Fundo secundário", "#17131f", "#ffffff"},
    {"sidebar", "Barra lateral", "#08070b", "#e9e5f1"},  {"menu", "Menus e listas", "#1d1828", "#ffffff"},
    {"button", "Botões", "#2a2339", "#e2dcef"},          {"hover", "Botão sob o mouse", "#3a3050", "#d2c8e8"},
    {"disabled", "Botão desativado", "#1b1823", "#eeeeee"}, {"border", "Bordas", "#2f2840", "#cfc8dd"},
    {"text", "Textos", "#f2f0f7", "#17131f"},            {"icon", "Ícones", "#b58cff", "#6a1fd0"},
    {"accent", "Cor de destaque", "#8b2cf5", "#7b1fe8"}, {"selection", "Seleções", "#4b1d8f", "#d9c2ff"},
    {"rec", "Indicador de gravação", "#ff3b5c", "#d61f45"}, {"audio", "Controles de áudio", "#a855f7", "#8b2cf5"}};
const int kColorCount = sizeof(kColors) / sizeof(kColors[0]);

namespace {
// Seleção de região sobre uma imagem congelada do monitor.
class RegionDialog : public QDialog {
public:
    explicit RegionDialog(const QImage& image) : image_(image), band_(QRubberBand::Rectangle, this) {
        setWindowFlags(Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
        setCursor(Qt::CrossCursor);
    }
    QRect selection() const {
        const double sx = double(image_.width()) / width(), sy = double(image_.height()) / height();
        const QRect r = band_.geometry();
        return QRect(int(r.x() * sx), int(r.y() * sy), int(r.width() * sx), int(r.height() * sy)) & image_.rect();
    }

protected:
    void paintEvent(QPaintEvent*) override { QPainter(this).drawImage(rect(), image_); }
    void mousePressEvent(QMouseEvent* e) override {
        origin_ = e->pos();
        band_.setGeometry(QRect(origin_, QSize()));
        band_.show();
    }
    void mouseMoveEvent(QMouseEvent* e) override { band_.setGeometry(QRect(origin_, e->pos()).normalized()); }
    void mouseReleaseEvent(QMouseEvent*) override {
        if (band_.width() > 8 && band_.height() > 8) accept();
    }

private:
    QImage image_;
    QRubberBand band_;
    QPoint origin_;
};

class PreviewWindow : public QLabel {
public:
    PreviewWindow() {
        setAttribute(Qt::WA_DeleteOnClose);
        setAlignment(Qt::AlignCenter);
        setStyleSheet("background:black");
        setWindowTitle("Pré-visualização (Esc ou duplo clique para fechar)");
    }

protected:
    void keyPressEvent(QKeyEvent* e) override { if (e->key() == Qt::Key_Escape) close(); }
    void mouseDoubleClickEvent(QMouseEvent*) override { close(); }
};
}  // namespace

MainWindow::MainWindow(App& app) : app_(app), recorder_(app, this) {
    setWindowTitle("SantaRecorder");
    setWindowIcon(QIcon(":/logo.png"));
    resize(1080, 720);

    auto* central = new QWidget;
    auto* row = new QHBoxLayout(central);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);
    nav_ = new QListWidget;
    nav_->setObjectName("nav");
    nav_->setFixedWidth(210);
    nav_->setIconSize(QSize(20, 20));
    nav_->addItems({"Início", "Gravação", "Captura de tela", "Áudio", "Replay Buffer", "Keybinds", "Aparência",
                    "Desempenho", "Gravações", "Streaming (W.I.P.)", "Configurações gerais"});
    area_ = new QScrollArea;
    area_->setWidgetResizable(true);
    row->addWidget(nav_);
    row->addWidget(area_, 1);
    setCentralWidget(central);

    tray_ = new QSystemTrayIcon(this);
    auto* menu = new QMenu(this);
    menu->addAction("Abrir SantaRecorder", this, [this] { showNormal(); activateWindow(); });
    for (const char* id : {"start", "pause", "resume", "stop", "clip"})
        for (int i = 0; i < kActionCount; ++i)
            if (QString(kActions[i].id) == id)
                menu->addAction(kActions[i].label, this, [this, id] { perform(id); });
    menu->addSeparator();
    menu->addAction("Sair", this, [this] { quitApp(); });
    tray_->setContextMenu(menu);
    connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick) { showNormal(); activateWindow(); }
    });

    recorder_.onNotify = [this](const QString& title, const QString& text, bool error) {
        if (app_.num("general.notifications", 1, 0, 1))
            tray_->showMessage(title, text, error ? QSystemTrayIcon::Warning : QSystemTrayIcon::Information, 4000);
        statusBar()->showMessage(title + (text.isEmpty() ? "" : " — " + text.simplified()), error ? 15000 : 6000);
    };
    recorder_.onChange = [this] {
        updateTray();
        const int page = nav_->currentRow();
        if (page == 0 || page == 4 || page == 8) refresh();
    };

    connect(nav_, &QListWidget::currentRowChanged, this, [this](int i) { showPage(i); });
    connect(&second_, &QTimer::timeout, this, [this] { refreshStats(); });
    connect(&meters_, &QTimer::timeout, this, [this] {
        for (auto& [bar, source] : bars_)
            if (bar) bar->setValue(int(source->level.load() * 100));
    });
    connect(&preview_, &QTimer::timeout, this, [this] { updatePreview(); });

    recorder_.restartAudio();
    applyTheme();
    nav_->setCurrentRow(0);
    updateTray();
    tray_->show();
    registerHotkeys();
    second_.start(1000);
    meters_.start(60);
    preview_.start(100);
    if (app_.num("replay.enabled", 0, 0, 1)) QTimer::singleShot(1500, this, [this] { recorder_.startReplay(); });
}

MainWindow::~MainWindow() {
    for (int i = 0; i < kActionCount; ++i) UnregisterHotKey(reinterpret_cast<HWND>(winId()), i + 1);
    delete previewWindow_.data();
    recorder_.shutdown();
}

void MainWindow::showPage(int index) {
    labels_.clear();
    bars_.clear();
    area_->setWidget(buildPage(index));  // destrói a página anterior
    refreshStats();
}

void MainWindow::applyTheme() {
    const bool light = app_.get("theme.base", "dark") == "light";
    QHash<QString, QString> c;
    for (int i = 0; i < kColorCount; ++i) {
        const std::string key = std::string("theme.color.") + kColors[i].id;
        const QColor color(app_.get(key.c_str(), light ? kColors[i].light : kColors[i].dark));
        c[kColors[i].id] = color.isValid() ? color.name() : QString(kColors[i].dark);
    }
    QString css = R"(
QWidget { background:%bg; color:%text; font-family:'Segoe UI'; font-size:10pt; }
QLabel, QCheckBox { background:transparent; }
QGroupBox { background:%bg2; border:1px solid %border; border-radius:8px; margin-top:18px; padding:12px; }
QGroupBox::title { subcontrol-origin:margin; left:10px; color:%icon; }
QGroupBox QWidget { background-color:%bg2; }
QPushButton, QGroupBox QPushButton { background:%button; border:1px solid %border; border-radius:6px; padding:7px 14px; }
QPushButton:hover { background:%hover; }
QPushButton:pressed { background:%accent; }
QPushButton:disabled { background:%disabled; color:gray; }
QComboBox, QSpinBox, QLineEdit, QKeySequenceEdit, QTableWidget, QMenu, QComboBox QAbstractItemView
 { background:%menu; border:1px solid %border; border-radius:5px; padding:3px; selection-background-color:%selection; }
QMenu::item:selected, QTableWidget::item:selected { background:%selection; }
QHeaderView::section { background:%button; border:0; padding:5px; }
QListWidget#nav { background:%sidebar; border:0; padding-top:8px; }
QListWidget#nav::item { padding:10px; border-radius:6px; margin:1px 6px; }
QListWidget#nav::item:selected { background:%selection; color:%text; border-left:3px solid %accent; }
QProgressBar { border:1px solid %border; border-radius:4px; max-height:10px; }
QProgressBar::chunk { background:%audio; }
QSlider::handle:horizontal { background:%audio; width:14px; margin:-5px 0; border-radius:7px; }
QSlider::groove:horizontal { background:%border; height:4px; }
QLabel#title { font-size:18pt; font-weight:600; }
QLabel#rec { color:%rec; font-size:14pt; font-weight:600; }
)";
    for (const char* id : {"bg2", "bg", "sidebar", "menu", "button", "hover", "disabled", "border", "text", "icon",
                           "accent", "selection", "rec", "audio"})
        css.replace(QString("%") + id, c[id]);
    qApp->setStyleSheet(css);

    const char* glyphs[] = {"⌂", "●", "▣", "♪", "↺", "⌨", "◐", "▥", "▤", "◉", "⚙"};
    for (int i = 0; i < nav_->count() && i < 11; ++i) {
        QPixmap pm(32, 32);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setPen(QColor(c["icon"]));
        QFont font("Segoe UI Symbol");
        font.setPixelSize(24);
        p.setFont(font);
        p.drawText(pm.rect(), Qt::AlignCenter, QString::fromUtf8(glyphs[i]));
        p.end();
        nav_->item(i)->setIcon(QIcon(pm));
    }
}

void MainWindow::updateTray() {
    QPixmap pm = QPixmap(":/logo.png").scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const auto state = recorder_.state();
    if (state != Recorder::State::Idle && app_.num("general.tray_rec_icon", 1, 0, 1)) {
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(state == Recorder::State::Paused ? QColor("#ffc107") : QColor("#ff2244"));
        p.setPen(Qt::white);
        p.drawEllipse(34, 34, 28, 28);
    }
    tray_->setIcon(QIcon(pm));
    tray_->setToolTip(state == Recorder::State::Idle ? "SantaRecorder" : "SantaRecorder — gravando");
}

void MainWindow::registerHotkeys() {
    const HWND hwnd = reinterpret_cast<HWND>(winId());
    hotkeyErrors_.clear();
    QHash<QString, QString> used;
    for (int i = 0; i < kActionCount; ++i) {
        UnregisterHotKey(hwnd, i + 1);
        const std::string key = std::string("hotkey.") + kActions[i].id;
        const QString text = app_.get(key.c_str(), kActions[i].key);
        if (text.isEmpty()) continue;
        Hotkey k;
        const QString label = QString::fromUtf8(kActions[i].label);
        if (!parseHotkey(text.toStdString(), k))
            hotkeyErrors_ << label + ": combinação não suportada (" + text + ")";
        else if (used.contains(text))
            hotkeyErrors_ << label + ": conflito com \"" + used[text] + "\"";
        else if (!RegisterHotKey(hwnd, i + 1, k.modifiers | MOD_NOREPEAT, k.vk))
            hotkeyErrors_ << label + ": " + text + " já está em uso por outro programa";
        used.insert(text, label);
    }
    if (!hotkeyErrors_.isEmpty()) {
        app_.log("Atalhos: " + hotkeyErrors_.join("; "));
        statusBar()->showMessage("Há atalhos que não puderam ser registrados (veja Keybinds).", 8000);
    }
}

bool MainWindow::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
    const MSG* msg = static_cast<MSG*>(message);
    if (msg->message == WM_HOTKEY) {
        const int i = int(msg->wParam) - 1;
        if (i >= 0 && i < kActionCount) perform(kActions[i].id);
        return true;
    }
    return QMainWindow::nativeEvent(type, message, result);
}

void MainWindow::perform(const QString& a) {
    auto audio = [this](const char* key, int value) {
        app_.set(key, QString::number(value));
        recorder_.applyAudioLevels();
        if (recorder_.onNotify) recorder_.onNotify("Áudio atualizado", QString(), false);
        if (nav_->currentRow() == 3) refresh();
    };
    if (a == "start") recorder_.start();
    else if (a == "stop") recorder_.stop();
    else if (a == "pause") recorder_.pause();
    else if (a == "resume") recorder_.resume();
    else if (a == "clip") recorder_.saveReplay();
    else if (a == "marker") recorder_.markMoment();
    else if (a == "mic_on") audio("audio.mic.muted", 0);
    else if (a == "mic_off") audio("audio.mic.muted", 1);
    else if (a == "mic_mute") {
        const int muted = app_.num("audio.mic.muted", 0, 0, 1) ? 0 : 1;
        audio("audio.mic.muted", muted);
        if (muted && recorder_.onNotify) recorder_.onNotify("Microfone desativado", QString(), false);
    } else if (a == "sys_on") audio("audio.system.muted", 0);
    else if (a == "sys_mute") audio("audio.system.muted", 1);
    else if (a == "preview_show" || a == "preview_hide") {
        VideoConfig c = app_.config();
        c.preview = a == "preview_show";
        storeConfig(app_.settings, activeProfile(app_.settings), c);
        app_.save();
        refresh();
    } else if (a == "screenshot") takeScreenshot(false);
    else if (a == "profile") {
        const int next = (int(activeProfile(app_.settings)) + 1) % kProfileCount;
        setActiveProfile(app_.settings, Profile(next));
        app_.save();
        const char* names[] = {"Leve", "Normal", "Streaming", "Personalizado"};
        if (recorder_.onNotify) recorder_.onNotify("Perfil", names[next], false);
        refresh();
    } else if (a == "folder") QDesktopServices::openUrl(QUrl::fromLocalFile(app_.folder("recordings")));
    else if (a == "window") {
        if (isVisible() && !isMinimized()) showMinimized();
        else { showNormal(); activateWindow(); }
    }
}

void MainWindow::refreshStats() {
    stats_.update();
    recorder_.tick();
    auto watch = [this](const AudioSource& source, bool& flag, const char* name) {
        if (source.failed && !flag && recorder_.onNotify)
            recorder_.onNotify("Dispositivo de áudio desconectado", name, true);
        flag = source.failed;
    };
    watch(recorder_.mic, micFailed_, "Microfone");
    watch(recorder_.system, systemFailed_, "Áudio do sistema");
    auto put = [this](const char* id, const QString& text) {
        if (auto label = labels_.value(id)) label->setText(text);
    };
    const auto state = recorder_.state();
    const qint64 s = recorder_.elapsedMs() / 1000;
    const bool active = state == Recorder::State::Recording;
    const auto st = recorder_.stats();
    const VideoConfig c = app_.config();
    const char* states[] = {"Parado", "● Gravando", "Pausado", "Finalizando…"};
    put("state", states[int(state)]);
    put("time", QString("%1:%2:%3").arg(s / 3600, 2, 10, QChar('0')).arg(s / 60 % 60, 2, 10, QChar('0'))
                    .arg(s % 60, 2, 10, QChar('0')));
    put("fps", active ? QString::number(st.fps, 'f', 0) : QString("%1 (configurado)").arg(c.fps));
    if (active) {
        const Size size = recorder_.sizeInUse();
        put("resolution", QString("%1×%2").arg(size.width).arg(size.height));
    } else put("resolution", QString::fromStdString(c.resolution) + " (configurada)");
    put("bitrate", active ? (st.kbps > 0 ? QString("%1 kbps").arg(st.kbps, 0, 'f', 0) : QString("N/D"))
                          : QString("%1 kbps (configurado)").arg(c.bitrateKbps));
    put("encoder", active ? recorder_.encoderInUse() + " (ativo)" : "inativo");
    put("dropped", active ? QString::number(st.dropped) : "—");
    put("cpu", stats_.cpu < 0 ? "—" : QString("%1 %").arg(stats_.cpu, 0, 'f', 0));
    put("gpu", stats_.gpu < 0 ? "N/D" : QString("%1 %").arg(stats_.gpu, 0, 'f', 0));
    put("ram", QString("%1 / %2 MB (app + FFmpeg: %3 MB)").arg(stats_.ramUsedMb).arg(stats_.ramTotalMb)
                   .arg(recorder_.processMemoryMb()));
    auto audioState = [this](AudioSource& a, const char* prefix) -> QString {
        if (app_.settings.getInt(std::string(prefix) + "enabled", 1, 0, 1) == 0) return "Desativado";
        if (a.failed) return "Indisponível";
        return app_.settings.getInt(std::string(prefix) + "muted", 0, 0, 1) ? "Silenciado" : "Ativo";
    };
    put("mic", audioState(recorder_.mic, "audio.mic."));
    put("system", audioState(recorder_.system, "audio.system."));
    const QStorageInfo disk(app_.folder("recordings"));
    if (disk.isValid()) {
        const double gb = disk.bytesAvailable() / double(1LL << 30);
        put("disk", QString("%1 GB livres%2").arg(gb, 0, 'f', 1)
                        .arg(gb < app_.num("storage.warn_gb", 5, 1, 1000) ? "  ⚠ pouco espaço" : ""));
    } else put("disk", "Unidade indisponível");
    put("replay", recorder_.replayActive()
                      ? QString("ativo, %1 MB em disco").arg(recorder_.replayBytes() >> 20)
                      : "desligado");
}

void MainWindow::updatePreview() {
    const bool wanted = previewWindow_ || (previewLabel_ && isVisible() && !isMinimized() && app_.config().preview);
    if (!wanted) return;  // sem custo de captura quando desligada
    QImage image;
    const QString mode = app_.get("capture.mode", "monitor");
    if (mode == "window") {
        for (const auto& w : windows())
            if (w.title == app_.get("capture.window.title") && w.exe == app_.get("capture.window.exe")) {
                image = grabWindow(w.handle);
                break;
            }
    } else if (mode == "all") {
        image = grabRect(virtualScreen());
    } else {
        for (const auto& m : monitors()) {
            const QString name = app_.get("capture.monitor");
            if (name.isEmpty() ? m.primary : m.name == name) {
                image = grabRect(m.rect);
                if (mode == "region" && !image.isNull())
                    image = image.copy(app_.num("capture.region.x", 0, 0, 8000), app_.num("capture.region.y", 0, 0, 8000),
                                       app_.num("capture.region.w", 1280, 128, 8000),
                                       app_.num("capture.region.h", 720, 128, 8000));
                break;
            }
        }
    }
    for (QLabel* label : {previewLabel_.data(), previewWindow_.data()}) {
        if (!label) continue;
        if (image.isNull()) label->setText("Fonte indisponível");
        else label->setPixmap(QPixmap::fromImage(image.scaled(label->size(), Qt::KeepAspectRatio, Qt::FastTransformation)));
    }
}

void MainWindow::openPreviewWindow(bool fullScreen) {
    delete previewWindow_.data();
    auto* w = new PreviewWindow;
    previewWindow_ = w;
    if (fullScreen) w->showFullScreen();
    else w->showMaximized();
}

bool MainWindow::selectRegion(const QRect& monitor, QRect& result) {
    const QImage image = grabRect(monitor);
    if (image.isNull()) return false;
    RegionDialog dialog(image);
    QScreen* screen = QGuiApplication::screenAt(monitor.topLeft() + QPoint(1, 1));
    if (!screen) screen = QGuiApplication::primaryScreen();
    dialog.setGeometry(screen->geometry());
    dialog.showFullScreen();
    if (dialog.exec() != QDialog::Accepted) return false;
    result = dialog.selection();
    return result.width() > 0 && result.height() > 0;
}

void MainWindow::takeScreenshot(bool region) {
    const QString mode = app_.get("shot.source", "monitor");
    QRect rect = virtualScreen();
    if (mode != "all")
        for (const auto& m : monitors()) {
            const QString name = app_.get("capture.monitor");
            if (name.isEmpty() ? m.primary : m.name == name) rect = m.rect;
        }
    QImage image;
    if (region || mode == "region") {
        QRect selected;
        if (!selectRegion(rect, selected)) return;
        image = grabRect(selected.translated(rect.topLeft()));
    } else image = grabRect(rect);
    const QString format = app_.get("shot.format", "png");
    const QString dir = app_.folder("screenshots");
    QDir().mkpath(dir);
    const QString name = "SantaShot_" + QDateTime::currentDateTime().toString("yyyy-MM-dd_HH-mm-ss");
    const QString path = fromPath(uniquePath(toPath(dir + "/" + name + "." + format)));
    const bool ok = !image.isNull() && image.save(path, nullptr, 92);
    if (recorder_.onNotify)
        recorder_.onNotify(ok ? "Screenshot salva" : "Falha na screenshot", ok ? path : dir, !ok);
    if (ok && app_.num("shot.open", 0, 0, 1)) QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void MainWindow::offerRecovery() {
    const QString dir = app_.folder("recordings");
    for (const QString& name : QDir(dir).entryList({".santa_tmp_*"}, QDir::Dirs | QDir::Hidden)) {
        const QString path = dir + "/" + name;
        if (QDir(path).entryList({"part*.mkv"}, QDir::Files).isEmpty()) continue;
        if (QMessageBox::question(this, "Recuperar gravação",
                                  "Há uma gravação interrompida em:\n" + path + "\nRecuperar agora?") == QMessageBox::Yes)
            recorder_.recover(path);
    }
}

void MainWindow::quitApp() {
    if (recorder_.state() == Recorder::State::Finishing) {
        QMessageBox::information(this, "SantaRecorder", "Aguarde a exportação do vídeo terminar.");
        return;
    }
    quitting_ = true;
    recorder_.stopReplay();
    recorder_.stop(true);
    tray_->hide();
    qApp->quit();
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if (quitting_) { e->accept(); return; }
    e->ignore();
    if (app_.get("general.close", "tray") == "tray" && QSystemTrayIcon::isSystemTrayAvailable()) hide();
    else quitApp();
}

void MainWindow::changeEvent(QEvent* e) {
    QMainWindow::changeEvent(e);
    if (e->type() == QEvent::WindowStateChange && isMinimized() && app_.num("general.minimize_to_tray", 0, 0, 1))
        QTimer::singleShot(0, this, [this] { hide(); });
}
