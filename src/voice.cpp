#include "voice.h"
#include <cmath>
#include <cstring>
#include <algorithm>

#pragma comment(lib, "winmm.lib")

namespace EarthVoice {

namespace {

const int kIndexTable[16] = {
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8
};

const int kStepTable[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

inline uint8_t EncodeNibble(int16_t sample, int& predictor, int& step_index) {
    int step = kStepTable[step_index];
    int diff = sample - predictor;
    uint8_t nibble = 0;
    if (diff < 0) {
        nibble = 8;
        diff = -diff;
    }
    int vpdiff = (step >> 3);
    if (diff >= step) {
        nibble |= 4;
        diff -= step;
        vpdiff += step;
    }
    step >>= 1;
    if (diff >= step) {
        nibble |= 2;
        diff -= step;
        vpdiff += step;
    }
    step >>= 1;
    if (diff >= step) {
        nibble |= 1;
        vpdiff += step;
    }
    if (nibble & 8) {
        predictor -= vpdiff;
    } else {
        predictor += vpdiff;
    }
    predictor = std::clamp(predictor, -32768, 32767);
    step_index = std::clamp(step_index + kIndexTable[nibble], 0, 88);
    return nibble & 0x0F;
}

inline int16_t DecodeNibble(uint8_t nibble, int& predictor, int& step_index) {
    int step = kStepTable[step_index];
    int vpdiff = (step >> 3);
    if (nibble & 4) vpdiff += step;
    if (nibble & 2) vpdiff += (step >> 1);
    if (nibble & 1) vpdiff += (step >> 2);
    if (nibble & 8) {
        predictor -= vpdiff;
    } else {
        predictor += vpdiff;
    }
    predictor = std::clamp(predictor, -32768, 32767);
    step_index = std::clamp(step_index + kIndexTable[nibble & 0x0F], 0, 88);
    return static_cast<int16_t>(predictor);
}

float ComputeRms(const int16_t* samples, size_t count) {
    if (count == 0) return 0.0f;
    double sum_sq = 0.0;
    for (size_t i = 0; i < count; ++i) {
        double v = static_cast<double>(samples[i]) / 32768.0;
        sum_sq += v * v;
    }
    return static_cast<float>(std::sqrt(sum_sq / static_cast<double>(count)));
}

// Map typical voice RMS (0.015 .. 0.25) to a [0.0 .. 1.0] indicator level
float RmsToLevel(float rms) {
    if (rms < 0.012f) return 0.0f;
    return std::clamp((rms - 0.012f) * 6.0f, 0.0f, 1.0f);
}

float ComputeRmsLevel(const int16_t* samples, size_t count) {
    return RmsToLevel(ComputeRms(samples, count));
}

} // namespace

void GlobalVoiceManager::EncodeAdpcm(const int16_t* pcm, size_t sample_count, uint8_t* out_adpcm,
                                     AdpcmState* state) {
    if (!pcm || !out_adpcm || sample_count == 0) return;
    int predictor = state ? state->predictor : pcm[0];
    int step_index = state ? std::clamp(state->step_index, 0, 88) : 0;
    int16_t pred16 = static_cast<int16_t>(predictor);
    std::memcpy(out_adpcm, &pred16, 2);
    out_adpcm[2] = static_cast<uint8_t>(step_index);
    out_adpcm[3] = 0;

    uint8_t* dst = out_adpcm + 4;
    for (size_t i = 0; i + 1 < sample_count; i += 2) {
        uint8_t n0 = EncodeNibble(pcm[i], predictor, step_index);
        uint8_t n1 = EncodeNibble(pcm[i + 1], predictor, step_index);
        *dst++ = static_cast<uint8_t>(n0 | (n1 << 4));
    }
    if (state) {
        state->predictor = predictor;
        state->step_index = step_index;
    }
}

void GlobalVoiceManager::DecodeAdpcm(const uint8_t* adpcm, size_t adpcm_bytes, int16_t* out_pcm, size_t max_samples) {
    if (!adpcm || !out_pcm || adpcm_bytes <= 4) return;
    int16_t pred16 = 0;
    std::memcpy(&pred16, adpcm, 2);
    int predictor = pred16;
    int step_index = std::clamp(static_cast<int>(adpcm[2]), 0, 88);

    size_t sample_idx = 0;
    for (size_t i = 4; i < adpcm_bytes && sample_idx + 1 < max_samples; ++i) {
        uint8_t byte = adpcm[i];
        out_pcm[sample_idx++] = DecodeNibble(byte & 0x0F, predictor, step_index);
        out_pcm[sample_idx++] = DecodeNibble((byte >> 4) & 0x0F, predictor, step_index);
    }
}

GlobalVoiceManager::GlobalVoiceManager() = default;

GlobalVoiceManager::~GlobalVoiceManager() {
    Shutdown();
}

bool GlobalVoiceManager::Initialize(SendVoiceCallback on_encoded_frame) {
    if (running_.load()) return true;
    send_callback_ = std::move(on_encoded_frame);

    audio_event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!audio_event_) return false;

