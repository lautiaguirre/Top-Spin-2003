// Xbox DirectSound (DSOUND library, XDK 5558) on XAudio2.
// XACT (native, in the XBE) drives DirectSound voices through the IDirectSound* C API, which is hooked here:
//  - buffers: wave data in guest memory (SetBufferData + SetFormat + SetPlayRegion), Play/Stop/StopEx, status;
//  - streams: XMediaObjects fed with packets (Process), completed as XAudio2 finishes playing them;
//  - per voice: volume (1/100 dB), pitch (4096 per octave, absolute: 48 kHz * 2^(p/4096)), mixbins -> stereo.
// Xbox ADPCM (tag 0x69) and 8/16-bit PCM are decoded to 16-bit PCM. 3D/HRTF, envelopes, LFOs, filters and the
// I3DL2 reverb are not emulated yet (3D voices play with their mixbin volumes).
// Packet completion (it may run title callbacks) always happens on guest threads (AudioPump: DirectSoundDoWork,
// Swap, Process, GetStatus), never on the XAudio2 thread.
// TOPSPIN_NOSOUND=1: silent mode (packets complete at the real playback rate, buffers report "stopped").
// TOPSPIN_VOLUME=0..100: master volume in percent (the test bench uses 0).
#include "core.h"
#include <xaudio2.h>
#include <xaudio2fx.h>
#include <math.h>
#include <vector>
#include <deque>
#include <memory>
#include <unordered_map>

void HookImplement(const char* name, void* fn);

// ------------------------------------------------------------------ formats
#pragma pack(push, 1)
struct XWaveFormat { WORD tag, channels; DWORD rate, avgBytes; WORD blockAlign, bits, cbSize, samplesPerBlock; };
#pragma pack(pop)
struct XMediaPacket { void* buffer; DWORD maxSize; DWORD* completedSize; DWORD* status; HANDLE event; void* timestamp; void* context; };
struct MixPair { DWORD bin; LONG volume; };
struct MixBins { DWORD count; const MixPair* pairs; };

static const int kImaIndex[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };
static const int kImaStep[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
    1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
    7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };

struct Fmt {
    WORD tag = 1, channels = 2, bits = 16; DWORD rate = 48000;
    bool adpcm() const { return tag == 0x69; }
    DWORD blockBytes() const { return adpcm() ? 36u * channels : (DWORD)channels * (bits / 8); }   // bytes per block / frame
    DWORD blockSamples() const { return adpcm() ? 64u : 1u; }
    DWORD BytesToSamples(DWORD b) const { DWORD bb = blockBytes(); return bb ? b / bb * blockSamples() : 0; }
    DWORD SamplesToBytes(DWORD s) const { return s / blockSamples() * blockBytes(); }
    DWORD bytesPerSec() const { return adpcm() ? rate * 36u * channels / 64u : rate * channels * (bits / 8); }
};
static bool ReadFormat(const void* p, Fmt& f)
{
    if (!p || !MemReadable(p, 16)) return false;
    const XWaveFormat* w = (const XWaveFormat*)p;
    if (!w->channels || w->channels > 6 || !w->rate) return false;
    f.tag = w->tag; f.channels = w->channels; f.rate = w->rate; f.bits = w->bits ? w->bits : 16;
    if (f.tag == 0xFFFE) f.tag = 1;   // WAVEFORMATEXTENSIBLE: treat as PCM
    return true;
}

// Decodes `bytes` of `src` to interleaved 16-bit PCM (appended to out).
static void Decode(const Fmt& f, const uint8_t* src, DWORD bytes, std::vector<int16_t>& out)
{
    if (!src || !bytes || !MemReadable(src, bytes)) return;
    const DWORD ch = f.channels;
    if (f.adpcm()) {
        const DWORD block = 36 * ch, blocks = bytes / block;
        size_t base = out.size();
        out.resize(base + (size_t)blocks * 64 * ch);
        int16_t* o = out.data() + base;
        for (DWORD b = 0; b < blocks; b++, src += block, o += 64 * ch) {
            for (DWORD c = 0; c < ch; c++) {
                const uint8_t* h = src + 4 * c;
                int pred = (int16_t)(h[0] | (h[1] << 8)), idx = h[2] > 88 ? 88 : h[2];
                // after the headers: 4-byte words of 8 nibbles, interleaved per channel
                for (int w = 0; w < 8; w++) {
                    const uint8_t* d = src + 4 * ch + (w * ch + c) * 4;
                    for (int n = 0; n < 8; n++) {
                        int nib = (d[n >> 1] >> ((n & 1) * 4)) & 15;
                        int step = kImaStep[idx], diff = step >> 3;
                        if (nib & 1) diff += step >> 2; if (nib & 2) diff += step >> 1; if (nib & 4) diff += step;
                        pred += (nib & 8) ? -diff : diff;
                        pred = pred < -32768 ? -32768 : pred > 32767 ? 32767 : pred;
                        idx += kImaIndex[nib]; idx = idx < 0 ? 0 : idx > 88 ? 88 : idx;
                        o[(w * 8 + n) * ch + c] = (int16_t)pred;
                    }
                }
            }
        }
    } else if (f.bits == 8) {
        size_t base = out.size(); out.resize(base + bytes);
        for (DWORD i = 0; i < bytes; i++) out[base + i] = (int16_t)((src[i] - 128) << 8);
    } else {
        size_t n = bytes / 2, base = out.size(); out.resize(base + n);
        memcpy(out.data() + base, src, n * 2);
    }
}

// ------------------------------------------------------------------ voices
struct Chunk;
struct Voice {
    void* vtbl;                       // must stay first: XACT calls streams through it (XMediaObject)
    bool stream = false;
    bool external = false;            // fed by the port itself (XMV video audio), not by packets
    LONG refs = 1;
    Fmt fmt;
    IXAudio2SourceVoice* sv = nullptr; WORD svChannels = 0; DWORD svRate = 0;
    LONG volume = 0, pitch = 0; bool pitchSet = false;
    std::vector<MixPair> mix;         // last SetMixBins / SetMixBinVolumes
    // buffer
    const uint8_t* data = nullptr; DWORD bytes = 0;
    DWORD regionStart = 0, regionLen = 0, loopStart = 0, loopLen = 0, startPos = 0;
    bool playing = false, looping = false;
    UINT64 playedBase = 0; DWORD posBase = 0;   // for GetCurrentPosition
    // stream
    DWORD maxPackets = 4; void* callback = nullptr; void* context = nullptr;
    struct Pending { XMediaPacket pkt; UINT64 id; double due; };
    std::deque<Pending> pending;
    bool paused = false;
    double lastDue = 0;               // silent mode timing
    LONG statPackets = 0, totalPackets = 0;
    std::string hist;                 // TOPSPIN_AUDIOSTATS: event timeline
};
struct Chunk { Voice* v; UINT64 id; std::shared_ptr<std::vector<int16_t>> pcm; };

