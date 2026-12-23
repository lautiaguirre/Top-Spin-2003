// XMV video playback (XDK xmv.lib) on top of Windows Media Foundation.
// The disc's .xmv files (WMV2 video) are converted once to MP4/H.264 by port\tools_convert_videos.ps1
// (game\media\videos\pc\<name>.mp4); here each XMVDecoder is an IMFSourceReader that outputs YUY2, the format of
// the surfaces the title hands to XMVDecoder_GetNextFrame (it then draws them as linear YUY2 textures).
// Functions (Menu.xbe, addresses in analysis/symbols_Menu.txt, all __stdcall):
//   CreateDecoderForFile(flags, path, &dec)  GetVideoDescriptor(dec, &desc{w,h,fps,audioStreams})
//   EnableAudioStream(dec, i, flags, mixbins, &stream)  GetNextFrame(dec, surface, &result, &time)
//   GetPlaybackTime(dec) -> ms   TerminatePlayback(dec)   CloseDecoder(dec)
// Audio: a second source reader decodes the MP4's AAC track to 16-bit PCM; when the title enables the audio stream it
// gets an external XAudio2 voice from audio.cpp (as its DirectSound stream) that GetNextFrame keeps fed (~200 ms ahead).
#include "xgfx.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <vector>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

void HookImplement(const char* name, void* fn);
void* AudioExternalCreate(int channels, int rate, const void* mixbins);
DWORD AudioExternalQueuedMs(void* voice);
void  AudioExternalSubmit(void* voice, const int16_t* pcm, size_t samples);
void  AudioExternalStop(void* voice);

struct XmvDecoder {
    IMFSourceReader* reader = nullptr;
    DWORD w = 0, h = 0, stride = 0, fps = 30;
    LARGE_INTEGER start = {};
    bool started = false, eof = false;
    std::vector<uint8_t> frame;   // last decoded frame (YUY2, w*2 per row)
    LONGLONG lastPts = -1;
    // soundtrack
    IMFSourceReader* areader = nullptr;
    UINT32 ach = 0, arate = 0;
    void* voice = nullptr;
    bool aeof = false;
    std::vector<int16_t> apend;   // decoded PCM not yet submitted (sent in ~50 ms chunks)
};

static void OpenAudio(XmvDecoder* d, const wchar_t* file)
{
    if (FAILED(MFCreateSourceReaderFromURL(file, nullptr, &d->areader))) { d->areader = nullptr; return; }
    d->areader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (FAILED(d->areader->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE))) { d->areader->Release(); d->areader = nullptr; return; }
    IMFMediaType* mt = nullptr;
    MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    mt->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    mt->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    HRESULT hr = d->areader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, mt);
    mt->Release();
    IMFMediaType* cur = nullptr;
    if (SUCCEEDED(hr)) hr = d->areader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, &cur);
    if (SUCCEEDED(hr)) {
        cur->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &d->ach);
        cur->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &d->arate);
        cur->Release();
    }
    if (FAILED(hr) || !d->ach || !d->arate) { d->areader->Release(); d->areader = nullptr; d->ach = d->arate = 0; }
}

// Keeps ~200 ms of soundtrack queued on the voice.
static void PumpAudio(XmvDecoder* d)
{
    if (!d->voice || !d->areader) return;
    const size_t chunk = (size_t)d->arate / 20 * d->ach;   // 50 ms
    while (AudioExternalQueuedMs(d->voice) < 200) {
        while (d->apend.size() < chunk && !d->aeof) {
            DWORD flags = 0; LONGLONG pts = 0; IMFSample* s = nullptr;
            HRESULT hr = d->areader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, &pts, &s);
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) { d->aeof = true; if (s) s->Release(); break; }
            if (!s) continue;
            IMFMediaBuffer* b = nullptr;
            if (SUCCEEDED(s->ConvertToContiguousBuffer(&b))) {
                BYTE* p = nullptr; DWORD len = 0;
                if (SUCCEEDED(b->Lock(&p, nullptr, &len))) { d->apend.insert(d->apend.end(), (const int16_t*)p, (const int16_t*)p + len / 2); b->Unlock(); }
                b->Release();
            }
            s->Release();
        }
        if (d->apend.empty()) break;
        size_t n = d->apend.size() < chunk ? d->apend.size() : chunk;
        n -= n % d->ach;
        if (!n) break;
        AudioExternalSubmit(d->voice, d->apend.data(), n);
        d->apend.erase(d->apend.begin(), d->apend.begin() + n);
    }
}

static bool MfInit()
{
    static int state = 0;   // 0 untried, 1 ok, -1 failed
    if (!state) {
        HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
        state = SUCCEEDED(hr) ? 1 : -1;
        Log("xmv: Media Foundation %s (%08lx)", state > 0 ? "ready" : "failed", hr);
    }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);   // per calling thread; repeated calls are harmless
    return state > 0;
}

