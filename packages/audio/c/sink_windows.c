#include "pthread.h"

#include <audioclient.h>
#include <errno.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <objbase.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "deadline.h"
#include "sink.h"

#define BYM_RING_BITS 14u
#define BYM_RING_FRAMES (1u << BYM_RING_BITS)
#define BYM_RING_MASK (BYM_RING_FRAMES - 1u)
#define BYM_FRAME_BYTES 8u
#define BYM_TICK_MS 50u
#define BYM_OPEN_MS 5000
#define BYM_STALL_MS 4000
#define BYM_DRAIN_MS 2000

#ifndef BYM_CO_INIT
#define BYM_CO_INIT(r, f) CoInitializeEx((r), (f))
#define BYM_CO_UNINIT() CoUninitialize()
#define BYM_CO_CREATE(c, o, ctx, i, p) CoCreateInstance((c), (o), (ctx), (i), (p))
#endif

static const CLSID kClsidEnumerator = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const IID kIidEnumerator = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const IID kIidAudioClient = {0x1CB9AD4C, 0xDBFA, 0x4C32, {0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2}};
static const IID kIidRenderClient = {0xF294ACFC, 0x3146, 0x4483, {0xA7, 0xBF, 0xAD, 0xDC, 0xA7, 0xC2, 0x60, 0xE2}};
static const GUID kSubformatFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}};

typedef struct {
    IMMDeviceEnumerator *enumr;
    IMMDevice *dev;
    IAudioClient *client;
    IAudioRenderClient *render;
    float *xfer;
    UINT32 dev_frames;
    int32_t co_owned;
    int32_t running;
} WasapiDev;

struct BymSink {
    BymStop stop;
    int32_t rate;
    int32_t init_done;
    int32_t init_ok;
    int32_t held;
    int32_t flush_req;
    int32_t drain_req;
    int32_t drained;
    int32_t closed;
    int32_t failed;
    int32_t started;
    HRESULT last_hr;
    uint32_t head;
    uint32_t used;
    uint32_t pad;
    float *ring;
    HANDLE evt;
    pthread_mutex_t mu;
    pthread_cond_t cv;
    pthread_t worker;
};

static int32_t is_stopped(BymSink *s) {
    return s->stop.callback && s->stop.callback(s->stop.opaque);
}

static void put_err(char *buf, int32_t cap, const char *msg) {
    if (!buf || cap <= 0) return;
    snprintf(buf, (size_t)cap, "%s", msg);
}

static void put_hr_err(char *buf, int32_t cap, HRESULT hr, const char *fallback) {
    if (!buf || cap <= 0) return;
    if (FAILED(hr)) snprintf(buf, (size_t)cap, "WASAPI error 0x%08lX", (unsigned long)hr);
    else snprintf(buf, (size_t)cap, "%s", fallback);
}

static void build_wfx(WAVEFORMATEXTENSIBLE *o, int32_t rate) {
    memset(o, 0, sizeof(*o));
    o->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    o->Format.nChannels = 2;
    o->Format.nSamplesPerSec = (DWORD)rate;
    o->Format.wBitsPerSample = 32;
    o->Format.nBlockAlign = BYM_FRAME_BYTES;
    o->Format.nAvgBytesPerSec = (DWORD)rate * BYM_FRAME_BYTES;
    o->Format.cbSize = 22;
    o->Samples.wValidBitsPerSample = 32;
    o->dwChannelMask = 3;
    o->SubFormat = kSubformatFloat;
}

static void ring_push(BymSink *s, const float *pcm, uint32_t n) {
    uint32_t tail = (s->head + s->used) & BYM_RING_MASK;
    uint32_t first = BYM_RING_FRAMES - tail;
    if (first > n) first = n;
    memcpy(s->ring + (size_t)tail * 2u, pcm, (size_t)first * BYM_FRAME_BYTES);
    if (n > first) {
        memcpy(s->ring, pcm + (size_t)first * 2u, (size_t)(n - first) * BYM_FRAME_BYTES);
    }
    s->used += n;
}

static void ring_pop(BymSink *s, float *dst, uint32_t n) {
    uint32_t first = BYM_RING_FRAMES - s->head;
    if (first > n) first = n;
    memcpy(dst, s->ring + (size_t)s->head * 2u, (size_t)first * BYM_FRAME_BYTES);
    if (n > first) {
        memcpy(dst + (size_t)first * 2u, s->ring, (size_t)(n - first) * BYM_FRAME_BYTES);
    }
    s->head = (s->head + n) & BYM_RING_MASK;
    s->used -= n;
}