static IXAudio2* g_xa;
static IXAudio2MasteringVoice* g_master;
static IXAudio2SubmixVoice* g_mix;          // every voice -> g_mix (meter) -> master (volume)
static bool g_silent, g_meterOn;
static LONG g_statPlays, g_statPackets, g_statPlayCalls, g_statProcess;
static CRITICAL_SECTION g_lock;       // voices and their queues
static CRITICAL_SECTION g_doneLock;   // packets XAudio2 finished (filled on its thread)
static std::vector<std::pair<Voice*, UINT64>> g_done;
static std::vector<Voice*> g_voices;
static UINT64 g_nextId = 1;
static double Now() { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return (double)c.QuadPart / f.QuadPart; }

static bool g_trace = getenv("TOPSPIN_AUDIOSTATS") != nullptr;
static void Hist(Voice* v, const char* ev, long arg = -1)   // lock held
{
    if (!g_trace || v->hist.size() > 600) return;
    static double t0 = Now();
    char t[48]; sprintf(t, arg >= 0 ? " %s%ld@%d" : " %s@%d", ev, arg, (int)((Now() - t0) * 1000));
    if (arg < 0) sprintf(t, " %s@%d", ev, (int)((Now() - t0) * 1000));
    v->hist += t;
}
struct Callback : IXAudio2VoiceCallback {
    void STDMETHODCALLTYPE OnBufferEnd(void* ctx) override {
        Chunk* c = (Chunk*)ctx;
        if (!c) return;
        if (c->id) { EnterCriticalSection(&g_doneLock); g_done.push_back({ c->v, c->id }); LeaveCriticalSection(&g_doneLock); }
        delete c;
    }
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() override {}
    void STDMETHODCALLTYPE OnStreamEnd() override {}
    void STDMETHODCALLTYPE OnBufferStart(void*) override {}
    void STDMETHODCALLTYPE OnLoopEnd(void*) override {}
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT e) override { Log("audio: voice error %08lx", e); }
};
static Callback g_cb;

static void AudioInit()
{
    static bool done = false;
    if (done) return;
    done = true;
    InitializeCriticalSection(&g_lock);
    InitializeCriticalSection(&g_doneLock);
    if (getenv("TOPSPIN_NOSOUND")) { g_silent = true; Log("audio: silent mode (TOPSPIN_NOSOUND)"); return; }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HRESULT hr = XAudio2Create(&g_xa, 0, XAUDIO2_DEFAULT_PROCESSOR);
    if (SUCCEEDED(hr)) hr = g_xa->CreateMasteringVoice(&g_master, 2, 48000);
    if (FAILED(hr)) {
        Log("audio: XAudio2 not available (%08lx): silent mode", hr);
        if (g_xa) g_xa->Release();
        g_xa = nullptr; g_silent = true;
        return;
    }
    float vol = 1.0f;
    if (const char* v = getenv("TOPSPIN_VOLUME")) vol = atoi(v) / 100.0f;
    g_master->SetVolume(vol);
    if (FAILED(g_xa->CreateSubmixVoice(&g_mix, 2, 48000))) g_mix = nullptr;
    if (g_mix && getenv("TOPSPIN_AUDIOSTATS")) {   // diagnostics: output peak/RMS before the master volume
        IUnknown* meter = nullptr;
        if (SUCCEEDED(XAudio2CreateVolumeMeter(&meter))) {
            XAUDIO2_EFFECT_DESCRIPTOR ed = { meter, TRUE, 2 };
            XAUDIO2_EFFECT_CHAIN chain = { 1, &ed };
            if (SUCCEEDED(g_mix->SetEffectChain(&chain))) g_meterOn = true;
            meter->Release();
        }
    }
    Log("audio: XAudio2 ready (stereo 48 kHz, master volume %.2f)", vol);
}

static float DbToGain(LONG v) { return v <= -10000 ? 0.0f : v >= 0 ? 1.0f : powf(10.0f, v / 2000.0f); }

// Mixbins (Xbox 5558): 0 FL, 1 FR, 2 C, 3 LFE, 4 BL, 5 BR, 6-9 XTLK FL/FR/BL/BR (3D), others = effects sends.
static void BinWeights(DWORD bin, float& l, float& r)
{
    switch (bin) {
    case 0: case 6: l = 1; r = 0; return;
    case 1: case 7: l = 0; r = 1; return;
    case 2: l = r = 0.7071f; return;
    case 4: case 8: l = 0.7071f; r = 0; return;
    case 5: case 9: l = 0; r = 0.7071f; return;
    default: l = r = 0; return;
    }
}
static void ApplyMix(Voice* v)   // lock held
{
    if (!v->sv) return;
    WORD ch = v->svChannels;
    float m[12] = {};              // [out][in]: out 0 = L, 1 = R
    if (v->mix.empty()) {
        if (ch == 1) { m[0] = 1; m[1] = 1; }
        else { for (WORD c = 0; c < ch; c++) { if (c % 2 == 0) m[c] = 1; else m[ch + c] = 1; } }
    } else {
        float acc[2][6] = {};
        for (size_t i = 0; i < v->mix.size(); i++) {
            float l, r; BinWeights(v->mix[i].bin, l, r);
            float g = DbToGain(v->mix[i].volume);
            WORD c = ch == 1 ? 0 : (WORD)(i < ch ? i : ch - 1);
            acc[0][c] += l * l * g * g; acc[1][c] += r * r * g * g;
        }
        bool speakers = false;
        for (WORD c = 0; c < ch; c++) {
            m[c] = acc[0][c] > 1 ? 1 : sqrtf(acc[0][c]);
            m[ch + c] = acc[1][c] > 1 ? 1 : sqrtf(acc[1][c]);
            for (auto& p : v->mix) { float l, r; BinWeights(p.bin, l, r); if (l + r > 0) speakers = true; }
        }
        // 3D voices: only the reverb send / LFE are mixbins, the audible part comes from the 3D/HRTF engine
        // (not emulated): play them centred.
        if (!speakers) {
            if (ch == 1) { m[0] = m[1] = 0.7071f; }
            else for (WORD c = 0; c < ch; c++) { m[c] = c % 2 == 0 ? 1.0f : 0.0f; m[ch + c] = c % 2 == 1 ? 1.0f : 0.0f; }
        }
    }
    v->sv->SetOutputMatrix(nullptr, ch, 2, m);
}
static void ApplyVolume(Voice* v) { if (v->sv) v->sv->SetVolume(DbToGain(v->volume)); }
static void ApplyPitch(Voice* v)
{
    if (!v->sv || !v->svRate) return;
    float ratio = v->pitchSet ? 48000.0f * powf(2.0f, v->pitch / 4096.0f) / v->svRate : 1.0f;
    ratio = ratio < XAUDIO2_MIN_FREQ_RATIO ? XAUDIO2_MIN_FREQ_RATIO : ratio > 16.0f ? 16.0f : ratio;
    static int logged; if (getenv("TOPSPIN_AUDIOSTATS") && logged < 40) { logged++; Log("audio: %s %p fmt %04x %uch %luHz pitch %ld -> ratio %.3f", v->stream ? "stream" : "buffer", v, v->fmt.tag, v->fmt.channels, v->fmt.rate, v->pitch, ratio); }
    v->sv->SetFrequencyRatio(ratio);
}