static DWORD ElapsedMs(XmvDecoder* d)
{
    if (!d->started) return 0;
    LARGE_INTEGER n, f; QueryPerformanceCounter(&n); QueryPerformanceFrequency(&f);
    return (DWORD)((n.QuadPart - d->start.QuadPart) * 1000 / f.QuadPart);
}

static LONG __stdcall XMV_CreateDecoderForFile(DWORD flags, const char* path, XmvDecoder** out)
{
    *out = nullptr;
    if (!path || !MfInit()) return E_FAIL;
    std::string p = path;
    size_t slash = p.find_last_of("\\/"), dot = p.find_last_of('.');
    std::string base = p.substr(slash == std::string::npos ? 0 : slash + 1, dot == std::string::npos || dot < slash ? std::string::npos : dot - (slash + 1));
    std::string file = g_gameDir + "\\media\\videos\\pc\\" + base + ".mp4";
    wchar_t wfile[MAX_PATH]; MultiByteToWideChar(CP_ACP, 0, file.c_str(), -1, wfile, MAX_PATH);
    if (GetFileAttributesW(wfile) == INVALID_FILE_ATTRIBUTES) {
        Log("xmv: %s -> %s missing (run port\\tools_convert_videos.ps1)", path, file.c_str());
        return E_FAIL;
    }
    IMFAttributes* attr = nullptr;
    MFCreateAttributes(&attr, 2);
    attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);   // lets the reader convert to YUY2
    XmvDecoder* d = new XmvDecoder();
    HRESULT hr = MFCreateSourceReaderFromURL(wfile, attr, &d->reader);
    attr->Release();
    if (FAILED(hr)) { Log("xmv: cannot open %s (%08lx)", file.c_str(), hr); delete d; return E_FAIL; }
    d->reader->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    d->reader->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    IMFMediaType* mt = nullptr;
    MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_YUY2);
    hr = d->reader->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, mt);
    mt->Release();
    IMFMediaType* cur = nullptr;
    if (SUCCEEDED(hr)) hr = d->reader->GetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur);
    if (FAILED(hr)) { Log("xmv: %s: no YUY2 output (%08lx)", file.c_str(), hr); d->reader->Release(); delete d; return E_FAIL; }
    UINT32 w = 0, h = 0, num = 30, den = 1;
    MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h);
    MFGetAttributeRatio(cur, MF_MT_FRAME_RATE, &num, &den);
    UINT32 stride = 0; if (FAILED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)) || (int)stride <= 0) stride = w * 2;
    MFVideoArea area; UINT32 sz = 0;   // visible size (H.264 pads the coded height to a multiple of 16)
    if (SUCCEEDED(cur->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, (UINT8*)&area, sizeof area, &sz))) { w = area.Area.cx; h = area.Area.cy; }
    cur->Release();
    d->w = w; d->h = h; d->stride = stride; d->fps = den ? (num + den / 2) / den : 30;
    d->frame.assign((size_t)w * 2 * h, 0);
    OpenAudio(d, wfile);
    for (size_t i = 0; i < d->frame.size(); i += 4) { d->frame[i] = 16; d->frame[i + 1] = 128; d->frame[i + 2] = 16; d->frame[i + 3] = 128; }   // black
    Log("xmv: open %s -> %s (%ux%u, %u fps, flags %lx, audio %u ch %u Hz)", path, file.c_str(), w, h, d->fps, flags, d->ach, d->arate);
    *out = d;
    return S_OK;
}

static LONG __stdcall XMV_GetVideoDescriptor(XmvDecoder* d, DWORD* desc)
{
    if (!d) return E_FAIL;
    desc[0] = d->w; desc[1] = d->h; desc[2] = d->fps; desc[3] = d->areader ? 1 : 0;   // audio stream count
    return S_OK;
}

static LONG __stdcall XMV_EnableAudioStream(XmvDecoder* d, DWORD stream, DWORD flags, void* mixbins, void** out)
{
    if (out) *out = nullptr;
    if (!d || !d->areader || stream != 0) return E_FAIL;
    if (!d->voice) d->voice = AudioExternalCreate((int)d->ach, (int)d->arate, mixbins);
    Log("xmv: audio stream enabled (%u ch, %u Hz, flags %lx)", d->ach, d->arate, flags);
    if (out) *out = d->voice;
    return d->voice ? S_OK : E_FAIL;
}