static void mark_failed(BymSink *s, HRESULT hr) {
    pthread_mutex_lock(&s->mu);
    if (!s->closed) {
        s->failed = 1;
        s->last_hr = hr;
    }
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
}

static void publish_init(BymSink *s, int32_t ok, HRESULT hr) {
    pthread_mutex_lock(&s->mu);
    s->init_ok = ok;
    s->last_hr = hr;
    s->init_done = 1;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
}

static HRESULT init_com(WasapiDev *w) {
    HRESULT hr = BYM_CO_INIT(NULL, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE) return hr;
    w->co_owned = SUCCEEDED(hr) ? 1 : 0;
    return S_OK;
}

static HRESULT activate_client(WasapiDev *w) {
    HRESULT hr = BYM_CO_CREATE(&kClsidEnumerator, NULL, CLSCTX_ALL, &kIidEnumerator, (void **)&w->enumr);
    if (FAILED(hr)) return hr;
    hr = w->enumr->lpVtbl->GetDefaultAudioEndpoint(w->enumr, eRender, eConsole, &w->dev);
    if (FAILED(hr)) return hr;
    return w->dev->lpVtbl->Activate(w->dev, &kIidAudioClient, CLSCTX_ALL, NULL, (void **)&w->client);
}

static HRESULT configure_stream(BymSink *s, WasapiDev *w) {
    WAVEFORMATEXTENSIBLE wfx;
    DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    build_wfx(&wfx, s->rate);
    HRESULT hr = w->client->lpVtbl->Initialize(w->client, AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, (WAVEFORMATEX *)&wfx, NULL);
    if (FAILED(hr)) return hr;
    hr = w->client->lpVtbl->SetEventHandle(w->client, s->evt);
    if (FAILED(hr)) return hr;
    return w->client->lpVtbl->GetService(w->client, &kIidRenderClient, (void **)&w->render);
}

static HRESULT start_buffer(WasapiDev *w) {
    HRESULT hr = w->client->lpVtbl->GetBufferSize(w->client, &w->dev_frames);
    if (FAILED(hr) || w->dev_frames == 0u) return FAILED(hr) ? hr : E_FAIL;
    w->xfer = (float *)malloc((size_t)w->dev_frames * BYM_FRAME_BYTES);
    if (!w->xfer) return E_OUTOFMEMORY;
    hr = w->client->lpVtbl->Start(w->client);
    if (SUCCEEDED(hr)) w->running = 1;
    return hr;
}

static HRESULT open_wasapi(BymSink *s, WasapiDev *w) {
    HRESULT hr = init_com(w);
    if (FAILED(hr)) return hr;
    hr = activate_client(w);
    if (FAILED(hr)) return hr;
    hr = configure_stream(s, w);
    if (FAILED(hr)) return hr;
    return start_buffer(w);
}

static void release_interfaces(WasapiDev *w) {
    if (w->render) w->render->lpVtbl->Release(w->render);
    if (w->client) w->client->lpVtbl->Release(w->client);
    if (w->dev) w->dev->lpVtbl->Release(w->dev);
    if (w->enumr) w->enumr->lpVtbl->Release(w->enumr);
}

static void close_wasapi(WasapiDev *w) {
    if (w->running && w->client) w->client->lpVtbl->Stop(w->client);
    free(w->xfer);
    release_interfaces(w);
    if (w->co_owned) BYM_CO_UNINIT();
}

static HRESULT reset_client(WasapiDev *w, int32_t held) {
    if (w->running) {
        w->client->lpVtbl->Stop(w->client);
        w->running = 0;
    }
    HRESULT hr = w->client->lpVtbl->Reset(w->client);
    if (FAILED(hr) || held) return hr;
    hr = w->client->lpVtbl->Start(w->client);
    if (SUCCEEDED(hr)) w->running = 1;
    return hr;
}

static HRESULT sync_hold(WasapiDev *w, int32_t held) {
    if (held && w->running) {
        w->running = 0;
        return w->client->lpVtbl->Stop(w->client);
    }
    if (!held && !w->running) {
        HRESULT hr = w->client->lpVtbl->Start(w->client);
        if (SUCCEEDED(hr)) w->running = 1;
        return hr;
    }
    return S_OK;
}