// Makes sure the XAudio2 voice matches the current format (lock held). Returns false in silent mode / failure.
static bool EnsureVoice(Voice* v)
{
    if (g_silent || !g_xa) return false;
    WORD ch = v->fmt.channels; DWORD rate = v->fmt.rate;
    if (v->sv && v->svChannels == ch) {
        if (v->svRate != rate) {
            v->sv->Stop(); v->sv->FlushSourceBuffers();
            XAUDIO2_VOICE_STATE st; v->sv->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
            if (st.BuffersQueued == 0 && SUCCEEDED(v->sv->SetSourceSampleRate(rate))) { v->svRate = rate; ApplyPitch(v); }
            else { v->sv->DestroyVoice(); v->sv = nullptr; }
        }
        if (v->sv) return true;
    }
    if (v->sv) { v->sv->DestroyVoice(); v->sv = nullptr; }
    WAVEFORMATEX wf = {};
    wf.wFormatTag = WAVE_FORMAT_PCM; wf.nChannels = ch; wf.nSamplesPerSec = rate; wf.wBitsPerSample = 16;
    wf.nBlockAlign = (WORD)(ch * 2); wf.nAvgBytesPerSec = rate * wf.nBlockAlign;
    XAUDIO2_SEND_DESCRIPTOR sd = { 0, g_mix };
    XAUDIO2_VOICE_SENDS sends = { 1, &sd };
    HRESULT hr = g_xa->CreateSourceVoice(&v->sv, &wf, 0, 16.0f, &g_cb, g_mix ? &sends : nullptr);
    if (FAILED(hr)) { static int n; if (n++ < 10) Log("audio: CreateSourceVoice(%u ch, %lu Hz) failed %08lx", ch, rate, hr); v->sv = nullptr; return false; }
    v->svChannels = ch; v->svRate = rate;
    ApplyVolume(v); ApplyPitch(v); ApplyMix(v);
    return true;
}

static Voice* NewVoice(bool stream);
static void* g_xmoVtbl[7];

// ------------------------------------------------------------------ packet completion (guest threads)
static void FinishPacket(Voice* v, XMediaPacket& p, DWORD status)
{
    if (p.completedSize) *p.completedSize = status == 0 ? p.maxSize : 0;
    if (p.status) *p.status = status;
    if (p.event) SetEvent(p.event);
    if (v->callback) ((void(__stdcall*)(void*, void*, DWORD))v->callback)(v->context, p.context, status);
}
void AudioPump()
{
    AudioInit();
    std::vector<std::pair<Voice*, XMediaPacket>> finish;
    std::vector<std::pair<Voice*, UINT64>> done;
    EnterCriticalSection(&g_doneLock); done.swap(g_done); LeaveCriticalSection(&g_doneLock);
    EnterCriticalSection(&g_lock);
    for (auto& d : done) {
        Voice* v = d.first;
        // packets finish in submission order: everything up to this id is done
        while (!v->pending.empty() && v->pending.front().id <= d.second) { finish.push_back({ v, v->pending.front().pkt }); v->pending.pop_front(); Hist(v, "done"); }
    }
    if (g_silent) {
        double now = Now();
        for (Voice* v : g_voices)
            while (!v->paused && !v->pending.empty() && v->pending.front().due <= now) { finish.push_back({ v, v->pending.front().pkt }); v->pending.pop_front(); }
    }
    LeaveCriticalSection(&g_lock);
    for (auto& f : finish) FinishPacket(f.first, f.second, 0);   // outside the locks: callbacks may submit again
    if (g_meterOn) {
        static double next; static float peak[2], rms[2]; static int n;
        float pk[2], rm[2]; XAUDIO2FX_VOLUMEMETER_LEVELS lv = { pk, rm, 2 };
        if (SUCCEEDED(g_mix->GetEffectParameters(0, &lv, sizeof lv))) {
            for (int c = 0; c < 2; c++) { if (pk[c] > peak[c]) peak[c] = pk[c]; rms[c] += rm[c]; } n++;
        }
        double now = Now();
        if (now >= next) {
            if (next) {
                XAUDIO2_PERFORMANCE_DATA pd; g_xa->GetPerformanceData(&pd);
                Log("audiostats: peak %.3f/%.3f rms %.4f/%.4f | voices %u active, glitches %u | %ld/%ld plays, %ld/%ld packets in 2 s",
                    peak[0], peak[1], n ? rms[0] / n : 0, n ? rms[1] / n : 0, pd.ActiveSourceVoiceCount, pd.GlitchesSinceEngineStarted,
                    InterlockedExchange(&g_statPlays, 0), InterlockedExchange(&g_statPlayCalls, 0), InterlockedExchange(&g_statPackets, 0), InterlockedExchange(&g_statProcess, 0));
            }
            if (next) {
                std::string per; char t[48];
                EnterCriticalSection(&g_lock);
                for (Voice* v : g_voices) { LONG k = InterlockedExchange(&v->statPackets, 0); if (k) { sprintf(t, " %p:%ld%s", v, k, v->paused ? "p" : ""); per += t; } }
                LeaveCriticalSection(&g_lock);
                if (!per.empty()) Log("audiostats:   packets per stream:%s", per.c_str());
            }
            next = now + 2; peak[0] = peak[1] = rms[0] = rms[1] = 0; n = 0;
        }
    }
}