    // Stereo output format (2 channels, 16 kHz, 16-bit) for directional proximity + global voice mixing
    WAVEFORMATEX wfx_out = {};
    wfx_out.wFormatTag = WAVE_FORMAT_PCM;
    wfx_out.nChannels = kOutputChannels;
    wfx_out.nSamplesPerSec = kSampleRate;
    wfx_out.wBitsPerSample = 16;
    wfx_out.nBlockAlign = static_cast<WORD>(kOutputChannels * sizeof(int16_t));
    wfx_out.nAvgBytesPerSec = kSampleRate * wfx_out.nBlockAlign;

    // Open stereo audio output (headset speakers)
    MMRESULT res_out = waveOutOpen(&wave_out_, WAVE_MAPPER, &wfx_out,
                                   reinterpret_cast<DWORD_PTR>(audio_event_), 0, CALLBACK_EVENT);
    if (res_out == MMSYSERR_NOERROR && wave_out_) {
        for (int i = 0; i < kNumWaveBuffers; ++i) {
            std::memset(&out_headers_[i], 0, sizeof(WAVEHDR));
            std::memset(out_buffers_[i], 0, sizeof(out_buffers_[i]));
            out_headers_[i].lpData = reinterpret_cast<LPSTR>(out_buffers_[i]);
            out_headers_[i].dwBufferLength = kFrameSamples * kOutputChannels * sizeof(int16_t);
            waveOutPrepareHeader(wave_out_, &out_headers_[i], sizeof(WAVEHDR));
            waveOutWrite(wave_out_, &out_headers_[i], sizeof(WAVEHDR));
        }
    }

    // Mono input format (1 channel, 16 kHz, 16-bit) for microphone capture & IMA-ADPCM encoding
    WAVEFORMATEX wfx_in = {};
    wfx_in.wFormatTag = WAVE_FORMAT_PCM;
    wfx_in.nChannels = 1;
    wfx_in.nSamplesPerSec = kSampleRate;
    wfx_in.wBitsPerSample = 16;
    wfx_in.nBlockAlign = sizeof(int16_t);
    wfx_in.nAvgBytesPerSec = kSampleRate * sizeof(int16_t);

    // Open microphone input
    MMRESULT res_in = waveInOpen(&wave_in_, WAVE_MAPPER, &wfx_in,
                                 reinterpret_cast<DWORD_PTR>(audio_event_), 0, CALLBACK_EVENT);
    if (res_in == MMSYSERR_NOERROR && wave_in_) {
        for (int i = 0; i < kNumWaveBuffers; ++i) {
            std::memset(&in_headers_[i], 0, sizeof(WAVEHDR));
            std::memset(in_buffers_[i], 0, sizeof(in_buffers_[i]));
            in_headers_[i].lpData = reinterpret_cast<LPSTR>(in_buffers_[i]);
            in_headers_[i].dwBufferLength = kFrameSamples * sizeof(int16_t);
            waveInPrepareHeader(wave_in_, &in_headers_[i], sizeof(WAVEHDR));
            waveInAddBuffer(wave_in_, &in_headers_[i], sizeof(WAVEHDR));
        }
        waveInStart(wave_in_);
    }

    running_.store(true);
    worker_thread_ = CreateThread(nullptr, 0, [](LPVOID param) -> DWORD {
        static_cast<GlobalVoiceManager*>(param)->AudioWorkerLoop();
        return 0;
    }, this, 0, nullptr);

