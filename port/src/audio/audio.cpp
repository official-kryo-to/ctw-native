// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Kryo.to
// See LICENSE in the repository root.
#include "audio.h"
#include "os/datafile.h"
#include <SDL.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#define MINIMP3_IMPLEMENTATION
#include <minimp3_ex.h>

// Output is always 44.1 kHz stereo s16; tracks at other rates are resampled (linear) and mono is duplicated.
static const int kOutRate = 44100;
static SDL_AudioDeviceID g_dev = 0;

// MP3s are streamed through the data layer, so they can come from a folder or from inside the exe.
struct Mp3Source {
    DataFile file;
    mp3dec_io_t io{};
    bool open(const std::string& path) {
        if (!file.open(path)) return false;
        io.read = [](void* buf, size_t size, void* user) { return ((DataFile*)user)->read(buf, size); };
        io.read_data = &file;
        io.seek = [](uint64_t position, void* user) { return ((DataFile*)user)->seek(position) ? 0 : -1; };
        io.seek_data = &file;
        return true;
    }
};

struct Stream {
    Mp3Source source;
    mp3dec_ex_t dec{};
    bool open = false, loop = false, paused = false;
    int rate = 0, channels = 0;
    double pos = 0;                 // position in source frames (fractional, for resampling)
    std::vector<mp3d_sample_t> buf; // decoded source samples not yet consumed
    size_t bufFrames = 0, bufStart = 0;
    uint64_t framesPlayed = 0;
    double startSeconds = 0, duration = 0;
};
static Stream* g_music = nullptr;   // owned; swapped under the device lock, never moved/copied
static std::atomic<float> g_volume{0.8f};
static std::atomic<float> g_level{0.f};
// cRadioApp::InitFilters / ProcessFilters: nine one-pole low-passes at 20, 50, 100, 200, 400, 1000, 3000, 8000 and
// 21000 Hz; band i is the difference of filters i and i + 1, its energy smoothed (0.99902 per analysed sample, the
// original analysing 256 samples a 30 Hz frame). Run on every sample here with the same time constant.
struct BandFilters {
    float lp[9] = {}, energy[8] = {}, a[9] = {}, decay = 0.f;
    void init(int rate) {
        static const float freq[9] = {20, 50, 100, 200, 400, 1000, 3000, 8000, 21000};
        for (int k = 0; k < 9; ++k) a[k] = std::exp(-6.2831855f * std::min(freq[k], rate * 0.45f) / (float)rate);
        decay = std::pow(0.99902f, 256.f * 30.f / (float)rate);
    }
    void add(float x) {
        for (int k = 0; k < 9; ++k) lp[k] = a[k] * lp[k] + (1.f - a[k]) * x;
        for (int b = 0; b < 8; ++b) { const float d = lp[b + 1] - lp[b]; energy[b] = decay * energy[b] + (1.f - decay) * d * d; }
    }
};
static BandFilters g_bands;
static std::atomic<float> g_bandOut[8];

// Pull more source frames into s.buf. Returns false at end of stream (after looping if enabled).
static bool refill(Stream& s) {
    const size_t want = 4096 * (size_t)s.channels;
    // keep the frame at bufStart (needed for interpolation), drop the rest
    if (s.bufStart > 0) {
        size_t keep = (s.bufFrames - s.bufStart) * s.channels;
        memmove(s.buf.data(), s.buf.data() + s.bufStart * s.channels, keep * sizeof(mp3d_sample_t));
        s.bufFrames -= s.bufStart;
        s.pos -= (double)s.bufStart;
        s.bufStart = 0;
    }
    s.buf.resize(s.bufFrames * s.channels + want);
    size_t got = mp3dec_ex_read(&s.dec, s.buf.data() + s.bufFrames * s.channels, want);
    if (got == 0 && s.loop) {
        mp3dec_ex_seek(&s.dec, 0);
        got = mp3dec_ex_read(&s.dec, s.buf.data() + s.bufFrames * s.channels, want);
    }
    s.bufFrames += got / s.channels;
    s.buf.resize(s.bufFrames * s.channels);
    return got > 0;
}

struct SfxVoice {
    std::vector<unsigned char> data;
    unsigned len = 0;
    double pos = 0, step = 1;
    float vol = 1, pan = 0, pitch = 1;
    int rate = 22050, id = 0;
    bool loop = false, active = false;
    bool pauseWithWorld = true;
};
static SfxVoice g_sfx[32];
static int g_sfxNext = 1;
static std::atomic<float> g_sfxVolume{0.8f};
static bool g_sfxPaused = false;   // protected by the audio device lock