// ------------------------------------------------------------------ streams (XMediaObject)
static ULONG __stdcall VoiceAddRef(Voice* v) { return v ? (ULONG)InterlockedIncrement(&v->refs) : 1; }
static ULONG __stdcall VoiceRelease(Voice* v)
{
    if (!v) return 0;
    LONG r = InterlockedDecrement(&v->refs);
    if (r == 0) {   // the object itself is kept (small); its XAudio2 voice is released
        EnterCriticalSection(&g_lock);
        IXAudio2SourceVoice* sv = v->sv; v->sv = nullptr; v->playing = false;
        std::deque<Voice::Pending> q; q.swap(v->pending);
        LeaveCriticalSection(&g_lock);
        if (sv) { sv->Stop(); sv->FlushSourceBuffers(); sv->DestroyVoice(); }
        for (auto& p : q) FinishPacket(v, p.pkt, 0x80004004);
    }
    return r < 0 ? 0 : (ULONG)r;
}
static LONG __stdcall StreamGetInfo(Voice*, DWORD* info) { if (info) memset(info, 0, 16); return 0; }
static LONG __stdcall StreamGetStatus(Voice* v, DWORD* status)
{
    AudioPump();
    { EnterCriticalSection(&g_lock); if (g_trace && (v->hist.empty() || v->hist.back() != '?')) { v->hist += " ?"; } LeaveCriticalSection(&g_lock); }
    if (status) { EnterCriticalSection(&g_lock); *status = v->pending.size() < v->maxPackets ? 1 : 0; LeaveCriticalSection(&g_lock); }   // XMO_STATUSF_ACCEPT_INPUT_DATA
    return 0;
}
static LONG __stdcall StreamProcess(Voice* v, XMediaPacket* in, XMediaPacket* out)
{
    AudioInit();
    InterlockedIncrement(&g_statProcess);
    InterlockedIncrement(&v->statPackets);
    if (in) {
        if (in->status) *in->status = 0x8000000A;   // XMEDIAPACKET_STATUS_PENDING
        if (in->completedSize) *in->completedSize = 0;
        EnterCriticalSection(&g_lock);
        UINT64 id = g_nextId++;
        double now = Now(), dur = (double)in->maxSize / (v->fmt.bytesPerSec() ? v->fmt.bytesPerSec() : 192000);
        double start = v->lastDue > now ? v->lastDue : now;
        v->lastDue = start + dur;
        v->pending.push_back({ *in, id, v->lastDue });
        Hist(v, "pk", in->maxSize);
        bool queued = false;
        if (EnsureVoice(v)) {
            Chunk* c = new Chunk{ v, id, std::make_shared<std::vector<int16_t>>() };
            Decode(v->fmt, (const uint8_t*)in->buffer, in->maxSize, *c->pcm);
            { static int logged; if (getenv("TOPSPIN_AUDIOSTATS") && logged < 150 && v->totalPackets++ < 3) { logged++; Log("audio: stream %p packet %p size %lu fmt %04x/%u -> %u samples%s", v, in->buffer, in->maxSize, v->fmt.tag, v->fmt.channels, (unsigned)c->pcm->size(), v->paused ? " (paused)" : ""); } }
            if (!c->pcm->empty()) {
                XAUDIO2_BUFFER b = {};
                b.AudioBytes = (UINT32)(c->pcm->size() * 2); b.pAudioData = (const BYTE*)c->pcm->data(); b.pContext = c;
                queued = SUCCEEDED(v->sv->SubmitSourceBuffer(&b));
                if (queued && !v->paused) v->sv->Start();
                if (queued) InterlockedIncrement(&g_statPackets);
            }
            if (!queued) delete c;
        }
        if (!queued && !g_silent) {   // nothing to play (empty/unsupported data): complete it right away
            EnterCriticalSection(&g_doneLock); g_done.push_back({ v, id }); LeaveCriticalSection(&g_doneLock);
        }
        LeaveCriticalSection(&g_lock);
    }
    if (out) FinishPacket(v, *out, 0);
    AudioPump();
    return 0;
}
static LONG __stdcall StreamDiscontinuity(Voice* v) { EnterCriticalSection(&g_lock); Hist(v, "D"); LeaveCriticalSection(&g_lock); return 0; }
static LONG __stdcall StreamFlush(Voice* v)
{
    AudioInit();
    { static int logged; if (getenv("TOPSPIN_AUDIOSTATS") && logged < 40) { logged++; Log("audio: stream %p Flush pending %u", v, (unsigned)v->pending.size()); } }
    EnterCriticalSection(&g_lock);
    std::deque<Voice::Pending> q; q.swap(v->pending); v->lastDue = 0;
    Hist(v, "F", (long)q.size());
    if (g_trace && v->hist.size()) { Log("audio: timeline %p%s", v, v->hist.c_str()); v->hist.clear(); }
    if (v->sv) { v->sv->Stop(); v->sv->FlushSourceBuffers(); }   // their OnBufferEnd ids no longer match anything
    LeaveCriticalSection(&g_lock);
    for (auto& p : q) FinishPacket(v, p.pkt, 0x80004004);   // XMEDIAPACKET_STATUS_FLUSHED
    return 0;
}
static LONG __stdcall StreamFlushEx(Voice* v, DWORD, DWORD, DWORD) { return StreamFlush(v); }
static LONG __stdcall StreamPause(Voice* v, DWORD mode)
{
    // DSSTREAMPAUSE_RESUME 0, _PAUSE 1, _ASYNC 2 (flag), _PAUSENOACTIVATE 3
    EnterCriticalSection(&g_lock);
    static int logged; if (getenv("TOPSPIN_AUDIOSTATS") && logged < 80) { logged++; Log("audio: stream %p Pause(%lu) pending %u", v, mode, (unsigned)v->pending.size()); }
    Hist(v, "P", mode);
    v->paused = (mode & 1) != 0;
    if (v->sv) { if (v->paused) v->sv->Stop(); else v->sv->Start(); }
    LeaveCriticalSection(&g_lock);
    return 0;
}
static LONG __stdcall StreamSetFormat(Voice* v, const void* wfx)
{
    EnterCriticalSection(&g_lock);
    if (ReadFormat(wfx, v->fmt)) v->pitchSet = false;
    LeaveCriticalSection(&g_lock);
    return 0;
}

