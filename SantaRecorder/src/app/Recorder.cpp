#include "Recorder.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryFile>
#include <cmath>

#include "WinUtil.h"

namespace {
QString tool(const QString& name) {
    const QString local = QCoreApplication::applicationDirPath() + "/" + name + ".exe";
    return QFile::exists(local) ? local : QStandardPaths::findExecutable(name);
}
QStringList toList(const Args& args) {
    QStringList list;
    for (const auto& a : args) list << QString::fromStdString(a);
    return list;
}
qint64 folderBytes(const QString& dir) {
    qint64 total = 0;
    for (const QFileInfo& f : QDir(dir).entryInfoList({"*.mp4", "*.mkv", "*.mov"}, QDir::Files)) total += f.size();
    return total;
}
}  // namespace

Recorder::Recorder(App& app, QObject* parent) : QObject(parent), app_(app) {}
Recorder::~Recorder() { shutdown(); }

QString Recorder::ffmpeg() { return tool("ffmpeg"); }
QString Recorder::ffprobe() { return tool("ffprobe"); }

QStringList Recorder::encoders() {
    if (encodersProbed_) return encoders_;
    encodersProbed_ = true;
    for (int i = 0; i < kEncoderCount; ++i) {
        QProcess p;
        p.start(ffmpeg(), {"-hide_banner", "-loglevel", "error", "-f", "lavfi", "-i", "color=s=1280x720:r=30",
                           "-frames:v", "5", "-pix_fmt", "yuv420p", "-c:v", kEncoders[i], "-f", "null", "-"});
        if (p.waitForFinished(8000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0)
            encoders_ << kEncoders[i];
        else if (p.state() != QProcess::NotRunning) {
            p.kill();
            p.waitForFinished(1000);
        }
    }
    app_.log("Codificadores disponíveis: " + encoders_.join(", "));
    return encoders_;
}

void Recorder::notify(const QString& title, const QString& text, bool error) {
    app_.log(title + ": " + text);
    if (onNotify) onNotify(title, text, error);
}

QString Recorder::checkFolder(const QString& dir) const {
    if (!QDir().mkpath(dir)) return "Pasta inacessível (unidade desconectada?): " + dir;
    QTemporaryFile probe(dir + "/.santa_probe_XXXXXX");
    if (!probe.open()) return "Sem permissão de escrita em: " + dir;
    const QStorageInfo disk(dir);
    if (disk.isValid() && disk.bytesAvailable() < (1LL << 30)) return "Menos de 1 GB livre em: " + dir;
    const int limitGb = app_.num("storage.limit_gb", 0, 0, 100000);
    if (limitGb > 0 && folderBytes(app_.folder("recordings")) + folderBytes(app_.folder("clips")) >=
                           (qint64(limitGb) << 30))
        return "Limite de armazenamento atingido. Libere espaço ou aumente o limite (nada é apagado sozinho).";
    return {};
}

bool Recorder::buildJob(Job& job, bool replay, QString& error) {
    if (ffmpeg().isEmpty()) {
        error = "ffmpeg.exe não encontrado. Coloque-o na mesma pasta do SantaRecorder.";
        return false;
    }
    job = Job();
    job.video = app_.config();
    job.gpuFrames = gpuOk_;
    if (replay) {
        const QString res = app_.get("replay.resolution");
        if (!res.isEmpty()) job.video.resolution = res.toStdString();
        job.video.fps = app_.num("replay.fps", 0, 0, 120) ? app_.num("replay.fps", 30, 24, 120) : job.video.fps;
        const int kbps = app_.num("replay.bitrate_kbps", 0, 0, 150000);
        if (kbps) job.video.bitrateKbps = kbps;
    }

    const QString wanted = QString::fromStdString(job.video.encoder);
    const QStringList available = encoders();
    QString chosen;
    if (wanted == "auto" || wanted == "hardware") {
        for (const char* e : {"h264_nvenc", "h264_qsv", "h264_amf"})
            if (chosen.isEmpty() && available.contains(e)) chosen = e;
        if (chosen.isEmpty() && wanted == "auto" && available.contains("libx264")) chosen = "libx264";
    } else {
        const QString name = wanted == "software" ? "libx264" : wanted;
        if (available.contains(name)) chosen = name;
    }
    if (chosen.isEmpty()) {
        error = "O codificador escolhido (" + wanted + ") não funciona neste computador.";
        return false;
    }
    job.encoder = chosen.toStdString();

    CaptureTarget& t = job.target;
    t.cursor = app_.num("capture.cursor", 1, 0, 1) == 1;
    const QString mode = app_.get("capture.mode", "monitor");
    if (mode == "window") {
        // A janela é identificada por programa e título; nunca troca para outra.
        const QString title = app_.get("capture.window.title"), exe = app_.get("capture.window.exe");
        HWND found = nullptr;
        for (const auto& w : windows())
            if (w.title == title && w.exe == exe) { found = w.handle; break; }
        RECT r{};
        if (!found || IsIconic(found) || !GetClientRect(found, &r) || r.right < 128 || r.bottom < 128) {
            error = "Janela \"" + title + "\" não encontrada ou minimizada. Selecione-a em Captura de tela.";
            return false;
        }
        t.kind = CaptureTarget::Kind::Window;
        t.handle = reinterpret_cast<quintptr>(found);
        t.sourceWidth = r.right;
        t.sourceHeight = r.bottom;
    } else if (mode == "all") {
        t.kind = CaptureTarget::Kind::AllMonitors;
        const QRect v = virtualScreen();
        t.sourceWidth = v.width();
        t.sourceHeight = v.height();
    } else {
        const auto list = monitors();
        if (list.isEmpty()) { error = "Nenhum monitor detectado."; return false; }
        const QString name = app_.get("capture.monitor");
        MonitorInfo chosenMonitor = list.first();
        bool matched = false;
        for (const auto& m : list)
            if (name.isEmpty() ? m.primary : m.name == name) { chosenMonitor = m; matched = true; break; }
        if (!matched && !name.isEmpty()) { error = "O monitor selecionado está desconectado."; return false; }
        t.handle = reinterpret_cast<quintptr>(chosenMonitor.handle);
        t.sourceWidth = chosenMonitor.rect.width();
        t.sourceHeight = chosenMonitor.rect.height();
        if (mode == "region") {
            const int x = app_.num("capture.region.x", 0, 0, t.sourceWidth - 128);
            const int y = app_.num("capture.region.y", 0, 0, t.sourceHeight - 128);
            const int w = app_.num("capture.region.w", 1280, 128, t.sourceWidth - x);
            const int h = app_.num("capture.region.h", 720, 128, t.sourceHeight - y);
            t.cropLeft = x;
            t.cropTop = y;
            t.cropRight = t.sourceWidth - x - w;
            t.cropBottom = t.sourceHeight - y - h;
        }
    }
    if (mode == "window" || mode == "monitor") {
        t.cropLeft = app_.num("capture.crop.left", 0, 0, 4000);
        t.cropTop = app_.num("capture.crop.top", 0, 0, 4000);
        t.cropRight = app_.num("capture.crop.right", 0, 0, 4000);
        t.cropBottom = app_.num("capture.crop.bottom", 0, 0, 4000);
        if (t.sourceWidth - t.cropLeft - t.cropRight < 128 || t.sourceHeight - t.cropTop - t.cropBottom < 128) {
            error = "O corte de bordas é maior que a imagem.";
            return false;
        }
    }
    job.sampleRate = app_.num("audio.rate", 48000, 44100, 96000);
    job.channels = app_.num("audio.channels", 2, 1, 2);
    job.separateTracks = app_.num("audio.separate", 0, 0, 1) == 1;
    return true;
}

bool Recorder::addAudio(Job& job, Feeders& feeders, QString& error) {
    static int serial = 0;
    auto add = [&](AudioSource& source, const char* prefix, const QString& title) {
        const std::string p = std::string("audio.") + prefix + ".";
        if (app_.settings.getInt(p + "enabled", 1, 0, 1) == 0) return true;
        if (source.failed) { error = title + ": dispositivo indisponível (veja a aba Áudio)."; return false; }
        const QString name = QString("santa_%1_%2_%3").arg(QCoreApplication::applicationPid()).arg(prefix).arg(++serial);
        feeders.push_back(std::make_unique<PipeFeeder>(name, source, job.sampleRate, job.channels));
        AudioInput in;
        in.path = feeders.back()->path().toStdString();
        in.title = title.toStdString();
        in.denoise = app_.settings.getInt(p + "denoise", 0, 0, 1);
        in.gate = app_.settings.getInt(p + "gate", 0, 0, 1);
        in.compressor = app_.settings.getInt(p + "compressor", 0, 0, 1);
        in.limiter = app_.settings.getInt(p + "limiter", 0, 0, 1);
        in.gateThresholdDb = app_.settings.getInt(p + "gate_db", -45, -80, -10);
        in.offsetMs = app_.settings.getInt(p + "offset_ms", 0, -2000, 2000);
        job.audio.push_back(in);
        return true;
    };
    return add(mic, "mic", "Microfone") && add(system, "system", "Sistema");
}

void Recorder::restartAudio() {
    const int rate = app_.num("audio.rate", 48000, 44100, 96000);
    const int channels = app_.num("audio.channels", 2, 1, 2);
    mic.start(app_.get("audio.mic.device"), false, rate, channels);
    system.start(app_.get("audio.system.device"), true, rate, channels);
    applyAudioLevels();
}

void Recorder::applyAudioLevels() {
    auto apply = [this](AudioSource& source, const std::string& prefix) {
        const float volume = app_.settings.getInt(prefix + "volume", 100, 0, 100) / 100.0f;
        const float db = float(app_.settings.getInt(prefix + "gain_db", 0, -20, 30));
        source.gain = volume * std::pow(10.0f, db / 20.0f);
        source.muted = app_.settings.getInt(prefix + "muted", 0, 0, 1) == 1;
        source.monitor = app_.settings.getInt(prefix + "monitor", 0, 0, 1) == 1;
    };
    apply(mic, "audio.mic.");
    apply(system, "audio.system.");
}

QProcess* Recorder::launch(const Args& args, bool parseStats) {
    auto* p = new QProcess(this);
    p->setProcessChannelMode(QProcess::SeparateChannels);
    connect(p, &QProcess::readyReadStandardError, this, [this, p] {
        const QString text = QString::fromUtf8(p->readAllStandardError()).trimmed();
        if (text.isEmpty()) return;
        lastError_ = text.right(600);
        app_.log("ffmpeg: " + text);
    });
    connect(p, &QProcess::readyReadStandardOutput, this, [this, p, parseStats] {
        const QList<QByteArray> lines = p->readAllStandardOutput().split('\n');
        if (!parseStats) return;
        for (const QByteArray& line : lines) {
            const int eq = line.indexOf('=');
            if (eq < 0) continue;
            const QByteArray key = line.left(eq), value = line.mid(eq + 1).trimmed();
            if (key == "fps") stats_.fps = value.toDouble();
            else if (key == "drop_frames") stats_.dropped = value.toInt();
            else if (key == "bitrate" && value.endsWith("kbits/s")) stats_.kbps = value.left(value.size() - 7).toDouble();
        }
    });
    if (app_.num("general.diagnostic", 0, 0, 1)) app_.log("Comando: " + toList(args).join(' '));
    QStringList list = toList(args);
    if (app_.num("general.diagnostic", 0, 0, 1)) list[list.indexOf("-loglevel") + 1] = "verbose";
    p->start(ffmpeg(), list);
    return p;
}

void Recorder::quitProcess(QProcess* p) {
    p->disconnect(this);
    p->write("q\n");
    p->closeWriteChannel();
    if (!p->waitForFinished(10000)) {
        app_.log("ffmpeg não respondeu; encerrando (o MKV continua legível).");
        p->kill();
        p->waitForFinished(3000);
    }
    p->deleteLater();
}

void Recorder::start() {
    if (state_ != State::Idle) return;
    QString error = checkFolder(app_.folder("recordings"));
    if (error.isEmpty() && buildJob(job_, false, error)) {
        tempDir_ = app_.folder("recordings") + "/.santa_tmp_" +
                   QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss_zzz");
        if (!QDir().mkpath(tempDir_)) error = "Não foi possível criar a pasta temporária.";
    }
    if (!error.isEmpty()) { notify("Falha de gravação", error, true); return; }
    part_ = 0;
    accumulated_ = 0;
    markers_.clear();
    state_ = State::Recording;
    startPart();
    if (state_ == State::Recording) notify("Gravação iniciada", QString("Codificador: %1").arg(encoderInUse()));
}

void Recorder::startPart() {
    QString error;
    job_.audio.clear();
    feeders_.clear();
    if (!addAudio(job_, feeders_, error)) {
        feeders_.clear();
        notify("Falha de gravação", error, true);
        if (part_ > 0) finalize(false);
        else { QDir(tempDir_).removeRecursively(); state_ = State::Idle; changed(); }
        return;
    }
    stats_ = {};
    lastError_.clear();
    const int split = app_.num("storage.split_min", 0, 0, 600) * 60;
    process_ = launch(recordArgs(job_, tempDir_.toStdString(), part_++, split), true);
    QProcess* p = process_;
    connect(p, &QProcess::finished, this, [this, p] { partEnded(p); });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) partEnded(p);
    });
    clock_.start();
    partClock_.start();
    changed();
}