static void mixSfx(int16_t* out, int frames) {
    const float master = g_sfxVolume.load();
    for (SfxVoice& v : g_sfx) {
        if (!v.active || (g_sfxPaused && v.pauseWithWorld)) continue;
        const double step = (double)v.rate * v.pitch / kOutRate;
        // equal-power pan
        float a = (v.pan + 1.f) * 0.25f * 3.14159265f;
        float gl = cosf(a) * v.vol * master * 256.f, gr = sinf(a) * v.vol * master * 256.f;
        for (int i = 0; i < frames; ++i) {
            unsigned i0 = (unsigned)v.pos;
            if (i0 >= v.len) {
                if (!v.loop || !v.len) { v.active = false; break; }
                v.pos -= v.len * (double)(unsigned)(v.pos / v.len);
                i0 = (unsigned)v.pos;
            }
            float s = (float)v.data[i0] - 128.f;
            int l = out[i * 2] + (int)(s * gl), r = out[i * 2 + 1] + (int)(s * gr);
            out[i * 2] = (int16_t)std::max(-32768, std::min(32767, l));
            out[i * 2 + 1] = (int16_t)std::max(-32768, std::min(32767, r));
            v.pos += step;
        }
    }
}

static int playSfx(const unsigned char* pcm, unsigned len, int rate, float volume, float pan, bool loop, bool pauseWithWorld) {
    if (!g_dev || !pcm || !len) return 0;
    SDL_LockAudioDevice(g_dev);
    int h = 0;
    for (SfxVoice& v : g_sfx)
        if (!v.active) {
            v = SfxVoice{};
            v.data.assign(pcm, pcm + len); v.len = len; v.rate = rate > 0 ? rate : 22050;
            v.vol = volume; v.pan = pan; v.loop = loop; v.active = true;
            v.pauseWithWorld = pauseWithWorld;
            v.id = h = g_sfxNext++;
            if (g_sfxNext <= 0) g_sfxNext = 1;
            break;
        }
    SDL_UnlockAudioDevice(g_dev);
    return h;
}

int Audio_SfxPlay(const unsigned char* pcm, unsigned len, int rate, float volume, float pan, bool loop) {
    return playSfx(pcm,len,rate,volume,pan,loop,true);
}

int Audio_HudSfxPlay(const unsigned char* pcm, unsigned len, int rate, float volume) {
    return playSfx(pcm,len,rate,volume,0.f,false,false);
}

static SfxVoice* findVoice(int h) {
    for (SfxVoice& v : g_sfx)
        if (v.active && v.id == h) return &v;
    return nullptr;
}

void Audio_SfxSet(int h, float volume, float pan, float pitch) {
    if (!g_dev || !h) return;
    SDL_LockAudioDevice(g_dev);
    if (SfxVoice* v = findVoice(h)) { v->vol = volume; v->pan = pan; v->pitch = pitch; }
    SDL_UnlockAudioDevice(g_dev);
}

void Audio_SfxStop(int h) {
    if (!g_dev || !h) return;
    SDL_LockAudioDevice(g_dev);
    if (SfxVoice* v = findVoice(h)) v->active = false;
    SDL_UnlockAudioDevice(g_dev);
}

bool Audio_SfxPlaying(int h) {
    if (!g_dev || !h) return false;
    SDL_LockAudioDevice(g_dev);
    bool r = findVoice(h) != nullptr;
    SDL_UnlockAudioDevice(g_dev);
    return r;
}

void Audio_SetSfxVolume(float v) { g_sfxVolume = v; }

bool Audio_SfxPaused() {
    if (!g_dev) return false;
    SDL_LockAudioDevice(g_dev);
    const bool paused = g_sfxPaused;
    SDL_UnlockAudioDevice(g_dev);
    return paused;
}

int Audio_SfxActive() {
    if (!g_dev) return 0;
    SDL_LockAudioDevice(g_dev);
    int n = 0;
    for (const SfxVoice& v : g_sfx) n += v.active ? 1 : 0;
    SDL_UnlockAudioDevice(g_dev);
    return n;
}

void Audio_SetSfxPaused(bool paused) {
    if (!g_dev) return;
    SDL_LockAudioDevice(g_dev);
    g_sfxPaused = paused;
    SDL_UnlockAudioDevice(g_dev);
}

// ---- the pushed PCM stream (Audio_Pcm*) ---------------------------------------------------------------------
struct PcmStream {
    bool on = false;
    int rate = 0, channels = 0;
    std::vector<int16_t> samples;   // queued interleaved samples; `start` frames of them already played
    size_t start = 0;
    double pos = 0;                 // fractional frame within the queue (resampling)
    uint64_t played = 0;            // source frames consumed
};
static PcmStream g_pcm;