// ------------------------------------------------------------------ common voice settings
static LONG __stdcall VoiceSetVolume(Voice* v, LONG vol)
{
    EnterCriticalSection(&g_lock);
    static int logged; if (getenv("TOPSPIN_AUDIOSTATS") && logged < 60 && vol != v->volume) { logged++; Log("audio: %s %p volume %ld", v->stream ? "stream" : "buffer", v, vol); }
    v->volume = vol; ApplyVolume(v);
    LeaveCriticalSection(&g_lock);
    return 0;
}
static LONG __stdcall VoiceSetPitch(Voice* v, LONG p) { EnterCriticalSection(&g_lock); v->pitch = p; v->pitchSet = true; ApplyPitch(v); LeaveCriticalSection(&g_lock); return 0; }
static LONG __stdcall VoiceSetMixBins(Voice* v, const MixBins* mb)
{
    if (!mb || !MemReadable(mb, 8)) return 0;
    EnterCriticalSection(&g_lock);
    DWORD n = mb->count > 32 ? 32 : mb->count;
    if (mb->pairs && MemReadable(mb->pairs, n * sizeof(MixPair))) v->mix.assign(mb->pairs, mb->pairs + n);
    ApplyMix(v);
    static int logged; if (logged < 40 && (v->stream || logged < 6)) { logged++; std::string s; char t[32]; for (auto& p : v->mix) { sprintf(t, " %lu:%ld", p.bin, p.volume); s += t; } Log("audio: %s %p mixbins%s", v->stream ? "stream" : "buffer", v, s.c_str()); }
    LeaveCriticalSection(&g_lock);
    return 0;
}
static LONG __stdcall VoiceSetMixBinVolumes(Voice* v, const MixBins* mb)
{
    if (!mb || !MemReadable(mb, 8)) return 0;
    EnterCriticalSection(&g_lock);
    DWORD n = mb->count > 32 ? 32 : mb->count;
    if (mb->pairs && MemReadable(mb->pairs, n * sizeof(MixPair)))
        for (DWORD i = 0; i < n; i++) {
            bool found = false;
            for (auto& p : v->mix) if (p.bin == mb->pairs[i].bin) { p.volume = mb->pairs[i].volume; found = true; }
            if (!found) v->mix.push_back(mb->pairs[i]);
        }
    ApplyMix(v);
    LeaveCriticalSection(&g_lock);
    return 0;
}
static LONG __stdcall VoiceNop1(Voice*, DWORD) { return 0; }
static LONG __stdcall VoiceGetVoiceProperties(Voice*, DWORD* props) { if (props) memset(props, 0, 0x40); return 0; }