// O FFmpeg terminou sozinho: janela fechada, monitor removido ou erro do codificador.
void Recorder::partEnded(QProcess* p) {
    if (p != process_) return;
    process_ = nullptr;
    p->deleteLater();
    feeders_.clear();
    const bool early = partClock_.elapsed() < 5000;
    if (early && job_.gpuFrames && (job_.encoder.find("nvenc") != std::string::npos ||
                                    job_.encoder.find("amf") != std::string::npos)) {
        app_.log("Falha no caminho direto da GPU; tentando com cópia pela memória.");
        job_.gpuFrames = gpuOk_ = false;
        QFile::remove(tempDir_ + QString("/part%1_000.mkv").arg(part_ - 1, 3, 10, QChar('0')));
        startPart();
        return;
    }
    accumulated_ += clock_.elapsed();
    notify("Gravação interrompida",
           lastError_.isEmpty() ? "A fonte de captura desapareceu." : lastError_, true);
    finalize(false);
}

void Recorder::pause() {
    if (state_ != State::Recording || !process_) return;
    state_ = State::Paused;
    accumulated_ += clock_.elapsed();
    QProcess* p = process_;
    process_ = nullptr;
    quitProcess(p);
    feeders_.clear();
    notify("Gravação pausada", "Use continuar para retomar.");
    changed();
}