static void mixPcm(int16_t* out, int frames) {
    PcmStream& p = g_pcm;
    if (!p.on || p.channels <= 0) return;
    const double step = (double)p.rate / kOutRate;
    const size_t queued = p.samples.size() / p.channels;
    const float vol = g_volume.load();
    for (int i = 0; i < frames; ++i) {
        const size_t i0 = p.start + (size_t)p.pos;
        if (i0 + 1 >= queued) break;   // starved: silence until the decoder catches up
        const float t = (float)(p.pos - std::floor(p.pos));
        for (int c = 0; c < 2; ++c) {
            const int sc = p.channels == 1 ? 0 : c;
            const float a = p.samples[i0 * p.channels + sc], b = p.samples[(i0 + 1) * p.channels + sc];
            const float v = out[i * 2 + c] + (a + (b - a) * t) * vol;
            out[i * 2 + c] = (int16_t)std::max(-32768.f, std::min(32767.f, v));
        }
        const double before = std::floor(p.pos);
        p.pos += step;
        p.played += (uint64_t)(std::floor(p.pos) - before);
    }
    const size_t whole = (size_t)p.pos;   // drop what has been played
    p.start += whole;
    p.pos -= (double)whole;
    if (p.start > 1 << 16) {
        p.samples.erase(p.samples.begin(), p.samples.begin() + (ptrdiff_t)(p.start * p.channels));
        p.start = 0;
    }
}

void Audio_PcmBegin(int rate, int channels) {
    if (!g_dev) return;
    SDL_LockAudioDevice(g_dev);
    g_pcm = PcmStream{};
    g_pcm.on = rate > 0 && channels > 0;
    g_pcm.rate = rate; g_pcm.channels = channels;
    SDL_UnlockAudioDevice(g_dev);
}

void Audio_PcmPush(const int16_t* samples, int frames) {
    if (!g_dev || !samples || frames <= 0) return;
    SDL_LockAudioDevice(g_dev);
    if (g_pcm.on) g_pcm.samples.insert(g_pcm.samples.end(), samples, samples + (size_t)frames * g_pcm.channels);
    SDL_UnlockAudioDevice(g_dev);
}

int Audio_PcmQueued() {
    if (!g_dev) return 0;
    SDL_LockAudioDevice(g_dev);
    const int n = g_pcm.on ? (int)(g_pcm.samples.size() / g_pcm.channels - g_pcm.start) : 0;
    SDL_UnlockAudioDevice(g_dev);
    return n;
}

double Audio_PcmPosition() {
    if (!g_dev) return 0;
    SDL_LockAudioDevice(g_dev);
    const double s = g_pcm.on && g_pcm.rate ? (double)g_pcm.played / g_pcm.rate : 0;
    SDL_UnlockAudioDevice(g_dev);
    return s;
}

void Audio_PcmEnd() {
    if (!g_dev) return;
    SDL_LockAudioDevice(g_dev);
    g_pcm = PcmStream{};
    SDL_UnlockAudioDevice(g_dev);
}

static void SDLCALL mix(void*, Uint8* out8, int len) {
    int16_t* out = (int16_t*)out8;
    int frames = len / 4;
    memset(out8, 0, (size_t)len);
    mixPcm(out, frames);
    struct SfxAfter { int16_t* o; int f; ~SfxAfter() { mixSfx(o, f); } } sfxAfter{out, frames};
    if (!g_music || !g_music->open || g_music->paused) {
        g_level = 0.f;
        for (auto& b : g_bandOut) b = 0.f;
        return;
    }
    if (g_bands.decay == 0.f) g_bands.init(kOutRate);
    Stream& s = *g_music;
    const double step = (double)s.rate / kOutRate;
    const float vol = g_volume.load();
    float peak = 0;
    for (int i = 0; i < frames; ++i) {
        size_t i0 = (size_t)s.pos;
        while (i0 + 1 >= s.bufFrames) {
            if (!refill(s)) {           // end of track
                if (i0 >= s.bufFrames) { s.open = false; g_level = peak; return; }
                break;
            }
            i0 = (size_t)s.pos;
        }
        size_t i1 = std::min(i0 + 1, s.bufFrames - 1);
        float t = (float)(s.pos - (double)i0);
        float mono = 0.f;
        for (int c = 0; c < 2; ++c) {
            int sc = s.channels == 1 ? 0 : c;
            float a = s.buf[i0 * s.channels + sc], b = s.buf[i1 * s.channels + sc];
            mono += (a + (b - a) * t) * (0.5f / 32768.f);
            float v = (a + (b - a) * t) * vol;
            v = std::max(-32768.f, std::min(32767.f, v));
            out[i * 2 + c] = (int16_t)v;
            peak = std::max(peak, std::fabs(v) / 32768.f);
        }
        g_bands.add(mono);
        s.pos += step;
        s.bufStart = (size_t)s.pos > 0 ? (size_t)s.pos - 1 : 0;   // frames before this can be dropped
        s.framesPlayed++;
    }
    g_level = peak;
    for (int b = 0; b < 8; ++b) g_bandOut[b] = g_bands.energy[b];
}