// ------------------------------------------------------------------ buffers
// Decoded wave data, shared by every buffer that plays the same region of guest memory.
struct PcmKey { const void* p; DWORD bytes; DWORD fmt; bool operator==(const PcmKey& o) const { return p == o.p && bytes == o.bytes && fmt == o.fmt; } };
struct PcmKeyHash { size_t operator()(const PcmKey& k) const { return (size_t)k.p ^ (k.bytes * 2654435761u) ^ (k.fmt << 7); } };
struct PcmEntry { std::shared_ptr<std::vector<int16_t>> pcm; uint32_t sig; };
static std::unordered_map<PcmKey, PcmEntry, PcmKeyHash> g_pcmCache;
static size_t g_pcmBytes;
static uint32_t Sig(const uint8_t* p, DWORD n)
{
    uint32_t h = 2166136261u;
    DWORD step = n > 64 ? n / 64 : 1;
    for (DWORD i = 0; i < n; i += step) h = (h ^ p[i]) * 16777619u;
    return h ^ p[n - 1];
}
static std::shared_ptr<std::vector<int16_t>> DecodedBuffer(Voice* v)   // lock held
{
    if (!v->data || !v->bytes || !MemReadable(v->data, v->bytes)) return nullptr;
    PcmKey k = { v->data, v->bytes, (DWORD)v->fmt.tag << 16 | v->fmt.channels << 8 | v->fmt.bits };
    uint32_t sig = Sig(v->data, v->bytes);
    auto it = g_pcmCache.find(k);
    if (it != g_pcmCache.end() && it->second.sig == sig) return it->second.pcm;
    if (g_pcmBytes > (96u << 20)) { g_pcmCache.clear(); g_pcmBytes = 0; }   // simple bound: start over
    auto pcm = std::make_shared<std::vector<int16_t>>();
    Decode(v->fmt, v->data, v->bytes, *pcm);
    g_pcmBytes += pcm->size() * 2;
    g_pcmCache[k] = { pcm, sig };
    return pcm;
}
static void StopVoice(Voice* v)   // lock held
{
    v->playing = false;
    if (v->sv) { v->sv->Stop(); v->sv->FlushSourceBuffers(); }
}
static LONG StartBuffer(Voice* v)   // lock held
{
    if (!EnsureVoice(v)) { v->playing = false; return 0; }
    StopVoice(v);
    auto pcm = DecodedBuffer(v);
    if (!pcm || pcm->empty()) { static int n; if (n++ < 10) Log("audio: buffer %p Play without data (data %p, %lu bytes)", v, v->data, v->bytes); return 0; }
    const Fmt& f = v->fmt;
    UINT32 total = (UINT32)(pcm->size() / f.channels);
    UINT32 rs = f.BytesToSamples(v->regionStart), rl = v->regionLen ? f.BytesToSamples(v->regionLen) : total - (rs < total ? rs : total);
    if (rs >= total) { static int n; if (n++ < 10) Log("audio: buffer %p play region %lu beyond data (%u samples)", v, v->regionStart, total); return 0; }
    if (rs + rl > total) rl = total - rs;
    UINT32 pos = rs + f.BytesToSamples(v->startPos);
    if (pos >= rs + rl) pos = rs;
    UINT32 ls = rs, ll = rl;
    if (v->loopLen) {
        ls = rs + f.BytesToSamples(v->loopStart); ll = f.BytesToSamples(v->loopLen);
        if (ls >= rs + rl) ls = rs;
        if (ls + ll > rs + rl || !ll) ll = rs + rl - ls;
    }
    XAUDIO2_BUFFER b = {};
    b.AudioBytes = (UINT32)(pcm->size() * 2); b.pAudioData = (const BYTE*)pcm->data();
    HRESULT hr = S_OK;
    if (v->looping && pos > ls) {   // start inside the loop region: play to its end once, then loop it
        b.PlayBegin = pos; b.PlayLength = ls + ll - pos;
        b.pContext = new Chunk{ v, 0, pcm };
        hr = v->sv->SubmitSourceBuffer(&b);
        pos = ls;
    }
    b.PlayBegin = pos; b.PlayLength = v->looping ? ls + ll - pos : rs + rl - pos;
    if (v->looping) { b.LoopBegin = ls; b.LoopLength = ll; b.LoopCount = XAUDIO2_LOOP_INFINITE; }
    b.Flags = v->looping ? 0 : XAUDIO2_END_OF_STREAM;
    b.pContext = new Chunk{ v, 0, pcm };
    if (SUCCEEDED(hr)) hr = v->sv->SubmitSourceBuffer(&b);
    if (FAILED(hr)) { static int n; if (n++ < 10) Log("audio: SubmitSourceBuffer failed %08lx (play %u+%u loop %u+%u)", hr, b.PlayBegin, b.PlayLength, b.LoopBegin, b.LoopLength); return 0; }
    XAUDIO2_VOICE_STATE st; v->sv->GetState(&st);
    v->playedBase = st.SamplesPlayed; v->posBase = f.SamplesToBytes(pos);
    v->sv->Start();
    v->playing = true;
    InterlockedIncrement(&g_statPlays);
    return 0;
}
static LONG __stdcall BufferSetFormat(Voice* v, const void* wfx)
{
    EnterCriticalSection(&g_lock);
    Fmt f;
    if (ReadFormat(wfx, f)) { if (v->playing) StopVoice(v); v->fmt = f; v->pitchSet = false; }
    LeaveCriticalSection(&g_lock);
    return 0;
}
static LONG __stdcall BufferSetBufferData(Voice* v, const void* data, DWORD bytes)
{
    EnterCriticalSection(&g_lock);
    if (v->playing) StopVoice(v);
    v->data = (const uint8_t*)data; v->bytes = bytes;
    v->regionStart = v->regionLen = v->loopStart = v->loopLen = v->startPos = 0;
    LeaveCriticalSection(&g_lock);
    return 0;
}
static LONG __stdcall BufferSetPlayRegion(Voice* v, DWORD start, DWORD len) { EnterCriticalSection(&g_lock); v->regionStart = start; v->regionLen = len; LeaveCriticalSection(&g_lock); return 0; }
static LONG __stdcall BufferSetLoopRegion(Voice* v, DWORD start, DWORD len) { EnterCriticalSection(&g_lock); v->loopStart = start; v->loopLen = len; LeaveCriticalSection(&g_lock); return 0; }
static LONG __stdcall BufferSetCurrentPosition(Voice* v, DWORD pos)
{
    EnterCriticalSection(&g_lock);
    v->startPos = pos;
    if (v->playing) StartBuffer(v);
    LeaveCriticalSection(&g_lock);
    return 0;
}
static LONG __stdcall BufferPlay(Voice* v, DWORD, DWORD, DWORD flags)
{
    AudioInit();
    EnterCriticalSection(&g_lock);
    v->looping = (flags & 1) != 0;   // DSBPLAY_LOOPING
    InterlockedIncrement(&g_statPlayCalls);
    StartBuffer(v);
    v->startPos = 0;
    LeaveCriticalSection(&g_lock);
    return 0;
}
static LONG __stdcall BufferStop(Voice* v) { EnterCriticalSection(&g_lock); StopVoice(v); LeaveCriticalSection(&g_lock); return 0; }
static LONG __stdcall BufferStopEx(Voice* v, DWORD, DWORD, DWORD flags)
{
    EnterCriticalSection(&g_lock);
    if ((flags & 2) && v->playing && v->sv && v->looping) { v->sv->ExitLoop(); v->looping = false; }   // DSBSTOPEX_RELEASEWAVEFORM
    else StopVoice(v);
    LeaveCriticalSection(&g_lock);
    return 0;
}
static bool StillPlaying(Voice* v)   // lock held
{
    if (!v->playing || !v->sv) return false;
    XAUDIO2_VOICE_STATE st; v->sv->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
    if (st.BuffersQueued == 0) v->playing = false;
    return v->playing;
}
static LONG __stdcall BufferGetStatus(Voice* v, DWORD* status)
{
    EnterCriticalSection(&g_lock);
    DWORD s = 0;
    if (StillPlaying(v)) s = 1 | (v->looping ? 4 : 0);   // DSBSTATUS_PLAYING | DSBSTATUS_LOOPING
    LeaveCriticalSection(&g_lock);
    if (status) *status = s;
    return 0;
}
static LONG __stdcall BufferGetCurrentPosition(Voice* v, DWORD* play, DWORD* write)
{
    EnterCriticalSection(&g_lock);
    DWORD p = 0;
    if (StillPlaying(v)) {
        XAUDIO2_VOICE_STATE st; v->sv->GetState(&st);
        UINT64 played = st.SamplesPlayed - v->playedBase;
        p = v->posBase + v->fmt.SamplesToBytes((DWORD)played);
        DWORD end = v->regionLen ? v->regionStart + v->regionLen : v->bytes;
        if (v->looping && end > v->regionStart && p >= end) p = v->regionStart + (p - v->regionStart) % (end - v->regionStart);
        if (p > v->bytes) p = v->bytes;
    }
    LeaveCriticalSection(&g_lock);
    if (play) *play = p;
    if (write) *write = p;
    return 0;
}

