// SPDX-License-Identifier: GPL-3.0-or-later
// The host sink where there is no XAudio2 (it keeps that factory's name): libSceAudioOut on the PlayStation 5, none elsewhere.
// A port plays 256 frames at a time and sceAudioOutOutput waits until the one before has started, so a thread of its own feeds it from a
// queue; an empty queue plays silence and counts as an underrun.
#include "nxrt/audio_sink.h"

#if defined(__PROSPERO__)
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>
#include <vector>

#include "nxrt/log.h"

extern "C" {
int32_t sceAudioOutInit(void);
int32_t sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t frames, uint32_t rate, uint32_t format);
int32_t sceAudioOutClose(int32_t port);
int32_t sceAudioOutOutput(int32_t port, const void* pcm);
}

namespace nxrt::audio {
namespace {

constexpr int32_t kUserSystem = 0xFF, kPortMain = 0;
constexpr uint32_t kFormatS16Stereo = 1, kGrain = 256, kRate = 48000;
constexpr uint32_t kQueueFrames = kRate / 2;        // beyond half a second write() drops the new frames

class SceSink final : public AudioSink {
public:
    ~SceSink() override { close(); }

    bool open(uint32_t rate, uint32_t channels) override {
        close();
        if (rate != kRate || (channels != 2 && channels != 6)) {
            NXLOG_W("audio", "audioout: %u Hz with %u channels is not supported", rate, channels);
            return false;
        }
        static const int32_t init = sceAudioOutInit();
        port_ = sceAudioOutOpen(kUserSystem, kPortMain, 0, kGrain, kRate, kFormatS16Stereo);
        if (port_ < 0) {
            NXLOG_W("audio", "audioout: no port (0x%08x, init 0x%08x)", static_cast<unsigned>(port_), static_cast<unsigned>(init));
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(mu_);
            ring_.assign(size_t{kQueueFrames} * 2, 0);
            head_ = count_ = 0;
            started_ = false;
            stats_ = {};
            stats_.sample_rate = rate;
        }
        channels_ = channels;
        run_ = true;
        thread_ = CreateThread(nullptr, 0, [](void* p) -> DWORD { static_cast<SceSink*>(p)->feed(); return 0; }, this, 0, nullptr);
        if (thread_) return true;
        run_ = false;
        sceAudioOutClose(port_);
        port_ = -1;
        return false;
    }

    void close() override {
        if (port_ < 0) return;
        run_ = false;
        WaitForSingleObject(thread_, INFINITE);
        CloseHandle(thread_);
        thread_ = nullptr;
        sceAudioOutOutput(port_, nullptr);          // waits for the last block
        sceAudioOutClose(port_);
        port_ = -1;
        NXLOG_I("audio", "%s", format_stats(name(), stats()).c_str());
    }

    uint32_t write(const int16_t* pcm, uint32_t frames) override {
        std::lock_guard<std::mutex> lk(mu_);
        const uint32_t n = std::min(frames, kQueueFrames - std::min(count_, kQueueFrames));
        for (uint32_t i = 0; i < n; ++i, pcm += channels_) {
            int16_t* to = &ring_[size_t{(head_ + count_ + i) % kQueueFrames} * 2];
            if (channels_ == 2) {
                to[0] = pcm[0];
                to[1] = pcm[1];
            } else {                                // 5.1 (L R C LFE Ls Rs) to stereo: centre and surrounds at -3 dB, no LFE
                for (int c = 0; c < 2; ++c) {
                    const int v = pcm[c] + (pcm[2] * 181 >> 8) + (pcm[4 + c] * 181 >> 8);
                    to[c] = static_cast<int16_t>(std::clamp(v, -32768, 32767));
                }
            }
        }
        count_ += n;
        stats_.frames_written += frames;
        stats_.frames_accepted += n;
        stats_.frames_dropped += frames - n;
        stats_.queued_peak_frames = std::max(stats_.queued_peak_frames, count_);
        return n;
    }

    uint32_t queued_frames() override {
        std::lock_guard<std::mutex> lk(mu_);
        return count_;
    }
    bool has_device_clock() const override { return true; }
    const char* name() const override { return "audioout"; }
    SinkStats stats() override {
        std::lock_guard<std::mutex> lk(mu_);
        return stats_;
    }
    void set_paused(bool p) override { paused_ = p; }

private:
    void feed() {
        SetThreadDescription(GetCurrentThread(), L"audio out");
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
        alignas(64) int16_t block[2][kGrain * 2];   // the port reads a block while the next one is filled
        BoostLimiter limiter;
        for (int b = 0; run_; b ^= 1) {
            uint32_t n = 0;
            if (!paused_) {
                std::lock_guard<std::mutex> lk(mu_);
                n = std::min(count_, kGrain);
                for (uint32_t i = 0; i < n; ++i) std::memcpy(&block[b][i * 2], &ring_[size_t{(head_ + i) % kQueueFrames} * 2], 4);
                head_ = (head_ + n) % kQueueFrames;
                count_ -= n;
                if (n) {
                    stats_.queued_low_frames = started_ ? std::min(stats_.queued_low_frames, count_) : count_;
                    started_ = true;
                }
                if (started_ && n < kGrain) ++stats_.underruns;
            }
            std::memset(&block[b][n * 2], 0, size_t{kGrain - n} * 4);
            const float v = effective_volume();
            if (v > 1.0f) {
                apply_boost(block[b], kGrain, 2, v, kRate, limiter);
            } else if (v < 1.0f) {
                const int g = static_cast<int>(v * 32768.0f);
                for (int16_t& s : block[b]) s = static_cast<int16_t>(s * g >> 15);
            }
            if (sceAudioOutOutput(port_, block[b]) < 0) Sleep(5);       // refused (the port is being taken away): not a busy loop
        }
    }

    std::mutex mu_;                     // ring_, head_, count_, started_, stats_
    std::vector<int16_t> ring_;
    uint32_t head_ = 0, count_ = 0;
    bool started_ = false;
    SinkStats stats_;
    uint32_t channels_ = 2;
    int32_t port_ = -1;
    HANDLE thread_ = nullptr;
    std::atomic<bool> run_{false}, paused_{false};
};

}  // namespace

std::shared_ptr<AudioSink> make_xaudio2_sink() { return std::make_shared<SceSink>(); }
}  // namespace nxrt::audio
#else
namespace nxrt::audio {
std::shared_ptr<AudioSink> make_xaudio2_sink() { return nullptr; }
}  // namespace nxrt::audio
#endif
