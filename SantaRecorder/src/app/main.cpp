#include <QApplication>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLockFile>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QScreen>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QThread>
#include <QVBoxLayout>

#include "MainWindow.h"

void App::save() {
    if (!settings.save()) log("ERRO: não foi possível salvar as configurações.");
}

void App::log(const QString& message) const {
    QFile f(dataDir + "/santarecorder.log");
    if (f.size() > (5 << 20)) {  // mantém no máximo dois arquivos de 5 MB
        QFile::remove(f.fileName() + ".1");
        QFile::rename(f.fileName(), f.fileName() + ".1");
    }
    if (f.open(QIODevice::Append))
        f.write((QDateTime::currentDateTime().toString(Qt::ISODate) + "  " + message + "\n").toUtf8());
}

QString App::defaultFolder(const QString& kind) const {
    using P = QStandardPaths;
    if (kind == "temp") return P::writableLocation(P::TempLocation) + "/SantaRecorder";
    if (kind == "screenshots") return P::writableLocation(P::PicturesLocation) + "/SantaRecorder";
    const QString base = P::writableLocation(P::MoviesLocation) + "/SantaRecorder";
    return kind == "clips" ? base + "/Clipes" : base + "/Gravacoes";
}

QString App::folder(const QString& kind) const {
    const QString chosen = get(("folder." + kind).toUtf8().constData());
    return chosen.isEmpty() ? defaultFolder(kind) : chosen;
}

namespace {
bool runWizard(App& app) {
    QDialog d;
    d.setWindowTitle("SantaRecorder — Configuração inicial");
    auto* v = new QVBoxLayout(&d);
    auto* logo = new QLabel;
    logo->setPixmap(QPixmap(":/logo.png").scaled(180, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    logo->setAlignment(Qt::AlignCenter);
    v->addWidget(logo);
    auto* welcome = new QLabel("Bem-vindo! O SantaRecorder grava tela, janelas e áudio e salva os últimos "
                               "segundos quando você quiser.\nEscolha um perfil (dá para trocar depois):");
    welcome->setWordWrap(true);
    v->addWidget(welcome);
    const char* texts[] = {
        "Modo Leve — prioriza o desempenho dos jogos",
        "Modo Normal (recomendado) — equilíbrio entre qualidade e desempenho",
        "Modo Streaming — máxima qualidade de gravação (transmissão ao vivo: W.I.P.)",
        "Modo Personalizado — você configura tudo"};
    QRadioButton* options[kProfileCount];
    for (int i = 0; i < kProfileCount; ++i) {
        options[i] = new QRadioButton(texts[i]);
        v->addWidget(options[i]);
    }
    options[int(Profile::Normal)]->setChecked(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok);
    buttons->button(QDialogButtonBox::Ok)->setText("Começar");
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    v->addWidget(buttons);
    d.setStyleSheet("QDialog{background:#0d0b12} QLabel,QRadioButton{color:#f2f0f7;font-size:10pt;padding:3px}"
                    "QPushButton{background:#8b2cf5;color:white;border-radius:6px;padding:8px 22px}");
    if (d.exec() != QDialog::Accepted) return false;
    for (int i = 0; i < kProfileCount; ++i)
        if (options[i]->isChecked()) setActiveProfile(app.settings, Profile(i));
    app.settings.set("setup.done", "1");
    app.save();
    return true;
}
}  // namespace

int main(int argc, char** argv) {
    QApplication qt(argc, argv);
    qt.setApplicationName("SantaRecorder");
    qt.setApplicationVersion("1.0.0-beta");
    qt.setStyle(QStyleFactory::create("Fusion"));
    qt.setWindowIcon(QIcon(":/logo.png"));
    qt.setQuitOnLastWindowClosed(false);

    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dataDir);
    QLockFile lock(dataDir + "/instancia.lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock(100)) {
        QMessageBox::information(nullptr, "SantaRecorder", "O SantaRecorder já está aberto (veja a bandeja).");
        return 0;
    }

    App app{Settings(toPath(dataDir + "/settings.cfg")), Hardware(), dataDir};
    const auto loaded = app.settings.load();

    app.hw.logicalCores = QThread::idealThreadCount();
    SystemStats stats;
    stats.update();
    if (stats.ramTotalMb > 0) app.hw.ramMb = stats.ramTotalMb;
    for (const auto& m : monitors())
        if (m.primary) {
            app.hw.screenWidth = m.rect.width();
            app.hw.screenHeight = m.rect.height();
        }
    if (QScreen* s = qt.primaryScreen()) app.hw.refreshHz = qRound(s->refreshRate());

    if (loaded == Settings::LoadResult::FromBackup)
        QMessageBox::warning(nullptr, "SantaRecorder", "As configurações estavam danificadas; o backup foi restaurado.");
    else if (loaded == Settings::LoadResult::Corrupt)
        QMessageBox::warning(nullptr, "SantaRecorder", "Configurações ilegíveis. Uma cópia .corrupt foi preservada.");

    if (app.settings.get("setup.done") != "1" && !runWizard(app)) return 0;

    // A captura depende do filtro gfxcapture (FFmpeg 8.1 ou mais novo).
    QProcess probe;
    probe.start(Recorder::ffmpeg(), {"-hide_banner", "-filters"});
    if (!probe.waitForFinished(10000) || !probe.readAllStandardOutput().contains("gfxcapture"))
        QMessageBox::warning(nullptr, "FFmpeg", "Não encontrei um FFmpeg com captura gfxcapture (8.1 ou mais novo). "
                                                "Coloque ffmpeg.exe e ffprobe.exe na pasta do programa.");

    MainWindow window(app);
    if (!(qt.arguments().contains("--minimized") || app.num("general.start_minimized", 0, 0, 1))) window.show();
    window.offerRecovery();
    return qt.exec();
}