// ------------------------------------------------------------------ creation and the rest of the API
static Voice* NewVoice(bool stream)
{
    AudioInit();
    Voice* v = new Voice();
    v->vtbl = g_xmoVtbl;
    v->stream = stream;
    EnterCriticalSection(&g_lock); g_voices.push_back(v); LeaveCriticalSection(&g_lock);
    return v;
}
// DSBUFFERDESC: dwSize, dwFlags, dwBufferBytes, lpwfxFormat, lpMixBins, dwInputMixBin
static Voice* CreateBuffer(const DWORD* desc)
{
    Voice* v = NewVoice(false);
    if (desc && MemReadable(desc, 24)) {
        ReadFormat((const void*)(uintptr_t)desc[3], v->fmt);
        if (desc[4]) VoiceSetMixBins(v, (const MixBins*)(uintptr_t)desc[4]);
    }
    return v;
}
// DSSTREAMDESC: dwFlags, dwMaxAttachedPackets, lpwfxFormat, lpfnCallback, lpvContext, lpMixBins
static Voice* CreateStream(const DWORD* desc)
{
    Voice* v = NewVoice(true);
    if (desc && MemReadable(desc, 24)) {
        if (desc[1]) v->maxPackets = desc[1];
        ReadFormat((const void*)(uintptr_t)desc[2], v->fmt);
        v->callback = (void*)(uintptr_t)desc[3]; v->context = (void*)(uintptr_t)desc[4];
        if (desc[5]) VoiceSetMixBins(v, (const MixBins*)(uintptr_t)desc[5]);
    }
    return v;
}
static uint8_t g_dsound[0x400];
static LONG __stdcall DirectSoundCreate(void*, void** pp, void*) { AudioInit(); *pp = g_dsound; Log("DirectSoundCreate"); return 0; }
static LONG __stdcall IDirectSound_CreateSoundBuffer(void*, const DWORD* desc, void** pp, void*) { if (pp) *pp = CreateBuffer(desc); return 0; }
static LONG __stdcall IDirectSound_CreateSoundStream(void*, const DWORD* desc, void** pp, void*) { if (pp) *pp = CreateStream(desc); return 0; }
static LONG __stdcall DirectSoundCreateBuffer(const DWORD* desc, void** pp) { if (pp) *pp = CreateBuffer(desc); return 0; }
static LONG __stdcall DirectSoundCreateStream(const DWORD* desc, void** pp) { if (pp) *pp = CreateStream(desc); return 0; }
static void __stdcall DirectSoundDoWork() { AudioPump(); }
static LONG __stdcall XAudioCalculatePitch(DWORD hz) { return hz ? (LONG)lround(4096.0 * log2(hz / 48000.0)) : 0; }
static void __stdcall XAudioCreatePcmFormat(WORD ch, DWORD rate, WORD bits, XWaveFormat* f)
{
    f->tag = 1; f->channels = ch; f->rate = rate; f->bits = bits;
    f->blockAlign = (WORD)(ch * bits / 8); f->avgBytes = rate * f->blockAlign; f->cbSize = 0;
}
static void __stdcall XAudioCreateAdpcmFormat(WORD ch, DWORD rate, XWaveFormat* f)
{
    f->tag = 0x69; f->channels = ch; f->rate = rate; f->bits = 4;      // Xbox ADPCM: 36-byte blocks of 64 samples
    f->blockAlign = (WORD)(36 * ch); f->avgBytes = rate * f->blockAlign / 64; f->cbSize = 2; f->samplesPerBlock = 64;
}
static LONG __stdcall XAudioDownloadEffectsImage(const char* name, void*, DWORD, void** desc)
{
    static uint8_t fake[0x100];
    if (desc) *desc = fake;
    Log("XAudioDownloadEffectsImage(%s) (effects DSP not emulated)", name ? name : "");
    return 0;
}
static LONG __stdcall Nop1(void*) { return 0; }
static LONG __stdcall Nop2(void*, DWORD) { return 0; }
static LONG __stdcall Nop3(void*, DWORD, DWORD) { return 0; }
static LONG __stdcall Nop5(void*, DWORD, DWORD, DWORD, DWORD) { return 0; }


// ------------------------------------------------------------------ external PCM voices (XMV video soundtracks)
// The title gets them as its DirectSound stream (volume/mixbins/Release go through the usual hooks); the port feeds
// 16-bit PCM directly.
void* AudioExternalCreate(int channels, int rate, const void* mixbins)
{
    Voice* v = NewVoice(true);
    v->external = true;
    v->fmt.tag = 1; v->fmt.channels = (WORD)channels; v->fmt.rate = (DWORD)rate; v->fmt.bits = 16;
    if (mixbins) VoiceSetMixBins(v, (const MixBins*)mixbins);
    EnterCriticalSection(&g_lock); EnsureVoice(v); LeaveCriticalSection(&g_lock);
    return v;
}
DWORD AudioExternalQueuedMs(void* p)
{
    Voice* v = (Voice*)p;
    if (!v) return 0;
    EnterCriticalSection(&g_lock);
    DWORD ms = 0;
    if (v->sv) {
        XAUDIO2_VOICE_STATE st; v->sv->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        ms = st.BuffersQueued * 50;   // AudioExternalSubmit queues ~50 ms chunks
    }
    LeaveCriticalSection(&g_lock);
    return ms;
}
void AudioExternalSubmit(void* p, const int16_t* pcm, size_t samples)
{
    Voice* v = (Voice*)p;
    if (!v || !samples || g_silent) return;
    EnterCriticalSection(&g_lock);
    if (v->sv) {
        Chunk* c = new Chunk{ v, 0, std::make_shared<std::vector<int16_t>>(pcm, pcm + samples) };
        XAUDIO2_BUFFER b = {};
        b.AudioBytes = (UINT32)(samples * 2); b.pAudioData = (const BYTE*)c->pcm->data(); b.pContext = c;
        if (SUCCEEDED(v->sv->SubmitSourceBuffer(&b))) { if (!v->paused) v->sv->Start(); }
        else delete c;
    }
    LeaveCriticalSection(&g_lock);
}
void AudioExternalStop(void* p)
{
    Voice* v = (Voice*)p;
    if (!v) return;
    EnterCriticalSection(&g_lock);
    if (v->sv) { v->sv->Stop(); v->sv->FlushSourceBuffers(); }
    LeaveCriticalSection(&g_lock);
}