void Recorder::resume() {
    if (state_ != State::Paused) return;
    state_ = State::Recording;
    startPart();
    if (state_ == State::Recording) notify("Gravação retomada", QString());
}

void Recorder::stop(bool blocking) {
    if (state_ != State::Recording && state_ != State::Paused) return;
    if (process_) {
        accumulated_ += clock_.elapsed();
        QProcess* p = process_;
        process_ = nullptr;
        quitProcess(p);
    }
    feeders_.clear();
    finalize(blocking);
}

qint64 Recorder::elapsedMs() const {
    return accumulated_ + (state_ == State::Recording && clock_.isValid() ? clock_.elapsed() : 0);
}

void Recorder::markMoment() {
    if (state_ != State::Recording) return;
    const qint64 s = elapsedMs() / 1000;
    markers_ << QString("%1:%2:%3").arg(s / 3600, 2, 10, QChar('0')).arg(s / 60 % 60, 2, 10, QChar('0'))
                    .arg(s % 60, 2, 10, QChar('0'));
    notify("Momento marcado", markers_.last());
}

QString Recorder::outputPath(const QString& dir, const QString& patternKey, const QString& fallback,
                             const QString& ext, const QString& suffix) {
    const QDateTime now = QDateTime::currentDateTime();
    const int seq = app_.num("names.seq", 1, 1, 1000000000);
    app_.set("names.seq", QString::number(seq + 1));
    const QString pattern = app_.get(patternKey.toUtf8().constData(), fallback);
    const std::string name = formatName(pattern.toStdString(), now.toString("yyyy-MM-dd").toStdString(),
                                        now.toString("HH-mm-ss").toStdString(), seq,
                                        app_.get("names.custom").toStdString());
    return fromPath(uniquePath(toPath(dir + "/" + QString::fromStdString(name) + suffix + "." + ext)));
}