// Reads frames until the one due at the current playback time (the title paces calls with GetPlaybackTime).
static bool DecodeDue(XmvDecoder* d)
{
    LONGLONG due = (LONGLONG)ElapsedMs(d) * 10000;   // 100 ns units
    LONGLONG frameDur = 10000000LL / (d->fps ? d->fps : 30);
    // the title asks every refresh (60 Hz): hand out the next frame only once it is due (videos at 1x)
    if (d->lastPts >= 0 && d->lastPts + frameDur > due) return false;
    bool got = false;
    for (int i = 0; i < 8 && !d->eof; i++) {
        DWORD flags = 0; LONGLONG pts = 0; IMFSample* s = nullptr;
        HRESULT hr = d->reader->ReadSample((DWORD)MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &pts, &s);
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) { d->eof = true; if (s) s->Release(); break; }
        if (!s) continue;
        IMFMediaBuffer* b = nullptr;
        if (SUCCEEDED(s->ConvertToContiguousBuffer(&b))) {
            BYTE* p = nullptr; DWORD len = 0;
            if (SUCCEEDED(b->Lock(&p, nullptr, &len))) {
                for (DWORD y = 0; y < d->h && (size_t)(y + 1) * d->stride <= len; y++) memcpy(&d->frame[(size_t)y * d->w * 2], p + (size_t)y * d->stride, d->w * 2);
                b->Unlock();
            }
            b->Release();
        }
        s->Release();
        d->lastPts = pts; got = true;
        if (pts + frameDur > due) break;   // caught up (late frames are skipped)
    }
    return got;
}

static LONG __stdcall XMV_GetNextFrame(XmvDecoder* d, const void* surface, DWORD* result, LONGLONG* time)
{
    if (result) *result = 3;   // XMV_FAIL
    if (!d) return E_FAIL;
    if (!d->started) { d->started = true; QueryPerformanceCounter(&d->start); }
    bool got = DecodeDue(d);
    PumpAudio(d);
    if (!got && d->eof) { if (result) *result = 2; return S_OK; }   // XMV_ENDOFFILE
    XTexDesc t;
    if (got && surface && XTexDescribe(surface, &t) && t.mem && MemReadable(t.mem, 4)) {
        DWORD pitch = t.pitch ? t.pitch : t.width * 2;
        DWORD rows = t.height < d->h ? t.height : d->h, bytes = (t.width < d->w ? t.width : d->w) * 2;
        for (DWORD y = 0; y < rows; y++) memcpy((uint8_t*)t.mem + (size_t)y * pitch, &d->frame[(size_t)y * d->w * 2], bytes);
    }
    static int dbg; if (getenv("TOPSPIN_XMV_DEBUG") && (dbg++ % 30) == 0)
        Log("xmv: GetNextFrame #%d elapsed %lu ms, frame pts %lld ms, got %d eof %d", dbg, ElapsedMs(d), d->lastPts / 10000, got, d->eof);
    if (time) *time = d->lastPts > 0 ? d->lastPts : 0;
    if (result) *result = got ? 1 : 0;   // XMV_NEWFRAME / XMV_NOFRAME
    return S_OK;
}

static DWORD __stdcall XMV_GetPlaybackTime(XmvDecoder* d) { return d ? ElapsedMs(d) : 0; }
static LONG __stdcall XMV_TerminatePlayback(XmvDecoder* d) { if (d) { d->eof = true; if (d->voice) AudioExternalStop(d->voice); } return S_OK; }
static LONG __stdcall XMV_CloseDecoder(XmvDecoder* d)
{
    if (!d) return S_OK;
    if (d->reader) d->reader->Release();
    if (d->areader) d->areader->Release();
    if (d->voice) AudioExternalStop(d->voice);   // the voice object itself belongs to the title's stream (Release)
    delete d;
    return S_OK;
}

void XmvRegister()
{
    HookImplement("XMVDecoder_CreateDecoderForFile", (void*)&XMV_CreateDecoderForFile);
    HookImplement("XMVDecoder_GetVideoDescriptor", (void*)&XMV_GetVideoDescriptor);
    HookImplement("XMVDecoder_EnableAudioStream", (void*)&XMV_EnableAudioStream);
    HookImplement("XMVDecoder_GetNextFrame", (void*)&XMV_GetNextFrame);
    HookImplement("XMVDecoder_GetPlaybackTime", (void*)&XMV_GetPlaybackTime);
    HookImplement("XMVDecoder_TerminatePlayback", (void*)&XMV_TerminatePlayback);
    HookImplement("XMVDecoder_CloseDecoder", (void*)&XMV_CloseDecoder);
}

// ---- Network (XNet / Xbox Live) is not available on PC: default.xbe initializes it at boot and its driver touches
// the NIC registers (0xFEF00000). Report "network subsystem not ready" instead, so the title goes on offline.
static int __stdcall XNet_XnInit(void* a, void* b, void* c, int wsa, WORD ver, void* data) { Log("net: XnInit -> not available (offline)"); return 10091; }
static int __stdcall XNet_WSAStartup(WORD ver, void* data) { return 10091; }   // WSASYSNOTREADY
void NetRegister()
{
    HookImplement("XnInit_24", (void*)&XNet_XnInit);
    HookImplement("WSAStartup", (void*)&XNet_WSAStartup);
}