void AudioRegister()
{
    g_xmoVtbl[0] = (void*)&VoiceAddRef; g_xmoVtbl[1] = (void*)&VoiceRelease; g_xmoVtbl[2] = (void*)&StreamGetInfo;
    g_xmoVtbl[3] = (void*)&StreamGetStatus; g_xmoVtbl[4] = (void*)&StreamProcess; g_xmoVtbl[5] = (void*)&StreamDiscontinuity;
    g_xmoVtbl[6] = (void*)&StreamFlush;
    struct { const char* name; void* fn; } t[] = {
        { "DirectSoundCreate", (void*)&DirectSoundCreate }, { "XAudioDownloadEffectsImage", (void*)&XAudioDownloadEffectsImage },
        { "IDirectSound_CreateSoundBuffer", (void*)&IDirectSound_CreateSoundBuffer }, { "CDirectSound_CreateSoundBuffer", (void*)&IDirectSound_CreateSoundBuffer },
        { "IDirectSound_CreateSoundStream", (void*)&IDirectSound_CreateSoundStream }, { "CDirectSound_CreateSoundStream", (void*)&IDirectSound_CreateSoundStream },
        { "DirectSoundCreateBuffer", (void*)&DirectSoundCreateBuffer }, { "DirectSoundCreateStream", (void*)&DirectSoundCreateStream },
        { "DirectSoundDoWork", (void*)&DirectSoundDoWork }, { "XAudioCalculatePitch", (void*)&XAudioCalculatePitch },
        { "XAudioCreatePcmFormat", (void*)&XAudioCreatePcmFormat }, { "XAudioCreateAdpcmFormat", (void*)&XAudioCreateAdpcmFormat },
        // buffers
        { "IDirectSoundBuffer_SetFormat", (void*)&BufferSetFormat }, { "IDirectSoundBuffer_SetBufferData", (void*)&BufferSetBufferData },
        { "IDirectSoundBuffer_SetPlayRegion", (void*)&BufferSetPlayRegion }, { "IDirectSoundBuffer_SetLoopRegion", (void*)&BufferSetLoopRegion },
        { "IDirectSoundBuffer_SetCurrentPosition", (void*)&BufferSetCurrentPosition }, { "IDirectSoundBuffer_Play", (void*)&BufferPlay },
        { "IDirectSoundBuffer_Stop", (void*)&BufferStop }, { "IDirectSoundBuffer_StopEx", (void*)&BufferStopEx },
        { "IDirectSoundBuffer_GetStatus", (void*)&BufferGetStatus }, { "CDirectSoundBuffer_GetStatus", (void*)&BufferGetStatus },
        { "IDirectSoundBuffer_GetCurrentPosition", (void*)&BufferGetCurrentPosition }, { "CDirectSoundBuffer_GetCurrentPosition", (void*)&BufferGetCurrentPosition },
        { "IDirectSoundBuffer_SetVolume", (void*)&VoiceSetVolume }, { "IDirectSoundBuffer_SetPitch", (void*)&VoiceSetPitch },
        { "IDirectSoundBuffer_SetMixBins", (void*)&VoiceSetMixBins }, { "IDirectSoundBuffer_SetMixBinVolumes_8", (void*)&VoiceSetMixBinVolumes },
        { "IDirectSoundBuffer_SetLFO", (void*)&VoiceNop1 }, { "IDirectSoundBuffer_SetEG", (void*)&VoiceNop1 },
        { "IDirectSoundBuffer_SetFilter", (void*)&VoiceNop1 }, { "IDirectSoundBuffer_SetHeadroom", (void*)&VoiceNop1 },
        { "IDirectSoundBuffer_Set3DVoiceData", (void*)&VoiceNop1 }, { "IDirectSoundBuffer_Use3DVoiceData", (void*)&VoiceNop1 },
        { "IDirectSoundBuffer_SetOutputBuffer", (void*)&VoiceNop1 },
        { "IDirectSoundBuffer_GetVoiceProperties", (void*)&VoiceGetVoiceProperties }, { "CDirectSoundBuffer_GetVoiceProperties", (void*)&VoiceGetVoiceProperties },
        { "IDirectSoundBuffer_AddRef", (void*)&VoiceAddRef }, { "IDirectSoundBuffer_Release", (void*)&VoiceRelease },
        // streams
        { "IDirectSoundStream_SetFormat", (void*)&StreamSetFormat }, { "CDirectSoundStream_SetFormat", (void*)&StreamSetFormat },
        { "IDirectSoundStream_Process", (void*)&StreamProcess }, { "CDirectSoundStream_Process", (void*)&StreamProcess },
        { "IDirectSoundStream_Flush", (void*)&StreamFlush }, { "CDirectSoundStream_Flush", (void*)&StreamFlush },
        { "IDirectSoundStream_FlushEx", (void*)&StreamFlushEx }, { "CDirectSoundStream_FlushEx", (void*)&StreamFlushEx },
        { "IDirectSoundStream_Discontinuity", (void*)&StreamDiscontinuity }, { "CDirectSoundStream_Discontinuity", (void*)&StreamDiscontinuity },
        { "IDirectSoundStream_GetStatus", (void*)&StreamGetStatus }, { "CDirectSoundStream_GetStatus", (void*)&StreamGetStatus },
        { "CDirectSoundStream_GetStatus__r2", (void*)&StreamGetStatus }, { "CDirectSoundStream_GetInfo", (void*)&StreamGetInfo },
        { "IDirectSoundStream_Pause", (void*)&StreamPause }, { "CDirectSoundStream_Pause", (void*)&StreamPause },
        { "IDirectSoundStream_SetVolume", (void*)&VoiceSetVolume }, { "IDirectSoundStream_SetPitch", (void*)&VoiceSetPitch },
        { "IDirectSoundStream_SetMixBins", (void*)&VoiceSetMixBins }, { "IDirectSoundStream_SetMixBinVolumes_8", (void*)&VoiceSetMixBinVolumes },
        { "IDirectSoundStream_SetLFO", (void*)&VoiceNop1 }, { "IDirectSoundStream_SetEG", (void*)&VoiceNop1 },
        { "IDirectSoundStream_SetFilter", (void*)&VoiceNop1 }, { "IDirectSoundStream_SetHeadroom", (void*)&VoiceNop1 },
        { "IDirectSoundStream_Set3DVoiceData", (void*)&VoiceNop1 }, { "IDirectSoundStream_Use3DVoiceData", (void*)&VoiceNop1 },
        { "IDirectSoundStream_SetOutputBuffer", (void*)&VoiceNop1 },
        { "IDirectSoundStream_GetVoiceProperties", (void*)&VoiceGetVoiceProperties }, { "CDirectSoundStream_GetVoiceProperties", (void*)&VoiceGetVoiceProperties },
        { "CDirectSoundVoice_GetVoiceProperties", (void*)&VoiceGetVoiceProperties },
        { "IDirectSoundStream_AddRef", (void*)&VoiceAddRef }, { "IDirectSoundStream_Release", (void*)&VoiceRelease },
        { "CDirectSoundStream_AddRef", (void*)&VoiceAddRef }, { "CDirectSoundStream_Release", (void*)&VoiceRelease },
        // device-wide settings without an effect here
        { "IDirectSound_Release", (void*)&Nop1 }, { "IDirectSound_CommitDeferredSettings", (void*)&Nop1 },
        { "IDirectSound_SynchPlayback", (void*)&Nop1 },
        { "IDirectSound_SetMixBinHeadroom", (void*)&Nop3 }, { "IDirectSound_SetI3DL2Listener", (void*)&Nop3 },
        { "IDirectSound_SetDistanceFactor", (void*)&Nop3 },
        { "IDirectSound3DCalculator_Calculate3D", (void*)&Nop2 }, { "IDirectSound3DCalculator_GetVoiceData", (void*)&Nop5 },
    };
    for (auto& e : t) HookImplement(e.name, e.fn);
}