void Recorder::runQueue(QList<QStringList> commands, std::function<void(bool)> done) {
    if (commands.isEmpty()) { done(true); return; }
    auto* p = new QProcess(this);
    const QStringList args = commands.takeFirst();
    connect(p, &QProcess::finished, this, [this, p, commands, done](int code, QProcess::ExitStatus status) {
        const QString err = QString::fromUtf8(p->readAllStandardError());
        p->deleteLater();
        if (code != 0 || status != QProcess::NormalExit) { app_.log("Exportação falhou: " + err); done(false); }
        else runQueue(commands, done);
    });
    connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) { p->deleteLater(); done(false); }
    });
    p->start(ffmpeg(), args);
}

void Recorder::finalize(bool blocking) {
    state_ = State::Finishing;
    changed();
    std::vector<std::filesystem::path> parts;
    for (const QFileInfo& f : QDir(tempDir_).entryInfoList({"part*.mkv"}, QDir::Files, QDir::Name))
        if (f.size() > 0) parts.push_back(toPath(f.absoluteFilePath()));
    if (parts.empty()) {
        QDir(tempDir_).removeRecursively();
        state_ = State::Idle;
        notify("Falha de gravação", "Nenhum vídeo foi produzido. " + lastError_, true);
        changed();
        return;
    }
    const QString dir = app_.folder("recordings");
    const QString ext = QString::fromStdString(app_.config().container);
    const QString pattern = "{app}_{data}_{hora}";
    QList<QStringList> commands;
    QStringList outputs;
    if (app_.num("storage.split_min", 0, 0, 600) > 0 && parts.size() > 1) {
        for (size_t i = 0; i < parts.size(); ++i) {
            outputs << outputPath(dir, "names.recording", pattern, ext, QString("_parte%1").arg(i + 1, 3, 10, QChar('0')));
            commands << toList(remuxArgs(fromPath(parts[i]).toStdString(), outputs.last().toStdString()));
        }
    } else {
        const QString list = tempDir_ + "/list.txt";
        QFile f(list);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(QByteArray::fromStdString(concatList(parts)));
        f.close();
        outputs << outputPath(dir, "names.recording", pattern, ext);
        commands << toList(concatArgs(list.toStdString(), outputs.last().toStdString()));
    }
    const QString temp = tempDir_;
    const QStringList markers = markers_;
    auto done = [this, temp, outputs, markers](bool ok) {
        state_ = State::Idle;
        if (ok) {
            if (!markers.isEmpty()) {
                QFile m(outputs.first() + ".marcadores.txt");
                if (m.open(QIODevice::WriteOnly | QIODevice::NewOnly)) m.write(markers.join('\n').toUtf8());
            }
            QDir(temp).removeRecursively();  // apenas os temporários criados pelo app
            notify("Gravação finalizada", outputs.join('\n'));
        } else {
            notify("Falha ao exportar", "Os arquivos originais foram mantidos em " + temp, true);
        }
        changed();
    };
    if (!blocking) { runQueue(commands, done); return; }
    bool ok = true;
    for (const QStringList& args : commands) {
        QProcess p;
        p.start(ffmpeg(), args);
        ok = ok && p.waitForFinished(-1) && p.exitCode() == 0;
    }
    done(ok);
}

