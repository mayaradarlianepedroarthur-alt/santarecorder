#include "Audio.h"

#include <initguid.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace {
struct Com {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ~Com() { if (SUCCEEDED(hr)) CoUninitialize(); }
};
template <typename T>
struct Ptr {
    T* p = nullptr;
    ~Ptr() { if (p) p->Release(); }
    T* operator->() const { return p; }
    void** out() { return reinterpret_cast<void**>(&p); }
};

bool enumerator(Ptr<IMMDeviceEnumerator>& e) {
    return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      __uuidof(IMMDeviceEnumerator), e.out()));
}

bool openDevice(IMMDeviceEnumerator* e, const QString& id, EDataFlow flow, Ptr<IMMDevice>& dev) {
    if (!id.isEmpty()) return SUCCEEDED(e->GetDevice(reinterpret_cast<LPCWSTR>(id.utf16()), &dev.p));
    return SUCCEEDED(e->GetDefaultAudioEndpoint(flow, eConsole, &dev.p));
}

bool openClient(IMMDevice* dev, DWORD flags, int rate, int channels, Ptr<IAudioClient>& client) {
    if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, client.out()))) return false;
    WAVEFORMATEX f{};
    f.wFormatTag = 3;  // IEEE float
    f.nChannels = WORD(channels);
    f.nSamplesPerSec = DWORD(rate);
    f.wBitsPerSample = 32;
    f.nBlockAlign = WORD(channels * 4);
    f.nAvgBytesPerSec = f.nSamplesPerSec * f.nBlockAlign;
    flags |= AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    return SUCCEEDED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 2000000, 0, &f, nullptr));
}
}  // namespace

QList<AudioDevice> audioDevices(bool input) {
    QList<AudioDevice> list;
    Com com;
    Ptr<IMMDeviceEnumerator> e;
    Ptr<IMMDeviceCollection> all;
    if (!enumerator(e) || FAILED(e->EnumAudioEndpoints(input ? eCapture : eRender, DEVICE_STATE_ACTIVE, &all.p)))
        return list;
    UINT count = 0;
    all->GetCount(&count);
    for (UINT i = 0; i < count; ++i) {
        Ptr<IMMDevice> dev;
        Ptr<IPropertyStore> store;
        LPWSTR id = nullptr;
        if (FAILED(all->Item(i, &dev.p)) || FAILED(dev->GetId(&id))) continue;
        PROPVARIANT name;
        PropVariantInit(&name);
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &store.p)) &&
            SUCCEEDED(store->GetValue(PKEY_Device_FriendlyName, &name)) && name.vt == VT_LPWSTR)
            list.append({QString::fromWCharArray(id), QString::fromWCharArray(name.pwszVal)});
        PropVariantClear(&name);
        CoTaskMemFree(id);
    }
    return list;
}

void Ring::push(const float* p, size_t n) {
    std::lock_guard<std::mutex> lock(mutex);
    data.insert(data.end(), p, p + n);
    if (data.size() > limit) data.erase(data.begin(), data.end() - limit);
}

void Ring::pop(float* p, size_t n, size_t maxBacklog) {
    std::lock_guard<std::mutex> lock(mutex);
    if (data.size() > n + maxBacklog) data.erase(data.begin(), data.end() - (n + maxBacklog));
    const size_t have = std::min(n, data.size());
    std::copy(data.begin(), data.begin() + have, p);
    data.erase(data.begin(), data.begin() + have);
}

void Ring::clear() {
    std::lock_guard<std::mutex> lock(mutex);
    data.clear();
}

void AudioSource::start(const QString& deviceId, bool loopback, int rate, int channels) {
    stop();
    quit_ = false;
    failed = false;
    thread_ = std::thread(&AudioSource::run, this, deviceId, loopback, rate, channels);
}

void AudioSource::stop() {
    quit_ = true;
    if (thread_.joinable()) thread_.join();
    level = 0;
}

void AudioSource::attach(std::shared_ptr<Ring> ring) {
    std::lock_guard<std::mutex> lock(mutex_);
    rings_.erase(std::remove_if(rings_.begin(), rings_.end(), [](const auto& w) { return w.expired(); }),
                 rings_.end());
    rings_.push_back(ring);
}