bool Audio_Init() {
    if (g_dev) return true;
    if (!(SDL_WasInit(SDL_INIT_AUDIO) & SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;
    SDL_AudioSpec want{}, have{};
    want.freq = kOutRate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 2048;
    want.callback = mix;
    g_dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);   // no allowed changes: SDL converts for us
    if (!g_dev) { fprintf(stderr, "audio: %s\n", SDL_GetError()); return false; }
    SDL_PauseAudioDevice(g_dev, 0);
    return true;
}

static void freeStream(Stream* s) {
    if (!s) return;
    mp3dec_ex_close(&s->dec);
    delete s;
}
static Stream* detachMusic() {   // caller frees outside the lock
    SDL_LockAudioDevice(g_dev);
    Stream* old = g_music;
    g_music = nullptr;
    SDL_UnlockAudioDevice(g_dev);
    return old;
}

void Audio_Shutdown() {
    if (!g_dev) return;
    freeStream(detachMusic());
    SDL_CloseAudioDevice(g_dev);
    g_dev = 0;
    g_sfxPaused = false;
    for (SfxVoice& v : g_sfx) v = SfxVoice{};
}

bool Audio_PlayMusic(const std::string& path, bool loop, double startSeconds) {
    if (!g_dev) return false;
    Stream* s = new Stream();
    // Opened (memory-mapped + frame-indexed) outside the audio lock so playback doesn't glitch.
    // MP3D_SEEK_TO_SAMPLE lets looping seek back to sample 0 exactly.
    if (!s->source.open(path) || mp3dec_ex_open_cb(&s->dec, &s->source.io, MP3D_SEEK_TO_SAMPLE) != 0 || s->dec.info.channels <= 0 ||
        s->dec.info.hz <= 0) {
        freeStream(s);
        return false;
    }
    s->open = true;
    s->loop = loop;
    s->rate = s->dec.info.hz;
    s->channels = s->dec.info.channels;
    s->duration = (double)s->dec.samples / s->channels / s->rate;
    if (std::isfinite(startSeconds) && s->duration > 0) {
        s->startSeconds = std::fmod(std::max(0.0, startSeconds), s->duration);
        uint64_t sample = (uint64_t)(s->startSeconds * s->rate) * s->channels;
        if (mp3dec_ex_seek(&s->dec, sample) != 0) { freeStream(s); return false; }
    }
    SDL_LockAudioDevice(g_dev);
    Stream* old = g_music;
    g_music = s;
    SDL_UnlockAudioDevice(g_dev);
    freeStream(old);
    return true;
}

void Audio_StopMusic() {
    if (!g_dev) return;
    freeStream(detachMusic());
}

void Audio_SetMusicPaused(bool p) {
    if (!g_dev) return;
    SDL_LockAudioDevice(g_dev);
    if (g_music) g_music->paused = p;
    SDL_UnlockAudioDevice(g_dev);
}

bool Audio_MusicPlaying() {
    if (!g_dev) return false;
    SDL_LockAudioDevice(g_dev);
    bool r = g_music && g_music->open && !g_music->paused;
    SDL_UnlockAudioDevice(g_dev);
    return r;
}

void Audio_SetMusicVolume(float v) { g_volume = std::max(0.f, std::min(1.f, v)); }
float Audio_MusicLevel() { return g_level.load(); }
void Audio_MusicBands(float out[8]) { for (int b = 0; b < 8; ++b) out[b] = g_bandOut[b].load(); }

double Audio_MusicPosition() {
    if (!g_dev) return 0;
    SDL_LockAudioDevice(g_dev);
    double r = g_music ? g_music->startSeconds + (double)g_music->framesPlayed / kOutRate : 0;
    if (g_music && g_music->loop && g_music->duration > 0) r = std::fmod(r, g_music->duration);
    SDL_UnlockAudioDevice(g_dev);
    return r;
}

bool Audio_Probe(const std::string& path, AudioTrackInfo* out) {
    if (!out) return false;
    *out = AudioTrackInfo{};
    DataFile file;
    if (file.open(path) && file.size() >= 4) {
        const uint64_t fileSize = file.size();
        uint64_t audioStart = 0;
        uint8_t id3[10]{};
        if (file.read(id3, 10) == 10 && id3[0] == 'I' && id3[1] == 'D' && id3[2] == '3' &&
            (id3[6] | id3[7] | id3[8] | id3[9]) < 0x80) {
            const uint64_t tagSize = ((uint64_t)id3[6] << 21) | ((uint64_t)id3[7] << 14) |
                                     ((uint64_t)id3[8] << 7) | (uint64_t)id3[9];
            audioStart = 10 + tagSize + ((id3[5] & 0x10) ? 10 : 0);
            if (audioStart >= fileSize) audioStart = 0;
        }
        if (file.seek(audioStart)) {
            const size_t cap = (size_t)std::min<uint64_t>(65536, fileSize - audioStart);
            std::vector<uint8_t> buf(cap);
            const size_t got = file.read(buf.data(), cap);
            int freeFormatBytes = 0, frameBytes = 0;
            const int off = mp3d_find_frame(buf.data(), (int)got, &freeFormatBytes, &frameBytes);
            if (off < (int)got && frameBytes >= 4 && off + frameBytes <= (int)got) {
                mp3dec_t dec;
                mp3dec_init(&dec);
                mp3dec_frame_info_t info{};
                mp3dec_decode_frame(&dec, buf.data() + off, (int)got - off, nullptr, &info);
                if (info.hz > 0 && info.channels > 0) {
                    out->sampleRate = info.hz;
                    out->channels = info.channels;
                    const uint8_t* hdr = buf.data() + off;
                    const bool mpeg1 = HDR_TEST_MPEG1(hdr) != 0;
                    const int samplesPerFrame = HDR_IS_LAYER_1(hdr) ? 384 : (HDR_IS_FRAME_576(hdr) ? 576 : 1152);
                    const auto be32 = [](const uint8_t* p) -> uint32_t {
                        return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
                    };
                    uint64_t totalSamples = 0;
                    const size_t xingOff = (size_t)off + 4 + (size_t)(mpeg1 ? (info.channels == 1 ? 17 : 32)
                                                                            : (info.channels == 1 ? 9 : 17));
                    if (xingOff + 12 <= got &&
                        (!std::memcmp(buf.data() + xingOff, "Xing", 4) || !std::memcmp(buf.data() + xingOff, "Info", 4))) {
                        const uint32_t flags = be32(buf.data() + xingOff + 4);
                        if (flags & 1u) totalSamples = (uint64_t)be32(buf.data() + xingOff + 8) * (uint64_t)samplesPerFrame;
                    } else {
                        const size_t vbriOff = (size_t)off + 4 + 32;
                        if (vbriOff + 18 <= got && !std::memcmp(buf.data() + vbriOff, "VBRI", 4))
                            totalSamples = (uint64_t)be32(buf.data() + vbriOff + 14) * (uint64_t)samplesPerFrame;
                    }
                    if (totalSamples > 0) {
                        out->seconds = (double)totalSamples / out->sampleRate;
                        return true;
                    }
                    uint64_t id3v1 = 0;
                    if (fileSize >= 128 && file.seek(fileSize - 128)) {
                        uint8_t tag[3]{};
                        if (file.read(tag, 3) == 3 && tag[0] == 'T' && tag[1] == 'A' && tag[2] == 'G') id3v1 = 128;
                    }
                    if (info.bitrate_kbps > 0 && fileSize > audioStart + (uint64_t)off + id3v1) {
                        const uint64_t audioBytes = fileSize - (audioStart + (uint64_t)off) - id3v1;
                        out->seconds = (double)audioBytes * 8.0 / (info.bitrate_kbps * 1000.0);
                        return true;
                    }
                }
            }
        }
    }
    file.close();
    Mp3Source source;
    mp3dec_ex_t d;
    if (!source.open(path) || mp3dec_ex_open_cb(&d, &source.io, MP3D_SEEK_TO_SAMPLE) != 0) return false;
    out->sampleRate = d.info.hz;
    out->channels = d.info.channels;
    out->seconds = (d.info.hz && d.info.channels) ? (double)d.samples / d.info.channels / d.info.hz : 0;
    mp3dec_ex_close(&d);
    return out->sampleRate > 0;
}