void Recorder::recover(const QString& temp) {
    if (state_ != State::Idle) return;
    tempDir_ = temp;
    markers_.clear();
    finalize(true);
}

void Recorder::startReplay() {
    if (replay_) return;
    Job job;
    replayDir_ = app_.folder("temp") + "/santa_replay";
    QString error = checkFolder(replayDir_);
    if (error.isEmpty()) buildJob(job, true, error);
    if (error.isEmpty()) addAudio(job, replayFeeders_, error);
    if (!error.isEmpty()) {
        replayFeeders_.clear();
        notify("Replay Buffer", error, true);
        return;
    }
    QDir dir(replayDir_);
    for (const QString& f : dir.entryList({"seg*.ts", "list.csv"}, QDir::Files)) dir.remove(f);
    replaySeconds_ = app_.num("replay.seconds", 30, 5, 3600);
    const qint64 limitMb = app_.num("replay.limit_mb", 4096, 200, 200000);
    const qint64 kbps = job.video.bitrateKbps + job.video.audioKbps;
    const int fit = int(limitMb * 8000 / kbps) - kReplayMargin;
    if (fit < replaySeconds_) {
        replaySeconds_ = std::max(5, fit);
        notify("Replay Buffer", QString("Duração reduzida para %1 s pelo limite de disco.").arg(replaySeconds_), true);
    }
    replay_ = launch(replayArgs(job, replayDir_.toStdString(), replaySeconds_), false);
    const bool direct = job.gpuFrames && (job.encoder.find("nvenc") != std::string::npos ||
                                          job.encoder.find("amf") != std::string::npos);
    QElapsedTimer started;
    started.start();
    QProcess* p = replay_;
    auto ended = [this, p, direct, started] {
        if (p != replay_) return;
        replay_ = nullptr;
        p->deleteLater();
        replayFeeders_.clear();
        if (direct && started.elapsed() < 5000) {
            gpuOk_ = false;
            startReplay();
            return;
        }
        notify("Replay Buffer parou", lastError_, true);
        changed();
    };
    connect(p, &QProcess::finished, this, ended);
    connect(p, &QProcess::errorOccurred, this, [ended](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) ended();
    });
    changed();
}

