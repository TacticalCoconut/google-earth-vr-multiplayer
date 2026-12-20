#pragma once
#include <windows.h>
#include <mmsystem.h>
#include <cstdint>
#include <vector>
#include <functional>
#include <mutex>
#include <unordered_map>
#include <atomic>
#include "earth_math.h"

namespace EarthVoice {

constexpr uint32_t kSampleRate = 16000;
constexpr uint32_t kFrameSamples = 320; // 20 ms per packet at 16 kHz
constexpr uint32_t kOutputChannels = 2; // Stereo output for 3D directional proximity chat
constexpr uint32_t kAdpcmPayloadBytes = 4 + (kFrameSamples / 2); // 164 bytes
constexpr double   kProximityFullDistMeters = 8.0;  // 0..8m in VR Start Space: 100% directional proximity chat
constexpr double   kGlobalFullDistMeters    = 25.0; // 8..25m: smooth transition to 100% globally-audible chat

// Receive jitter buffer, in 20 ms frames. Steam relay traffic and game-frame hitches deliver
// voice in bursts, so playback waits for a cushion before starting and drops backlog past the cap.
constexpr uint32_t kJitterTargetFrames = 5;  // 100 ms cushion before (re)starting playback
constexpr uint32_t kJitterMaxFrames    = 15; // > 300 ms queued: skip back down to the target
constexpr uint32_t kMaxConcealFrames   = 2;  // lost frames bridged by fading out the last frame

// Microphone gate: send while speech is above this RMS (about -46 dBFS), keep sending for the
// hang time after it falls below, and send the frame before the onset so first syllables survive.
constexpr float    kVoiceGateRms       = 0.005f;
constexpr int      kVoiceHangFrames    = 25; // 500 ms

// IMA-ADPCM coder state carried from one frame to the next. Each packet's header stores the
// state it starts from, so a lost packet never corrupts the ones after it.
struct AdpcmState {
    int predictor = 0;
    int step_index = 0;
};

class GlobalVoiceManager {
public:
    using SendVoiceCallback = std::function<void(const uint8_t* data, size_t len)>;

    GlobalVoiceManager();
    ~GlobalVoiceManager();

    bool Initialize(SendVoiceCallback on_encoded_frame);
    void Shutdown();

    // Push incoming IMA-ADPCM compressed voice frame from a remote peer. seq is the sender's
    // voice packet counter: duplicates and late packets are dropped, small gaps are concealed.
    void OnRemoteAdpcmFrame(uint64_t peer_id, uint32_t seq, const uint8_t* data, size_t len);

    // Mute / unmute local microphone
    void SetMicMuted(bool muted) { mic_muted_.store(muted); }
    bool IsMicMuted() const { return mic_muted_.load(); }
    void ToggleMicMuted() { mic_muted_.store(!mic_muted_.load()); }

    // Global playback volume (1.0f = 100%)
    void SetPlaybackVolume(float vol) { playback_volume_.store(vol); }
    float GetPlaybackVolume() const { return playback_volume_.load(); }

    // Voice activity level [0.0 .. 1.0] for visual indicator
    float GetLocalVoiceLevel() const { return local_voice_level_.load(); }
    float GetPeerVoiceLevel(uint64_t peer_id);
    float GetPeerGlobalBlend(uint64_t peer_id);

    // Updates a remote peer's 3D Start-Space position relative to the local listener's HMD
    // for hybrid Proximity (directional 3D stereo) -> Far-Field (globally-audible) voice mixing.
    void UpdatePeerSpatialPose(
        uint64_t peer_id,
        const EarthMath::Vec3d& listener_pos_start,
        const EarthMath::Quatd& listener_rot_start,
        const EarthMath::Vec3d& speaker_pos_start
    );

    // Computes Left/Right ear stereo gains and the [0..1] global blend factor:
    //   0.0 = pure directional proximity chat when players are close (<= 8m in Start Space)
    //   0.0 .. 1.0 = smooth transition from directional proximity to global audio (8m .. 25m)
    //   1.0 = pure globally-audible centered chat when players are far apart (>= 25m)
    static void ComputeSpatialVoiceGains(
        const EarthMath::Vec3d& listener_pos_start,
        const EarthMath::Quatd& listener_rot_start,
        const EarthMath::Vec3d& speaker_pos_start,
        float& out_gain_left,
        float& out_gain_right,
        float& out_global_blend
    );

    // Encode/Decode IMA-ADPCM helpers. Pass the stream's state to EncodeAdpcm so the coder keeps
    // its step size across frames; without it every frame restarts from the smallest step and
    // the start of each 20 ms frame is smeared.
    static void EncodeAdpcm(const int16_t* pcm, size_t sample_count, uint8_t* out_adpcm,
                            AdpcmState* state = nullptr);
    static void DecodeAdpcm(const uint8_t* adpcm, size_t adpcm_bytes, int16_t* out_pcm, size_t max_samples);

private:
    static constexpr int kNumWaveBuffers = 8;

    struct PeerAudioStream {
        std::vector<int16_t> ring_buffer;
        size_t read_pos = 0;
        size_t write_pos = 0;
        size_t available = 0;
        float current_level = 0.0f;
        float target_gain_l = 0.85f;
        float target_gain_r = 0.85f;
        float smooth_gain_l = 0.85f;
        float smooth_gain_r = 0.85f;
        float global_blend = 1.0f;
        uint64_t last_packet_tick = 0;
        bool priming = true;
        bool has_seq = false;
        uint32_t last_seq = 0;
        int16_t last_frame[kFrameSamples] = {};

        PeerAudioStream() : ring_buffer(kSampleRate * 2, 0) {} // 2-second ring buffer
    };

    static void PushSamplesLocked(PeerAudioStream& stream, const int16_t* samples, size_t sample_count);
    void AudioWorkerLoop();
    void MixOutputBuffer(int16_t* out_stereo_pcm, size_t frame_samples);

    std::atomic<bool> running_{false};
    std::atomic<bool> mic_muted_{false};
    std::atomic<float> playback_volume_{1.0f};
    std::atomic<float> local_voice_level_{0.0f};

    SendVoiceCallback send_callback_;
    HANDLE worker_thread_ = nullptr;
    HANDLE audio_event_ = nullptr;

    HWAVEIN wave_in_ = nullptr;
    HWAVEOUT wave_out_ = nullptr;
    WAVEHDR in_headers_[kNumWaveBuffers] = {};
    WAVEHDR out_headers_[kNumWaveBuffers] = {};
    int16_t in_buffers_[kNumWaveBuffers][kFrameSamples] = {};
    int16_t out_buffers_[kNumWaveBuffers][kFrameSamples * kOutputChannels] = {};

    std::mutex peers_mutex_;
    std::unordered_map<uint64_t, PeerAudioStream> peer_streams_;
};

} // namespace EarthVoice
