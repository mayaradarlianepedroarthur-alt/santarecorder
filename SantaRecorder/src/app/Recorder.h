#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <functional>
#include <memory>
#include <vector>

#include "App.h"
#include "Audio.h"
#include "Media.h"

class Recorder : public QObject {
public:
    enum class State { Idle, Recording, Paused, Finishing };
    struct Stats { double fps = 0, kbps = 0; int dropped = 0; };

    Recorder(App& app, QObject* parent);
    ~Recorder() override;

    std::function<void()> onChange;
    std::function<void(const QString& title, const QString& text, bool error)> onNotify;

    static QString ffmpeg();
    static QString ffprobe();
    QStringList encoders();  // testados de verdade, uma vez

    void start();
    void pause();
    void resume();
    void stop(bool blocking = false);
    void markMoment();
    void startReplay();
    void stopReplay();
    void saveReplay();
    void recover(const QString& tempDir);
    void restartAudio();
    void applyAudioLevels();
    void tick();  // chamado a cada segundo
    void shutdown();

    State state() const { return state_; }
    bool replayActive() const { return replay_ != nullptr; }
    qint64 elapsedMs() const;
    Stats stats() const { return stats_; }
    QString encoderInUse() const { return job_.encoder.c_str(); }
    Size sizeInUse() const { return outputSize(job_.video, job_.target); }
    int processMemoryMb() const;
    qint64 replayBytes() const;

    AudioSource mic, system;

private:
    using Feeders = std::vector<std::unique_ptr<PipeFeeder>>;
    bool buildJob(Job& job, bool replay, QString& error);
    bool addAudio(Job& job, Feeders& feeders, QString& error);
    QString checkFolder(const QString& dir) const;
    void startPart();
    QProcess* launch(const Args& args, bool parseStats);
    void quitProcess(QProcess* p);
    void partEnded(QProcess* p);
    void finalize(bool blocking);
    void runQueue(QList<QStringList> commands, std::function<void(bool)> done);
    QString outputPath(const QString& dir, const QString& patternKey, const QString& fallback,
                       const QString& ext, const QString& suffix = QString());
    void notify(const QString& title, const QString& text, bool error = false);
    void changed() { if (onChange) onChange(); }

    App& app_;
    State state_ = State::Idle;
    Job job_;
    Feeders feeders_, replayFeeders_;
    QProcess* process_ = nullptr;
    QProcess* replay_ = nullptr;
    QString tempDir_, replayDir_, lastError_;
    QStringList markers_, encoders_;
    bool encodersProbed_ = false;
    bool gpuOk_ = true;
    int part_ = 0, replaySeconds_ = 30, saveCount_ = 0;
    qint64 accumulated_ = 0;
    QElapsedTimer clock_, partClock_;
    Stats stats_;
};