void Recorder::stopReplay() {
    if (!replay_) return;
    QProcess* p = replay_;
    replay_ = nullptr;
    quitProcess(p);
    replayFeeders_.clear();
    changed();
}

void Recorder::saveReplay() {
    if (!replay_) { notify("Replay Buffer", "O Replay Buffer está desligado.", true); return; }
    const QString error = checkFolder(app_.folder("clips"));
    if (!error.isEmpty()) { notify("Falha ao salvar clipe", error, true); return; }
    // Copia primeiro para o anel não sobrescrever durante a exportação.
    const QString copy = replayDir_ + QString("/save%1").arg(++saveCount_);
    QDir().mkpath(copy);
    std::vector<std::filesystem::path> files;
    for (const auto& segment : replaySegments(toPath(replayDir_), replaySeconds_)) {
        const QString target = copy + "/" + fromPath(segment.filename());
        QFile::remove(target);
        if (QFile::copy(fromPath(segment), target)) files.push_back(toPath(target));
    }
    if (files.empty()) { notify("Replay Buffer", "Ainda não há vídeo suficiente.", true); return; }
    QFile list(copy + "/list.txt");
    if (list.open(QIODevice::WriteOnly | QIODevice::Truncate)) list.write(QByteArray::fromStdString(concatList(files)));
    list.close();
    const QString out = outputPath(app_.folder("clips"), "names.clip", "SantaClip_{data}_{hora}",
                                   QString::fromStdString(app_.config().container));
    runQueue({toList(concatArgs((copy + "/list.txt").toStdString(), out.toStdString()))}, [this, copy, out](bool ok) {
        QDir(copy).removeRecursively();
        if (ok) notify("Clipe salvo", out);
        else notify("Falha ao salvar clipe", "Veja os logs.", true);
        changed();
    });
}

void Recorder::tick() {
    if (state_ != State::Recording) return;
    const QStorageInfo disk(app_.folder("recordings"));
    if (!disk.isValid() || !disk.isReady() || disk.bytesAvailable() < (500LL << 20)) {
        notify("Falta de espaço", "Gravação encerrada com segurança.", true);
        stop();
    }
}

int Recorder::processMemoryMb() const {
    int mb = SystemStats::processMemoryMb(QCoreApplication::applicationPid());
    for (QProcess* p : {process_, replay_})
        if (p) mb += SystemStats::processMemoryMb(p->processId());
    return mb;
}

qint64 Recorder::replayBytes() const {
    qint64 total = 0;
    if (replay_)
        for (const QFileInfo& f : QDir(replayDir_).entryInfoList({"seg*.ts"}, QDir::Files)) total += f.size();
    return total;
}

void Recorder::shutdown() {
    onChange = nullptr;
    onNotify = nullptr;
    stopReplay();
    stop(true);
    mic.stop();
    system.stop();
}
