#pragma once
#include <windows.h>

#include <QList>
#include <QString>
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

struct AudioDevice { QString id, name; };
QList<AudioDevice> audioDevices(bool input);

// Fila limitada (1 s): nunca cresce sem controle.
struct Ring {
    std::mutex mutex;
    std::deque<float> data;
    size_t limit = 96000;
    void push(const float* p, size_t n);
    void pop(float* p, size_t n, size_t maxBacklog);
    void clear();
};

// Captura WASAPI de um microfone, ou do áudio do sistema (loopback).
class AudioSource {
public:
    ~AudioSource() { stop(); }
    void start(const QString& deviceId, bool loopback, int rate, int channels);
    void stop();
    void attach(std::shared_ptr<Ring> ring);

    std::atomic<float> gain{1.0f}, level{0.0f};
    std::atomic<bool> muted{false}, monitor{false}, failed{false};

private:
    void run(QString deviceId, bool loopback, int rate, int channels);
    std::thread thread_;
    std::atomic<bool> quit_{false};
    std::mutex mutex_;
    std::vector<std::weak_ptr<Ring>> rings_;
};

// Escreve o áudio em um pipe nomeado, no ritmo do relógio (preenche silêncio).
class PipeFeeder {
public:
    PipeFeeder(const QString& name, AudioSource& source, int rate, int channels);
    ~PipeFeeder();
    QString path() const { return path_; }

private:
    void run(int rate, int channels);
    QString path_;
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
    std::shared_ptr<Ring> ring_ = std::make_shared<Ring>();
    std::atomic<bool> quit_{false};
    std::thread thread_;
};