static uint32_t pull_audio(BymSink *s, WasapiDev *w, uint32_t pad) {
    uint32_t avail = w->dev_frames > pad ? w->dev_frames - pad : 0u;
    uint32_t take;
    pthread_mutex_lock(&s->mu);
    take = s->used < avail ? s->used : avail;
    s->pad = pad + take;
    if (take > 0u) ring_pop(s, w->xfer, take);
    else if (s->drain_req && pad == 0u) {
        s->drain_req = 0;
        s->drained = 1;
    }
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
    return take;
}

static HRESULT push_audio(WasapiDev *w, uint32_t take) {
    BYTE *buf = NULL;
    HRESULT hr = w->render->lpVtbl->GetBuffer(w->render, take, &buf);
    if (FAILED(hr)) return hr;
    memcpy(buf, w->xfer, (size_t)take * BYM_FRAME_BYTES);
    return w->render->lpVtbl->ReleaseBuffer(w->render, take, 0);
}

static HRESULT render_tick(BymSink *s, WasapiDev *w) {
    UINT32 pad = 0u;
    HRESULT hr = w->client->lpVtbl->GetCurrentPadding(w->client, &pad);
    if (FAILED(hr)) return hr;
    uint32_t take = pull_audio(s, w, pad);
    return take > 0u ? push_audio(w, take) : S_OK;
}

static int32_t take_control(BymSink *s, int32_t *held, int32_t *flush) {
    int32_t closed;
    pthread_mutex_lock(&s->mu);
    closed = s->closed;
    *held = s->held;
    *flush = s->flush_req;
    if (*flush) {
        s->flush_req = 0;
        s->pad = 0u;
    }
    pthread_mutex_unlock(&s->mu);
    return closed;
}

static HRESULT step_worker(BymSink *s, WasapiDev *w, int32_t held, int32_t flush) {
    HRESULT hr = flush ? reset_client(w, held) : sync_hold(w, held);
    if (FAILED(hr) || !w->running) return hr;
    return render_tick(s, w);
}

static void *sink_worker(void *arg) {
    BymSink *s = (BymSink *)arg;
    WasapiDev w;
    memset(&w, 0, sizeof(w));
    HRESULT hr = open_wasapi(s, &w);
    if (FAILED(hr)) {
        publish_init(s, 0, hr);
        close_wasapi(&w);
        return NULL;
    }
    publish_init(s, 1, S_OK);
    for (;;) {
        int32_t held = 0;
        int32_t flush = 0;
        WaitForSingleObject(s->evt, BYM_TICK_MS);
        if (take_control(s, &held, &flush)) break;
        hr = step_worker(s, &w, held, flush);
        if (FAILED(hr)) {
            mark_failed(s, hr);
            break;
        }
    }
    close_wasapi(&w);
    return NULL;
}

static int32_t await_open(BymSink *s, char *err_buf, int32_t err_cap) {
    struct timespec at = bym_deadline(BYM_OPEN_MS);
    pthread_mutex_lock(&s->mu);
    while (!s->init_done && !is_stopped(s)) {
        if (pthread_cond_timedwait(&s->cv, &s->mu, &at) != 0) break;
    }
    int32_t ok = s->init_done && s->init_ok;
    HRESULT hr = s->last_hr;
    pthread_mutex_unlock(&s->mu);
    if (!ok) put_hr_err(err_buf, err_cap, hr, "audio output unavailable");
    return ok;
}

static BymSink *alloc_sink(int32_t sample_rate, BymStop stop) {
    BymSink *s = (BymSink *)calloc(1, sizeof(BymSink));
    if (!s) return NULL;
    s->rate = sample_rate > 0 ? sample_rate : 48000;
    s->stop = stop;
    s->ring = (float *)malloc((size_t)BYM_RING_FRAMES * BYM_FRAME_BYTES);
    s->evt = CreateEventW(NULL, FALSE, FALSE, NULL);
    pthread_mutex_init(&s->mu, NULL);
    pthread_cond_init(&s->cv, NULL);
    if (s->ring && s->evt) return s;
    bym_sink_close(s);
    return NULL;
}

BymSink *bym_sink_open(int32_t sample_rate, BymStop stop, char *err_buf, int32_t err_cap) {
    BymSink *s = alloc_sink(sample_rate, stop);
    if (!s) {
        put_err(err_buf, err_cap, "audio output allocation failed");
        return NULL;
    }
    if (pthread_create(&s->worker, NULL, sink_worker, s) != 0) {
        put_err(err_buf, err_cap, "audio worker start failed");
        bym_sink_close(s);
        return NULL;
    }
    s->started = 1;
    if (await_open(s, err_buf, err_cap)) return s;
    bym_sink_close(s);
    return NULL;
}