void AudioSource::run(QString deviceId, bool loopback, int rate, int channels) {
    Com com;
    Ptr<IMMDeviceEnumerator> e;
    Ptr<IMMDevice> dev, out;
    Ptr<IAudioClient> client, render;
    Ptr<IAudioCaptureClient> capture;
    Ptr<IAudioRenderClient> renderer;
    if (!enumerator(e) || !openDevice(e.p, deviceId, loopback ? eRender : eCapture, dev) ||
        !openClient(dev.p, loopback ? AUDCLNT_STREAMFLAGS_LOOPBACK : 0, rate, channels, client) ||
        FAILED(client->GetService(__uuidof(IAudioCaptureClient), capture.out())) || FAILED(client->Start())) {
        failed = true;
        return;
    }
    // Retorno de áudio (só para o microfone, para não realimentar o sistema).
    UINT32 renderSize = 0;
    bool canMonitor = !loopback && openDevice(e.p, QString(), eRender, out) &&
                      openClient(out.p, 0, rate, channels, render) &&
                      SUCCEEDED(render->GetBufferSize(&renderSize)) &&
                      SUCCEEDED(render->GetService(__uuidof(IAudioRenderClient), renderer.out()));
    bool monitoring = false;
    std::vector<float> samples;

    while (!quit_) {
        Sleep(10);
        const bool want = canMonitor && monitor;
        if (want != monitoring) {
            if (want) render->Start(); else { render->Stop(); render->Reset(); }
            monitoring = want;
        }
        float peak = 0;
        UINT32 packet = 0;
        HRESULT hr = capture->GetNextPacketSize(&packet);
        while (SUCCEEDED(hr) && packet) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(hr = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
            samples.assign(size_t(frames) * channels, 0.0f);
            const float g = muted ? 0.0f : gain.load();
            if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                const float* in = reinterpret_cast<const float*>(data);
                for (size_t i = 0; i < samples.size(); ++i) {
                    samples[i] = std::clamp(in[i] * g, -1.0f, 1.0f);
                    peak = std::max(peak, std::fabs(samples[i]));
                }
            }
            capture->ReleaseBuffer(frames);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                for (auto& w : rings_)
                    if (auto r = w.lock()) r->push(samples.data(), samples.size());
            }
            if (monitoring) {
                UINT32 padding = 0;
                render->GetCurrentPadding(&padding);
                const UINT32 n = std::min(frames, renderSize - padding);
                BYTE* dst = nullptr;
                if (n && SUCCEEDED(renderer->GetBuffer(n, &dst))) {
                    memcpy(dst, samples.data(), size_t(n) * channels * 4);
                    renderer->ReleaseBuffer(n, 0);
                }
            }
            hr = capture->GetNextPacketSize(&packet);
        }
        level = std::max(peak, level.load() * 0.85f);
        if (FAILED(hr)) { failed = true; break; }  // dispositivo desconectado
    }
    client->Stop();
    if (monitoring) render->Stop();
}

PipeFeeder::PipeFeeder(const QString& name, AudioSource& source, int rate, int channels)
    : path_("\\\\.\\pipe\\" + name) {
    pipe_ = CreateNamedPipeW(reinterpret_cast<LPCWSTR>(path_.utf16()), PIPE_ACCESS_OUTBOUND,
                             PIPE_TYPE_BYTE | PIPE_WAIT, 1, 1 << 20, 0, 0, nullptr);
    ring_->limit = size_t(rate) * channels;
    source.attach(ring_);
    thread_ = std::thread(&PipeFeeder::run, this, rate, channels);
}

PipeFeeder::~PipeFeeder() {
    quit_ = true;
    // Libera um ConnectNamedPipe ou WriteFile que ainda esteja esperando.
    HANDLE dummy = CreateFileW(reinterpret_cast<LPCWSTR>(path_.utf16()), GENERIC_READ, 0, nullptr,
                               OPEN_EXISTING, 0, nullptr);
    if (dummy != INVALID_HANDLE_VALUE) CloseHandle(dummy);
    if (thread_.joinable()) {
        CancelSynchronousIo(thread_.native_handle());
        thread_.join();
    }
    if (pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_);
}

void PipeFeeder::run(int rate, int channels) {
    if (pipe_ == INVALID_HANDLE_VALUE) return;
    if (!ConnectNamedPipe(pipe_, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) return;
    ring_->clear();
    const auto start = std::chrono::steady_clock::now();
    long long written = 0;
    std::vector<float> buffer;
    while (!quit_) {
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
        // Atraso fixo de 30 ms para o dispositivo ter tempo de entregar as amostras.
        const long long frames = static_cast<long long>((elapsed.count() - 0.03) * rate) - written;
        if (frames > 0) {
            buffer.assign(size_t(frames) * channels, 0.0f);
            ring_->pop(buffer.data(), buffer.size(), size_t(rate) * channels / 5);
            DWORD done = 0;
            if (!WriteFile(pipe_, buffer.data(), DWORD(buffer.size() * 4), &done, nullptr)) break;
            written += frames;
        }
        Sleep(10);
    }
}
