#include "pthread.h"
#include <objbase.h>

static HRESULT fake_co_init(LPVOID r, DWORD f);
static void fake_co_uninit(void);
static HRESULT fake_co_create(REFCLSID c, LPUNKNOWN o, DWORD ctx, REFIID i, LPVOID *p);

#define BYM_CO_INIT(r, f) fake_co_init((r), (f))
#define BYM_CO_UNINIT() fake_co_uninit()
#define BYM_CO_CREATE(c, o, ctx, i, p) fake_co_create((c), (o), (ctx), (i), (p))

#include "sink_windows.c"
#undef NDEBUG
#include <assert.h>

typedef struct {
    int32_t co_inits;
    int32_t co_uninits;
    HRESULT co_init_hr;
    HRESULT open_hr;
    HRESULT pad_hr;
    HRESULT get_buf_hr;
    DWORD init_flags;
    DWORD init_rate;
    WORD init_ch;
    UINT32 dev_frames;
    UINT32 pad;
    int32_t starts;
    int32_t stops;
    int32_t resets;
    int32_t released_calls;
    int32_t auto_consume;
    int32_t stall_pad;
    int32_t stopping;
    int32_t enum_refs;
    int32_t dev_refs;
    int32_t client_refs;
    int32_t render_refs;
    HANDLE evt;
    float out_buf[4096 * 2];
    int64_t rendered_frames;
    float last_sample;
} FakeWasapi;

static FakeWasapi fw;

static HRESULT fake_co_init(LPVOID r, DWORD f) {
    (void)r;
    (void)f;
    fw.co_inits++;
    return fw.co_init_hr;
}

static void fake_co_uninit(void) {
    fw.co_uninits++;
}