void bym_sink_warm(void) {}

static int32_t wait_step(BymSink *s, const struct timespec *at, int32_t *stalled) {
    if (s->held) {
        pthread_cond_wait(&s->cv, &s->mu);
        return 0;
    }
    int rc = pthread_cond_timedwait(&s->cv, &s->mu, at);
    if (rc == ETIMEDOUT) {
        *stalled = 1;
        return -1;
    }
    return 0;
}

static int32_t sink_alive(BymSink *s) {
    return !s->closed && !s->failed && !is_stopped(s);
}

static int32_t wait_room(BymSink *s, int32_t *stalled) {
    struct timespec at = bym_deadline(BYM_STALL_MS);
    while (sink_alive(s) && s->used == BYM_RING_FRAMES) {
        if (wait_step(s, &at, stalled) < 0) return -1;
    }
    return sink_alive(s) ? 0 : -1;
}

static int32_t write_piece(BymSink *s, const float *pcm, uint32_t left, char *err_buf, int32_t err_cap) {
    int32_t stalled = 0;
    pthread_mutex_lock(&s->mu);
    if (wait_room(s, &stalled) < 0) {
        HRESULT hr = s->failed ? s->last_hr : S_OK;
        pthread_mutex_unlock(&s->mu);
        put_hr_err(err_buf, err_cap, hr, stalled ? "audio output stalled" : "audio output stopped");
        return -1;
    }
    uint32_t free_n = BYM_RING_FRAMES - s->used;
    uint32_t n = left < free_n ? left : free_n;
    ring_push(s, pcm, n);
    pthread_mutex_unlock(&s->mu);
    SetEvent(s->evt);
    return (int32_t)n;
}

int32_t bym_sink_write(BymSink *s, const float *pcm, int32_t frames, char *err_buf, int32_t err_cap) {
    if (!s || frames <= 0) return 0;
    uint32_t left = (uint32_t)frames;
    while (left > 0u) {
        int32_t n = write_piece(s, pcm, left, err_buf, err_cap);
        if (n < 0) return -1;
        pcm += (size_t)n * 2u;
        left -= (uint32_t)n;
    }
    return 0;
}

int64_t bym_sink_latency_ms(BymSink *s) {
    if (!s) return 0;
    pthread_mutex_lock(&s->mu);
    int64_t ms = (int64_t)(s->used + s->pad) * 1000 / s->rate;
    pthread_mutex_unlock(&s->mu);
    return ms;
}

void bym_sink_hold(BymSink *s, int32_t on) {
    if (!s) return;
    pthread_mutex_lock(&s->mu);
    s->held = on != 0;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
    SetEvent(s->evt);
}

void bym_sink_wake(BymSink *s) {
    if (!s) return;
    pthread_mutex_lock(&s->mu);
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
    SetEvent(s->evt);
}

static int32_t drain_pending(BymSink *s) {
    return !s->closed && !s->failed && !s->drained && !is_stopped(s) && (s->used > 0u || s->pad > 0u);
}

void bym_sink_drain(BymSink *s) {
    if (!s) return;
    struct timespec at = bym_deadline(BYM_DRAIN_MS);
    pthread_mutex_lock(&s->mu);
    s->drain_req = 1;
    s->drained = 0;
    SetEvent(s->evt);
    while (drain_pending(s)) {
        if (pthread_cond_timedwait(&s->cv, &s->mu, &at) == ETIMEDOUT) break;
    }
    s->drain_req = 0;
    pthread_mutex_unlock(&s->mu);
}

void bym_sink_flush(BymSink *s) {
    if (!s) return;
    pthread_mutex_lock(&s->mu);
    s->used = 0u;
    s->head = 0u;
    s->pad = 0u;
    s->held = 0;
    s->drain_req = 0;
    s->flush_req = 1;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
    SetEvent(s->evt);
}

void bym_sink_close(BymSink *s) {
    if (!s) return;
    pthread_mutex_lock(&s->mu);
    s->closed = 1;
    pthread_cond_broadcast(&s->cv);
    pthread_mutex_unlock(&s->mu);
    if (s->evt) SetEvent(s->evt);
    if (s->started) pthread_join(s->worker, NULL);
    if (s->evt) CloseHandle(s->evt);
    free(s->ring);
    pthread_mutex_destroy(&s->mu);
    pthread_cond_destroy(&s->cv);
    free(s);
}