    return true;
}

void GlobalVoiceManager::Shutdown() {
    if (!running_.exchange(false)) return;
    if (audio_event_) {
        SetEvent(audio_event_);
    }
    if (worker_thread_) {
        WaitForSingleObject(worker_thread_, 1500);
        CloseHandle(worker_thread_);
        worker_thread_ = nullptr;
    }
    if (wave_in_) {
        waveInStop(wave_in_);
        waveInReset(wave_in_);
        for (int i = 0; i < kNumWaveBuffers; ++i) {
            waveInUnprepareHeader(wave_in_, &in_headers_[i], sizeof(WAVEHDR));
        }
        waveInClose(wave_in_);
        wave_in_ = nullptr;
    }
    if (wave_out_) {
        waveOutReset(wave_out_);
        for (int i = 0; i < kNumWaveBuffers; ++i) {
            waveOutUnprepareHeader(wave_out_, &out_headers_[i], sizeof(WAVEHDR));
        }
        waveOutClose(wave_out_);
        wave_out_ = nullptr;
    }
    if (audio_event_) {
        CloseHandle(audio_event_);
        audio_event_ = nullptr;
    }
}

void GlobalVoiceManager::AudioWorkerLoop() {
    uint8_t adpcm_packet[kAdpcmPayloadBytes];
    uint8_t prev_packet[kAdpcmPayloadBytes];
    bool prev_packet_valid = false;
    AdpcmState enc_state;
    int hang_frames = 0;
    // The driver fills and plays buffers in the order they were queued. Walk them in that same
    // order: scanning from index 0 would send mic frames out of order whenever several finished
    // while this thread was asleep.
    int next_in = 0;
    int next_out = 0;

    while (running_.load()) {
        WaitForSingleObject(audio_event_, 10);
        if (!running_.load()) break;

        // 1. Process captured microphone buffers
        while (wave_in_ && (in_headers_[next_in].dwFlags & WHDR_DONE)) {
            WAVEHDR& hdr = in_headers_[next_in];
            const int16_t* frame = in_buffers_[next_in];
            if (!mic_muted_.load()) {
                float rms = ComputeRms(frame, kFrameSamples);
                float level = RmsToLevel(rms);
                float prev = local_voice_level_.load();
                local_voice_level_.store(level > prev ? level : (prev * 0.8f));

                // Always run the coder so its state tracks the signal even between sentences.
                EncodeAdpcm(frame, kFrameSamples, adpcm_packet, &enc_state);
                if (rms > kVoiceGateRms) {
                    if (hang_frames == 0 && prev_packet_valid && send_callback_) {
                        send_callback_(prev_packet, kAdpcmPayloadBytes); // pre-roll: speech onset
                    }
                    hang_frames = kVoiceHangFrames;
                }
                if (hang_frames > 0) {
                    --hang_frames;
                    if (send_callback_) send_callback_(adpcm_packet, kAdpcmPayloadBytes);
                }
                std::memcpy(prev_packet, adpcm_packet, kAdpcmPayloadBytes);
                prev_packet_valid = true;
            } else {
                local_voice_level_.store(0.0f);
                hang_frames = 0;
                prev_packet_valid = false;
                enc_state = AdpcmState{};
            }
            hdr.dwFlags &= ~WHDR_DONE;
            waveInAddBuffer(wave_in_, &hdr, sizeof(WAVEHDR));
            next_in = (next_in + 1) % kNumWaveBuffers;
        }

        // 2. Refill global audio playback buffers
        while (wave_out_ && (out_headers_[next_out].dwFlags & WHDR_DONE)) {
            MixOutputBuffer(out_buffers_[next_out], kFrameSamples);
            out_headers_[next_out].dwFlags &= ~WHDR_DONE;
            waveOutWrite(wave_out_, &out_headers_[next_out], sizeof(WAVEHDR));
            next_out = (next_out + 1) % kNumWaveBuffers;
        }
    }
}

void GlobalVoiceManager::OnRemoteAdpcmFrame(uint64_t peer_id, uint32_t seq, const uint8_t* data, size_t len) {
    if (!data || len < kAdpcmPayloadBytes) return;
    int16_t decoded[kFrameSamples] = {};
    DecodeAdpcm(data, kAdpcmPayloadBytes, decoded, kFrameSamples);
    float level = ComputeRmsLevel(decoded, kFrameSamples);
    uint64_t now = GetTickCount64();

    std::lock_guard<std::mutex> lock(peers_mutex_);
    auto& stream = peer_streams_[peer_id];

    if (stream.has_seq) {
        int32_t diff = static_cast<int32_t>(seq - stream.last_seq);
        // Duplicate or arrived after a newer frame: playing it would scramble the audio.
        // A large backwards jump means the peer restarted its counter, so accept that.
        if (diff <= 0 && diff > -1000) return;
        // A few frames lost mid-sentence: fill the hole with the last frame, fading out,
        // instead of letting the playback run dry and rebuffer.
        uint32_t lost = (diff > 1) ? static_cast<uint32_t>(diff - 1) : 0;
        if (lost > 0 && lost <= kMaxConcealFrames && now - stream.last_packet_tick < 200) {
            int16_t filler[kFrameSamples];
            float gain = 0.5f;
            for (uint32_t k = 0; k < lost; ++k, gain *= 0.5f) {
                for (size_t i = 0; i < kFrameSamples; ++i) {
                    filler[i] = static_cast<int16_t>(stream.last_frame[i] * gain);
                }
                PushSamplesLocked(stream, filler, kFrameSamples);
            }
        }
    }
    stream.has_seq = true;
    stream.last_seq = seq;
    std::memcpy(stream.last_frame, decoded, sizeof(decoded));

    stream.current_level = std::max(level, stream.current_level * 0.85f);
    stream.last_packet_tick = now;
    PushSamplesLocked(stream, decoded, kFrameSamples);
}

void GlobalVoiceManager::PushSamplesLocked(PeerAudioStream& stream, const int16_t* samples, size_t sample_count) {
    const size_t cap = stream.ring_buffer.size();
    for (size_t i = 0; i < sample_count; ++i) {
        stream.ring_buffer[stream.write_pos] = samples[i];
        stream.write_pos = (stream.write_pos + 1) % cap;
        if (stream.available < cap) {
            stream.available++;
        } else {
            stream.read_pos = (stream.read_pos + 1) % cap;
        }
    }
    // A burst after a stall (or a sender whose clock runs slightly fast) piles up delay:
    // skip the oldest audio so the conversation stays near real time.
    if (stream.available > kJitterMaxFrames * kFrameSamples) {
        size_t drop = stream.available - kJitterTargetFrames * kFrameSamples;
        stream.read_pos = (stream.read_pos + drop) % cap;
        stream.available -= drop;
    }
    if (stream.priming && stream.available >= kJitterTargetFrames * kFrameSamples) {
        stream.priming = false;
    }
}

void GlobalVoiceManager::ComputeSpatialVoiceGains(
    const EarthMath::Vec3d& listener_pos_start,
    const EarthMath::Quatd& listener_rot_start,
    const EarthMath::Vec3d& speaker_pos_start,
    float& out_gain_left,
    float& out_gain_right,
    float& out_global_blend) {

    EarthMath::Vec3d delta = speaker_pos_start - listener_pos_start;
    double dist = delta.Length();

    // Compute smoothstep transition factor in [0.0 .. 1.0]:
    //   dist <= 8m  -> 0.0 (100% directional proximity chat)
    //   8m < dist < 25m -> smooth Hermite transition
    //   dist >= 25m -> 1.0 (100% globally-audible chat)
    double t = std::clamp((dist - kProximityFullDistMeters) / (kGlobalFullDistMeters - kProximityFullDistMeters), 0.0, 1.0);
    double global_blend = t * t * (3.0 - 2.0 * t);
    out_global_blend = static_cast<float>(global_blend);

    // Compute directional proximity Left/Right stereo gains in listener's HMD reference frame
    double pan_right = 0.0;
    double front_dot = 1.0;
    if (dist > 1e-4) {
        EarthMath::Vec3d dir = delta / dist;
        EarthMath::Vec3d head_right = listener_rot_start.Rotate({1.0, 0.0, 0.0});
        EarthMath::Vec3d head_fwd   = listener_rot_start.Rotate({0.0, 0.0, -1.0});
        pan_right = std::clamp(dir.Dot(head_right), -1.0, 1.0);
        front_dot = std::clamp(dir.Dot(head_fwd),   -1.0, 1.0);
    }

    // Constant-power stereo pan law with natural interaural level difference (ILD)
    // pan_right in [-1..+1] maps to pan_angle in [0.075*pi .. 0.425*pi] so the opposite ear retains ~12% bleed
    double pan_angle = (EarthMath::kPi * 0.25) * (pan_right * 0.85 + 1.0);
    double dir_l = std::cos(pan_angle);
    double dir_r = std::sin(pan_angle);

    // Subtle front/back head-shadowing cue when speaker is behind the listener in proximity mode
    double fb_atten = (front_dot < 0.0) ? (1.0 + 0.12 * front_dot) : 1.0;

    // Proximity distance attenuation within [0 .. 8m] (1.0 at <=1.2m, tapering to 0.65 at 8m)
    double prox_dist_t = std::clamp((dist - 1.2) / (kProximityFullDistMeters - 1.2), 0.0, 1.0);
    double prox_atten = (1.0 - 0.35 * prox_dist_t) * fb_atten;

    // Normalize so straight-ahead at close range has ~0.95 gain per ear
    constexpr double kProxNorm = 1.3435; // ~ 0.95 / cos(pi/4)
    double prox_gain_l = std::clamp(dir_l * prox_atten * kProxNorm, 0.0, 1.25);
    double prox_gain_r = std::clamp(dir_r * prox_atten * kProxNorm, 0.0, 1.25);

    // Far-field global mode: clear, centered, constant-volume audio in both ears
    constexpr double kGlobalGain = 0.85;

    out_gain_left  = static_cast<float>((1.0 - global_blend) * prox_gain_l + global_blend * kGlobalGain);
    out_gain_right = static_cast<float>((1.0 - global_blend) * prox_gain_r + global_blend * kGlobalGain);
}

void GlobalVoiceManager::UpdatePeerSpatialPose(
    uint64_t peer_id,
    const EarthMath::Vec3d& listener_pos_start,
    const EarthMath::Quatd& listener_rot_start,
    const EarthMath::Vec3d& speaker_pos_start) {

    float gain_l = 0.85f, gain_r = 0.85f, blend = 1.0f;
    ComputeSpatialVoiceGains(listener_pos_start, listener_rot_start, speaker_pos_start, gain_l, gain_r, blend);

    std::lock_guard<std::mutex> lock(peers_mutex_);
    auto& stream = peer_streams_[peer_id];
    stream.target_gain_l = gain_l;
    stream.target_gain_r = gain_r;
    stream.global_blend  = blend;
}

float GlobalVoiceManager::GetPeerGlobalBlend(uint64_t peer_id) {
    std::lock_guard<std::mutex> lock(peers_mutex_);
    auto it = peer_streams_.find(peer_id);
    if (it == peer_streams_.end()) return 1.0f;
    return it->second.global_blend;
}

void GlobalVoiceManager::MixOutputBuffer(int16_t* out_stereo_pcm, size_t frame_samples) {
    std::memset(out_stereo_pcm, 0, frame_samples * kOutputChannels * sizeof(int16_t));
    float master_vol = playback_volume_.load();
    uint64_t now = GetTickCount64();

    std::lock_guard<std::mutex> lock(peers_mutex_);
    for (auto& kv : peer_streams_) {
        auto& stream = kv.second;
        if (now - stream.last_packet_tick > 250) {
            stream.current_level *= 0.7f;
            if (stream.current_level < 0.01f) stream.current_level = 0.0f;
        }
        if (stream.priming) {
            stream.smooth_gain_l = stream.target_gain_l;
            stream.smooth_gain_r = stream.target_gain_r;
            continue;
        }
        if (stream.available == 0) {
            stream.priming = true;
            continue;
        }
        // Ran short (end of a sentence, or the network fell behind): play what is left with a
        // fade-out instead of a hard cut, then rebuffer.
        const size_t n = std::min(stream.available, frame_samples);
        const bool underrun = n < frame_samples;
        const size_t cap = stream.ring_buffer.size();
        const float inv_n = (frame_samples > 0) ? (1.0f / static_cast<float>(frame_samples)) : 1.0f;
        const float step_l = (stream.target_gain_l - stream.smooth_gain_l) * inv_n;
        const float step_r = (stream.target_gain_r - stream.smooth_gain_r) * inv_n;

        float gl = stream.smooth_gain_l;
        float gr = stream.smooth_gain_r;

        for (size_t i = 0; i < n; ++i) {
            float fade = underrun ? static_cast<float>(n - i) / static_cast<float>(n) : 1.0f;
            float mono_sample = static_cast<float>(stream.ring_buffer[stream.read_pos]) * master_vol * fade;
            stream.read_pos = (stream.read_pos + 1) % cap;

            gl += step_l;
            gr += step_r;

            int32_t mixed_l = out_stereo_pcm[i * 2 + 0] + static_cast<int32_t>(mono_sample * gl);
            int32_t mixed_r = out_stereo_pcm[i * 2 + 1] + static_cast<int32_t>(mono_sample * gr);
            out_stereo_pcm[i * 2 + 0] = static_cast<int16_t>(std::clamp(mixed_l, -32768, 32767));
            out_stereo_pcm[i * 2 + 1] = static_cast<int16_t>(std::clamp(mixed_r, -32768, 32767));
        }
        stream.smooth_gain_l = stream.target_gain_l;
        stream.smooth_gain_r = stream.target_gain_r;
        stream.available -= n;
        if (underrun) stream.priming = true;
    }
}

float GlobalVoiceManager::GetPeerVoiceLevel(uint64_t peer_id) {
    std::lock_guard<std::mutex> lock(peers_mutex_);
    auto it = peer_streams_.find(peer_id);
    if (it == peer_streams_.end()) return 0.0f;
    uint64_t now = GetTickCount64();
    if (now - it->second.last_packet_tick > 300) return 0.0f;
    return it->second.current_level;
}

} // namespace EarthVoice