static HRESULT STDMETHODCALLTYPE rc_qi(IAudioRenderClient *t, REFIID i, void **p) {
    (void)t; (void)i; (void)p;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE rc_add(IAudioRenderClient *t) { (void)t; return (ULONG)++fw.render_refs; }
static ULONG STDMETHODCALLTYPE rc_rel(IAudioRenderClient *t) { (void)t; return (ULONG)--fw.render_refs; }

static HRESULT STDMETHODCALLTYPE rc_get_buf(IAudioRenderClient *t, UINT32 n, BYTE **p) {
    (void)t;
    if (FAILED(fw.get_buf_hr)) return fw.get_buf_hr;
    assert(n > 0u && n <= 4096u);
    *p = (BYTE *)fw.out_buf;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE rc_rel_buf(IAudioRenderClient *t, UINT32 n, DWORD flags) {
    (void)t;
    assert(flags == 0u);
    fw.released_calls++;
    fw.rendered_frames += (int64_t)n;
    fw.last_sample = fw.out_buf[(n - 1u) * 2u];
    fw.pad += n;
    if (fw.auto_consume) fw.pad = 0u;
    if (fw.evt) SetEvent(fw.evt);
    return S_OK;
}

static IAudioRenderClientVtbl g_rc_vtbl = { rc_qi, rc_add, rc_rel, rc_get_buf, rc_rel_buf };
static IAudioRenderClient g_rc = { &g_rc_vtbl };

static HRESULT STDMETHODCALLTYPE ac_qi(IAudioClient *t, REFIID i, void **p) { (void)t; (void)i; (void)p; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE ac_add(IAudioClient *t) { (void)t; return (ULONG)++fw.client_refs; }
static ULONG STDMETHODCALLTYPE ac_rel(IAudioClient *t) { (void)t; return (ULONG)--fw.client_refs; }

static HRESULT STDMETHODCALLTYPE ac_init(IAudioClient *t, AUDCLNT_SHAREMODE m, DWORD fl, REFERENCE_TIME d, REFERENCE_TIME p, const WAVEFORMATEX *w, LPCGUID g) {
    (void)t; (void)d; (void)p; (void)g;
    assert(m == AUDCLNT_SHAREMODE_SHARED);
    fw.init_flags = fl;
    fw.init_rate = w->nSamplesPerSec;
    fw.init_ch = w->nChannels;
    return fw.open_hr;
}

static HRESULT STDMETHODCALLTYPE ac_buf_size(IAudioClient *t, UINT32 *n) { (void)t; *n = fw.dev_frames; return S_OK; }
static HRESULT STDMETHODCALLTYPE ac_latency(IAudioClient *t, REFERENCE_TIME *l) { (void)t; *l = 0; return S_OK; }

static HRESULT STDMETHODCALLTYPE ac_padding(IAudioClient *t, UINT32 *p) {
    (void)t;
    if (FAILED(fw.pad_hr)) return fw.pad_hr;
    if (!fw.stall_pad && fw.pad > 0u) fw.pad = fw.pad > 256u ? fw.pad - 256u : 0u;
    *p = fw.pad;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE ac_supp(IAudioClient *t, AUDCLNT_SHAREMODE m, const WAVEFORMATEX *w, WAVEFORMATEX **c) {
    (void)t; (void)m; (void)w; (void)c;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE ac_mix(IAudioClient *t, WAVEFORMATEX **w) { (void)t; (void)w; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE ac_period(IAudioClient *t, REFERENCE_TIME *a, REFERENCE_TIME *b) { (void)t; (void)a; (void)b; return S_OK; }
static HRESULT STDMETHODCALLTYPE ac_start(IAudioClient *t) { (void)t; fw.starts++; return S_OK; }
static HRESULT STDMETHODCALLTYPE ac_stop(IAudioClient *t) { (void)t; fw.stops++; return S_OK; }
static HRESULT STDMETHODCALLTYPE ac_reset(IAudioClient *t) { (void)t; fw.resets++; fw.pad = 0u; return S_OK; }
static HRESULT STDMETHODCALLTYPE ac_set_evt(IAudioClient *t, HANDLE e) { (void)t; fw.evt = e; return S_OK; }

static HRESULT STDMETHODCALLTYPE ac_get_svc(IAudioClient *t, REFIID i, void **p) {
    (void)t; (void)i;
    fw.render_refs++;
    *p = &g_rc;
    return S_OK;
}

static IAudioClientVtbl g_ac_vtbl = {
    ac_qi, ac_add, ac_rel, ac_init, ac_buf_size, ac_latency, ac_padding,
    ac_supp, ac_mix, ac_period, ac_start, ac_stop, ac_reset, ac_set_evt, ac_get_svc
};
static IAudioClient g_ac = { &g_ac_vtbl };

static HRESULT STDMETHODCALLTYPE dev_qi(IMMDevice *t, REFIID i, void **p) { (void)t; (void)i; (void)p; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE dev_add(IMMDevice *t) { (void)t; return (ULONG)++fw.dev_refs; }
static ULONG STDMETHODCALLTYPE dev_rel(IMMDevice *t) { (void)t; return (ULONG)--fw.dev_refs; }

static HRESULT STDMETHODCALLTYPE dev_act(IMMDevice *t, REFIID i, DWORD c, PROPVARIANT *ap, void **p) {
    (void)t; (void)i; (void)c; (void)ap;
    fw.client_refs++;
    *p = &g_ac;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE dev_props(IMMDevice *t, DWORD a, IPropertyStore **p) { (void)t; (void)a; (void)p; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE dev_id(IMMDevice *t, LPWSTR *s) { (void)t; (void)s; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE dev_state(IMMDevice *t, DWORD *s) { (void)t; (void)s; return E_NOTIMPL; }

static IMMDeviceVtbl g_dev_vtbl = { dev_qi, dev_add, dev_rel, dev_act, dev_props, dev_id, dev_state };
static IMMDevice g_dev = { &g_dev_vtbl };

static HRESULT STDMETHODCALLTYPE en_qi(IMMDeviceEnumerator *t, REFIID i, void **p) { (void)t; (void)i; (void)p; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE en_add(IMMDeviceEnumerator *t) { (void)t; return (ULONG)++fw.enum_refs; }
static ULONG STDMETHODCALLTYPE en_rel(IMMDeviceEnumerator *t) { (void)t; return (ULONG)--fw.enum_refs; }
static HRESULT STDMETHODCALLTYPE en_enum(IMMDeviceEnumerator *t, EDataFlow f, DWORD m, IMMDeviceCollection **c) { (void)t; (void)f; (void)m; (void)c; return E_NOTIMPL; }

static HRESULT STDMETHODCALLTYPE en_def(IMMDeviceEnumerator *t, EDataFlow f, ERole r, IMMDevice **d) {
    (void)t; (void)f; (void)r;
    fw.dev_refs++;
    *d = &g_dev;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE en_get(IMMDeviceEnumerator *t, LPCWSTR i, IMMDevice **d) { (void)t; (void)i; (void)d; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE en_reg(IMMDeviceEnumerator *t, IMMNotificationClient *c) { (void)t; (void)c; return E_NOTIMPL; }
static HRESULT STDMETHODCALLTYPE en_unreg(IMMDeviceEnumerator *t, IMMNotificationClient *c) { (void)t; (void)c; return E_NOTIMPL; }

static IMMDeviceEnumeratorVtbl g_en_vtbl = { en_qi, en_add, en_rel, en_enum, en_def, en_get, en_reg, en_unreg };
static IMMDeviceEnumerator g_en = { &g_en_vtbl };

static HRESULT fake_co_create(REFCLSID c, LPUNKNOWN o, DWORD ctx, REFIID i, LPVOID *p) {
    (void)c; (void)o; (void)ctx; (void)i;
    fw.enum_refs++;
    *p = &g_en;
    return S_OK;
}

static int stop_cb(void *opaque) {
    (void)opaque;
    return fw.stopping;
}

static void reset_fake(void) {
    memset(&fw, 0, sizeof(fw));
    fw.co_init_hr = S_OK;
    fw.open_hr = S_OK;
    fw.pad_hr = S_OK;
    fw.get_buf_hr = S_OK;
    fw.dev_frames = 1056u;
    fw.auto_consume = 1;
}

static void assert_com_clean(int32_t expect_uninit) {
    assert(fw.enum_refs == 0 && fw.dev_refs == 0 && fw.client_refs == 0 && fw.render_refs == 0);
    assert(fw.co_uninits == expect_uninit);
}

static void open_sets_autoconvert_and_balances_com(void) {
    reset_fake();
    BymSink *s = bym_sink_open(48000, (BymStop){ stop_cb, NULL }, NULL, 0);
    assert(s != NULL);
    DWORD want = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    assert((fw.init_flags & want) == want && fw.init_rate == 48000u && fw.init_ch == 2u);
    bym_sink_close(s);
    assert_com_clean(1);
}

static void rpc_changed_mode_skips_uninit(void) {
    reset_fake();
    fw.co_init_hr = RPC_E_CHANGED_MODE;
    BymSink *s = bym_sink_open(48000, (BymStop){ stop_cb, NULL }, NULL, 0);
    assert(s != NULL);
    bym_sink_close(s);
    assert_com_clean(0);
}

static void open_failure_returns_null_with_error(void) {
    reset_fake();
    fw.open_hr = AUDCLNT_E_UNSUPPORTED_FORMAT;
    char err[64] = {0};
    assert(bym_sink_open(48000, (BymStop){ stop_cb, NULL }, err, 64) == NULL);
    assert(strstr(err, "WASAPI error") != NULL);
    assert_com_clean(1);
}

static void flush_resets_and_renders_post_flush_audio(void) {
    static float pcm[1024 * 2];
    reset_fake();
    fw.auto_consume = 0;
    fw.pad = 512u;
    BymSink *s = bym_sink_open(48000, (BymStop){ stop_cb, NULL }, NULL, 0);
    assert(s != NULL);
    for (int i = 0; i < 1024 * 2; i++) pcm[i] = 0.25f;
    assert(bym_sink_write(s, pcm, 1024, NULL, 0) == 0);
    bym_sink_flush(s);
    for (int i = 0; i < 1024 * 2; i++) pcm[i] = 0.75f;
    assert(bym_sink_write(s, pcm, 1024, NULL, 0) == 0);
    bym_sink_drain(s);
    assert(fw.resets >= 1 && fw.last_sample == 0.75f && fw.rendered_frames >= 1024);
    bym_sink_close(s);
    assert_com_clean(1);
}

static void drain_completes_without_refilling_silence(void) {
    static float pcm[512 * 2];
    reset_fake();
    fw.auto_consume = 0;
    BymSink *s = bym_sink_open(48000, (BymStop){ stop_cb, NULL }, NULL, 0);
    assert(s != NULL);
    assert(bym_sink_write(s, pcm, 512, NULL, 0) == 0);
    bym_sink_drain(s);
    assert(fw.rendered_frames == 512 && fw.pad == 0u);
    bym_sink_close(s);
    assert_com_clean(1);
}

static void large_write_chunks_cleanly(void) {
    static float pcm[(BYM_RING_FRAMES + 2048) * 2];
    reset_fake();
    BymSink *s = bym_sink_open(48000, (BymStop){ stop_cb, NULL }, NULL, 0);
    assert(s != NULL);
    assert(bym_sink_write(s, pcm, (int32_t)(BYM_RING_FRAMES + 2048u), NULL, 0) == 0);
    bym_sink_drain(s);
    assert(fw.rendered_frames == (int64_t)(BYM_RING_FRAMES + 2048u));
    bym_sink_close(s);
    assert_com_clean(1);
}

static void device_loss_reports_error_on_write(void) {
    static float pcm[512 * 2];
    reset_fake();
    BymSink *s = bym_sink_open(48000, (BymStop){ stop_cb, NULL }, NULL, 0);
    assert(s != NULL);
    fw.pad_hr = AUDCLNT_E_DEVICE_INVALIDATED;
    bym_sink_wake(s);
    Sleep(80);
    char err[64] = {0};
    assert(bym_sink_write(s, pcm, 512, err, 64) < 0);
    assert(strstr(err, "WASAPI error") != NULL);
    bym_sink_close(s);
    assert_com_clean(1);
}

static void hold_stops_and_resumes_client(void) {
    reset_fake();
    BymSink *s = bym_sink_open(48000, (BymStop){ stop_cb, NULL }, NULL, 0);
    assert(s != NULL);
    bym_sink_hold(s, 1);
    Sleep(60);
    assert(fw.stops >= 1);
    int32_t before = fw.starts;
    bym_sink_hold(s, 0);
    Sleep(60);
    assert(fw.starts > before);
    bym_sink_close(s);
    assert_com_clean(1);
}

int main(void) {
    open_sets_autoconvert_and_balances_com();
    rpc_changed_mode_skips_uninit();
    open_failure_returns_null_with_error();
    flush_resets_and_renders_post_flush_audio();
    drain_completes_without_refilling_silence();
    large_write_chunks_cleanly();
    device_loss_reports_error_on_write();
    hold_stops_and_resumes_client();
    printf("sink_windows_test: all 8 tests passed\n");
    return 0;
}
