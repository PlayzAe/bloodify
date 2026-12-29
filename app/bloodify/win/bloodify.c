// What the window toolkit leaves out, on Windows: the media keys and what plays in Windows' own panel, the window's place,
// choosing folders, one program at a time. The same calls as `mac/bloodify.m`. All of it is called on the window's thread
// but bl_wake, bl_visible, bl_browse, bl_step and the pictures.
#ifndef COBJMACROS
#define COBJMACROS
#endif
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <psapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <roapi.h>
#include <winstring.h>
#include <windows.media.h>
#include <windows.storage.streams.h>
#include <SystemMediaTransportControlsInterop.h>
#include <sapi.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wctype.h>

// The same as in `build.sh`; `release.sh` makes sure of it.
#define VERSION "0.2.2"

uint64_t blood_ui_post_event(uint64_t host, uint64_t kind, uint64_t mods, int64_t a, int64_t b);
float blood_ui_ui_scale(uint64_t host);
uint64_t blood_ui_toggle_fullscreen(uint64_t host);
void *ui_win_hwnd_for_host(uint64_t host);
uint64_t vd_sheet_new(uint64_t w, uint64_t h);
void vd_sheet_free(uint64_t t);
void vd_window(void *w);
void vd_fit(void);
void sm_speaker_set_exclusive(int32_t on);

#define LET_GO(x) do { if (x) { (x)->lpVtbl->Release(x); (x) = NULL; } } while (0)

static _Atomic uint64_t g_host = 0;
static _Atomic bool g_visible = true, g_pending = false, g_pulled = false;
static _Atomic bool g_private = false, g_rpc_on = true, g_topmost = false;
static _Atomic bool g_close_to_tray = false, g_quitting = false;
static _Atomic bool g_fs_game = false;
static _Atomic uint64_t g_fs_checked = 0;
static HWND g_window;

// One wake at a time is enough: the window looks at everything when it comes round.
void bl_wake(void) {
    uint64_t h = atomic_load(&g_host);
    if (h && !atomic_exchange(&g_pending, true)) blood_ui_post_event(h, 0x5001, 0, 0, 0);
}
void bl_awake(void) { atomic_store(&g_pending, false); }
void bl_host(uint64_t host) { atomic_store(&g_host, host); }
int32_t bl_visible(void) {
    if (!atomic_load(&g_visible)) return 0;
    // Game-aware auto-throttle: pause GPU visualizer while another fullscreen D3D/Vulkan game has focus.
    uint64_t now = GetTickCount64();
    uint64_t prev = atomic_load_explicit(&g_fs_checked, memory_order_relaxed);
    if (now - prev >= 500 && atomic_compare_exchange_strong(&g_fs_checked, &prev, now)) {
        QUERY_USER_NOTIFICATION_STATE qns = QUNS_ACCEPTS_NOTIFICATIONS;
        bool game = SUCCEEDED(SHQueryUserNotificationState(&qns)) && qns == QUNS_RUNNING_D3D_FULL_SCREEN && GetForegroundWindow() != g_window;
        atomic_store_explicit(&g_fs_game, game, memory_order_relaxed);
    }
    return atomic_load_explicit(&g_fs_game, memory_order_relaxed) ? 0 : 1;
}

static wchar_t *wide(const uint8_t *p, size_t n) {
    int k = n ? MultiByteToWideChar(CP_UTF8, 0, (const char *)p, (int)n, NULL, 0) : 0;
    wchar_t *w = calloc((size_t)k + 1, sizeof *w);
    if (w && k) MultiByteToWideChar(CP_UTF8, 0, (const char *)p, (int)n, w, k);
    return w;
}
static uint64_t give(const wchar_t *s, uint8_t *out, size_t room) {
    int k = WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL);
    if (k <= 1 || (size_t)k > room) return 0; // the 0 at the end needs a place too
    WideCharToMultiByte(CP_UTF8, 0, s, -1, (char *)out, k, NULL, NULL);
    return (uint64_t)k - 1;
}

// ---- what the media keys and the folder panel say, for the window to fetch; they say it on threads of their own

typedef struct { int32_t what; double value; } Said;
static SRWLOCK g_lock = SRWLOCK_INIT;
static Said g_said[64];
static uint32_t g_head, g_tail;
static wchar_t *g_paths[64]; // of the folders chosen, in step with the 40s in `g_said`
static uint32_t g_path_head, g_path_tail;

static void say(int32_t what, double value) {
    AcquireSRWLockExclusive(&g_lock);
    if (g_tail - g_head < 64) g_said[g_tail++ % 64] = (Said){ what, value };
    ReleaseSRWLockExclusive(&g_lock);
    bl_wake();
}
int32_t bl_next(double *value) {
    AcquireSRWLockExclusive(&g_lock);
    Said s = { 0 };
    if (g_head != g_tail) s = g_said[g_head++ % 64];
    ReleaseSRWLockExclusive(&g_lock);
    if (s.what) *value = s.value;
    return s.what;
}
uint64_t bl_path(uint8_t *out, size_t room) {
    AcquireSRWLockExclusive(&g_lock);
    wchar_t *p = g_path_head != g_path_tail ? g_paths[g_path_head++ % 64] : NULL;
    ReleaseSRWLockExclusive(&g_lock);
    uint64_t n = p ? give(p, out, room) : 0;
    CoTaskMemFree(p);
    return n;
}

// The panel runs its own loop until it is closed, so it has a thread of its own: the music's clock goes on meanwhile.
static _Atomic bool g_choosing;
static DWORD WINAPI choose(void *arg) {
    (void)arg;
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    IFileOpenDialog *d = NULL;
    IShellItemArray *all = NULL;
    DWORD n = 0;
    if (SUCCEEDED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) {
        d->lpVtbl->SetOptions(d, FOS_PICKFOLDERS | FOS_ALLOWMULTISELECT | FOS_FORCEFILESYSTEM);
        d->lpVtbl->SetTitle(d, L"Choose folders with songs");
        d->lpVtbl->SetOkButtonLabel(d, L"Add");
        if (SUCCEEDED(d->lpVtbl->Show(d, g_window)) && SUCCEEDED(d->lpVtbl->GetResults(d, &all))) all->lpVtbl->GetCount(all, &n);
    }
    for (DWORD i = 0; i < n; i++) {
        IShellItem *x = NULL;
        wchar_t *p = NULL;
        if (SUCCEEDED(all->lpVtbl->GetItemAt(all, i, &x))) x->lpVtbl->GetDisplayName(x, SIGDN_FILESYSPATH, &p);
        LET_GO(x);
        if (!p) continue;
        AcquireSRWLockExclusive(&g_lock);
        bool room = g_path_tail - g_path_head < 64 && g_tail - g_head < 64;
        if (room) g_paths[g_path_tail++ % 64] = p;
        ReleaseSRWLockExclusive(&g_lock);
        if (room) say(40, 0); else CoTaskMemFree(p);
    }
    LET_GO(all);
    LET_GO(d);
    if (SUCCEEDED(com)) CoUninitialize();
    atomic_store(&g_choosing, false);
    return 0;
}
void bl_folder(void) {
    if (atomic_exchange(&g_choosing, true)) return;
    HANDLE t = CreateThread(NULL, 0, choose, NULL, 0, NULL);
    if (t) CloseHandle(t); else atomic_store(&g_choosing, false);
}

// ---- Windows' own panel of what plays, and the media keys, which reach us through it

typedef __x_ABI_CWindows_CMedia_CISystemMediaTransportControls Controls;
typedef __x_ABI_CWindows_CMedia_CISystemMediaTransportControlsDisplayUpdater Panel;
typedef __x_ABI_CWindows_CMedia_CIMusicDisplayProperties Music;
typedef __x_ABI_CWindows_CMedia_CIMusicDisplayProperties2 Music2;
typedef __x_ABI_CWindows_CMedia_CISystemMediaTransportControlsButtonPressedEventArgs Pressed;
typedef __x_ABI_CWindows_CStorage_CStreams_CIRandomAccessStream Stream;
typedef __x_ABI_CWindows_CStorage_CStreams_CIRandomAccessStreamReference Picture;
typedef __x_ABI_CWindows_CStorage_CStreams_CIRandomAccessStreamReferenceStatics Pictures;
typedef __FITypedEventHandler_2_Windows__CMedia__CSystemMediaTransportControls_Windows__CMedia__CSystemMediaTransportControlsButtonPressedEventArgs Handler;
typedef __FITypedEventHandler_2_Windows__CMedia__CSystemMediaTransportControls_Windows__CMedia__CSystemMediaTransportControlsButtonPressedEventArgsVtbl HandlerTable;

static const GUID id_controls = { 0x99fa3ff4, 0x1742, 0x42a6, { 0x90, 0x2e, 0x08, 0x7d, 0x41, 0xf9, 0x65, 0xec } };
static const GUID id_interop = { 0xddb0472d, 0xc911, 0x4a1f, { 0x86, 0xd9, 0xdc, 0x3d, 0x71, 0xa9, 0x5f, 0x5a } };
static const GUID id_handler = { 0x0557e996, 0x7b23, 0x5bae, { 0xaa, 0x81, 0xea, 0x0d, 0x67, 0x11, 0x43, 0xa4 } };
static const GUID id_music2 = { 0x00368462, 0x97d3, 0x44b9, { 0xb0, 0x0f, 0x00, 0x8a, 0xfc, 0xef, 0xaf, 0x18 } };
static const GUID id_stream = { 0x905a0fe1, 0xbc53, 0x11df, { 0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda } };
static const GUID id_pictures = { 0x857309dc, 0x3fbf, 0x4e7d, { 0x98, 0x6f, 0xef, 0x3b, 0x1a, 0x07, 0xa9, 0x64 } };
static const GUID id_agile = { 0x94ea2b94, 0xe9cc, 0x49e0, { 0xc0, 0xff, 0xee, 0x64, 0xca, 0x8f, 0x5b, 0x90 } };
STDAPI CreateRandomAccessStreamOverStream(IStream *stream, int options, REFIID riid, void **ppv);

// The toolkit asks for this one, and the libraries of older Windows SDKs don't have it.
__declspec(selectany) extern const GUID IID_IDXGIFactory6 = { 0xc1b6694f, 0xff09, 0x44a9, { 0xb0, 0x3c, 0x77, 0x90, 0x0a, 0x0a, 0x1d, 0x17 } };

static Controls *g_controls;
static IStream *g_art;

static HRESULT STDMETHODCALLTYPE handler_ask(Handler *h, REFIID id, void **out) {
    bool ours = IsEqualGUID(id, &IID_IUnknown) || IsEqualGUID(id, &id_handler) || IsEqualGUID(id, &id_agile);
    *out = ours ? h : NULL;
    return ours ? S_OK : E_NOINTERFACE;
}
// It lives as long as the program.
static ULONG STDMETHODCALLTYPE handler_count(Handler *h) { (void)h; return 1; }
static HRESULT STDMETHODCALLTYPE handler_go(Handler *h, Controls *c, Pressed *p) {
    (void)h; (void)c;
    enum __x_ABI_CWindows_CMedia_CSystemMediaTransportControlsButton b;
    if (FAILED(p->lpVtbl->get_Button(p, &b))) return S_OK;
    switch (b) {
    case SystemMediaTransportControlsButton_Play: say(4, 0); break;
    case SystemMediaTransportControlsButton_Pause: case SystemMediaTransportControlsButton_Stop: say(5, 0); break;
    case SystemMediaTransportControlsButton_Next: say(2, 0); break;
    case SystemMediaTransportControlsButton_Previous: say(3, 0); break;
    default: break;
    }
    return S_OK;
}
static HandlerTable g_table = { handler_ask, handler_count, handler_count, handler_go };
static Handler g_handler = { &g_table };

static HRESULT factory(const wchar_t *name, const GUID *id, void **out) {
    HSTRING_HEADER room;
    HSTRING s;
    HRESULT e = WindowsCreateStringReference(name, (UINT32)wcslen(name), &room, &s);
    return FAILED(e) ? e : RoGetActivationFactory(s, id, out);
}
static void take_media_keys(void) {
    RoInitialize(RO_INIT_SINGLETHREADED); // the toolkit may have done it already
    ISystemMediaTransportControlsInterop *i = NULL;
    if (SUCCEEDED(factory(L"Windows.Media.SystemMediaTransportControls", &id_interop, (void **)&i))) i->lpVtbl->GetForWindow(i, g_window, &id_controls, (void **)&g_controls);
    LET_GO(i);
    if (!g_controls) return;
    EventRegistrationToken t;
    g_controls->lpVtbl->put_IsPlayEnabled(g_controls, TRUE);
    g_controls->lpVtbl->put_IsPauseEnabled(g_controls, TRUE);
    g_controls->lpVtbl->put_IsNextEnabled(g_controls, TRUE);
    g_controls->lpVtbl->put_IsPreviousEnabled(g_controls, TRUE);
    g_controls->lpVtbl->put_IsEnabled(g_controls, FALSE);
    g_controls->lpVtbl->add_ButtonPressed(g_controls, &g_handler, &t);
}

typedef HRESULT(STDMETHODCALLTYPE *Put)(void *, HSTRING);
static void put(void *m, Put f, const uint8_t *p, size_t n) {
    wchar_t *w = wide(p, n);
    HSTRING s = NULL;
    if (w && SUCCEEDED(WindowsCreateString(w, (UINT32)wcslen(w), &s))) f(m, s);
    WindowsDeleteString(s);
    free(w);
}
static void put_art(Panel *p) {
    Pictures *all = NULL;
    Stream *s = NULL;
    Picture *made = NULL;
    if (g_art && SUCCEEDED(factory(L"Windows.Storage.Streams.RandomAccessStreamReference", &id_pictures, (void **)&all)) &&
        SUCCEEDED(CreateRandomAccessStreamOverStream(g_art, 0, &id_stream, (void **)&s))) all->lpVtbl->CreateFromStream(all, s, &made);
    p->lpVtbl->put_Thumbnail(p, made);
    LET_GO(made);
    LET_GO(s);
    LET_GO(all);
}
// ---- Windows taskbar buttons + progress, system tray, dark titlebar, Discord RPC, OBS bridge, SAPI voice

#define WM_TRAY (WM_APP + 0x42)
#define TRAY_UID 0xB100
#define THUMB_PREV 9001
#define THUMB_PLAY 9002
#define THUMB_NEXT 9003
#define CMD_TRAY_PLAY 9101
#define CMD_TRAY_NEXT 9102
#define CMD_TRAY_PREV 9103
#define CMD_TRAY_VIS 9104
#define CMD_TRAY_TOP 9105
#define CMD_TRAY_RPC 9106
#define CMD_TRAY_PRIV 9107
#define CMD_TRAY_SHOW 9108
#define CMD_TRAY_QUIT 9109
#define CMD_TRAY_MIN  9110
#define CMD_TRAY_CLOSE_TRAY 9111
#define CMD_TRAY_MINI 9112
#define MINI_TIMER 0xB100F
#define HK_NEXT 8001
#define HK_PREV 8002
#define HK_VOLUP 8003
#define HK_VOLDN 8004
#define HK_LIKE 8005
#define HK_VIS 8006
#define HK_PLAY 8007
#define HK_TOP 8008

static UINT g_tb_msg = 0;
static ITaskbarList3 *g_taskbar = NULL;
static HIMAGELIST g_tb_icons = NULL;
static bool g_tb_added = false;
static bool g_tray_added = false;
static HICON g_tray_icon = NULL;
static _Atomic int32_t g_last_state = 0;

static SRWLOCK g_now_lock = SRWLOCK_INIT;
static char g_now_name[256], g_now_by[256], g_now_album[256];
static double g_now_len = 0, g_now_at = 0;
static int32_t g_now_state = 0;
static uint64_t g_now_rev = 0;
static HANDLE g_rpc_ev = NULL;
static HANDLE g_rpc_thread = NULL;
static _Atomic bool g_rpc_stop = false;
static _Atomic bool g_speaking = false;
static HWND g_mini = NULL;
static uint8_t *g_mini_bgra = NULL;
static uint32_t g_mini_side = 0;
static uint64_t g_now_tick_ms = 0;
void bl_miniplayer(void);

static void json_escape(char *dst, size_t cap, const char *src) {
    size_t w = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p && w + 7 < cap; ) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') { dst[w++] = '\\'; dst[w++] = (char)c; p++; }
        else if (c == '\n') { dst[w++] = '\\'; dst[w++] = 'n'; p++; }
        else if (c == '\r') { dst[w++] = '\\'; dst[w++] = 'r'; p++; }
        else if (c == '\t') { dst[w++] = '\\'; dst[w++] = 't'; p++; }
        else if (c < 0x20) { int n = snprintf(dst + w, cap - w, "\\u%04x", c); if (n > 0 && w + (size_t)n < cap) w += (size_t)n; p++; }
        else if (c >= 0x80) {
            size_t seq = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1;
            size_t avail = 1;
            while (avail < seq && (p[avail] & 0xC0) == 0x80) avail++;
            if (w + avail + 1 >= cap) break;
            memcpy(dst + w, p, avail);
            w += avail;
            p += avail;
        } else { dst[w++] = (char)c; p++; }
    }
    dst[w] = 0;
}

static bool app_file(const wchar_t *name, wchar_t *out, size_t room) {
    wchar_t home[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", home, MAX_PATH);
    return n && n < MAX_PATH && _snwprintf_s(out, room, _TRUNCATE, L"%ls\\Bloodify\\%ls", home, name) > 0;
}

static void write_atomic_utf8(const wchar_t *name, const char *text) {
    wchar_t dst[MAX_PATH + 48], tmp[MAX_PATH + 64];
    if (!app_file(name, dst, MAX_PATH + 48) || _snwprintf_s(tmp, MAX_PATH + 64, _TRUNCATE, L"%ls.%lu.tmp", dst, (unsigned long)GetCurrentProcessId()) <= 0) return;
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(f, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        CloseHandle(f);
        return;
    }
    DWORD wrote = 0;
    size_t len = strlen(text);
    BOOL ok = (len == 0) || (WriteFile(f, text, (DWORD)len, &wrote, NULL) && wrote == (DWORD)len);
    CloseHandle(f);
    if (ok) MoveFileExW(tmp, dst, MOVEFILE_REPLACE_EXISTING);
    else DeleteFileW(tmp);
}

static void write_obs_files(const char *name, const char *by, const char *album, double len, double at, int32_t state) {
    if (atomic_load(&g_private) || state == 0 || !name[0]) {
        write_atomic_utf8(L"now_playing.txt", "");
        write_atomic_utf8(L"now_playing.json", "{\"playing\":false,\"state\":\"stopped\",\"title\":\"\",\"artist\":\"\",\"album\":\"\"}");
        return;
    }
    char txt[600];
    snprintf(txt, sizeof txt, by[0] ? "%s - %s" : "%s", name, by);
    write_atomic_utf8(L"now_playing.txt", txt);
    char en[520], eb[520], ea[520], js[2048];
    json_escape(en, sizeof en, name);
    json_escape(eb, sizeof eb, by);
    json_escape(ea, sizeof ea, album);
    int jn = snprintf(js, sizeof js,
        "{\"playing\":%s,\"state\":\"%s\",\"title\":\"%s\",\"artist\":\"%s\",\"album\":\"%s\",\"length\":%.2f,\"position\":%.2f}",
        state == 1 ? "true" : "false", state == 1 ? "playing" : "paused", en, eb, ea, len, at);
    if (jn > 0 && (size_t)jn < sizeof js) write_atomic_utf8(L"now_playing.json", js);
}

static bool rpc_send(HANDLE pipe, uint32_t op, const char *json) {
    uint32_t hdr[2] = { op, (uint32_t)strlen(json) };
    DWORD wrote = 0;
    if (!WriteFile(pipe, hdr, sizeof hdr, &wrote, NULL) || wrote != sizeof hdr) return false;
    if (hdr[1] && (!WriteFile(pipe, json, hdr[1], &wrote, NULL) || wrote != hdr[1])) return false;
    return true;
}

static bool rpc_drain(HANDLE pipe) {
    DWORD avail = 0;
    char dump[1024];
    for (int iter = 0; iter < 64 && PeekNamedPipe(pipe, NULL, 0, NULL, &avail, NULL) && avail > 0; iter++) {
        DWORD got = 0;
        if (!ReadFile(pipe, dump, avail < sizeof dump ? avail : (DWORD)sizeof dump, &got, NULL) || !got) return false;
    }
    if (PeekNamedPipe(pipe, NULL, 0, NULL, &avail, NULL) && avail > 0) return false;
    return true;
}

static bool is_valid_discord_id(const char *s, size_t n) {
    if (n < 16 || n > 24) return false;
    for (size_t i = 0; i < n; i++) if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

static HANDLE rpc_connect(const char *client_id) {
    wchar_t path[48];
    for (int i = 0; i < 10; i++) {
        _snwprintf_s(path, 48, _TRUNCATE, L"\\\\.\\pipe\\discord-ipc-%d", i);
        HANDLE p = CreateFileW(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (p == INVALID_HANDLE_VALUE) continue;
        char hs[160], eid[80];
        json_escape(eid, sizeof eid, client_id);
        snprintf(hs, sizeof hs, "{\"v\":1,\"client_id\":\"%s\"}", eid);
        if (rpc_send(p, 0, hs)) {
            Sleep(40);
            if (rpc_drain(p)) return p;
        }
        CloseHandle(p);
    }
    return INVALID_HANDLE_VALUE;
}

// Discord shows only programs it knows. Until Bloodify has an ID of its own there, everybody brings theirs.
static bool load_discord_id(char *out, size_t cap) {
    DWORD n = GetEnvironmentVariableA("BLOODIFY_DISCORD_CLIENT_ID", out, (DWORD)cap);
    if (n > 0 && n < cap && is_valid_discord_id(out, (size_t)n)) return true;
    wchar_t path[MAX_PATH + 48];
    if (app_file(L"discord_id.txt", path, MAX_PATH + 48)) {
        HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            DWORD r = 0;
            if (ReadFile(f, out, (DWORD)(cap - 1), &r, NULL) && r > 0) {
                out[r] = 0;
                while (r > 0 && (out[r - 1] == '\r' || out[r - 1] == '\n' || out[r - 1] == ' ')) out[--r] = 0;
                CloseHandle(f);
                if (is_valid_discord_id(out, (size_t)r)) return true;
            } else CloseHandle(f);
        }
    }
    return false;
}

static DWORD WINAPI discord_worker(void *arg) {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    uint64_t sent_rev = 0;
    uint32_t nonce = 1;
    const char *client_id = arg;
    while (!atomic_load(&g_rpc_stop)) {
        bool want = atomic_load(&g_rpc_on) && !atomic_load(&g_private);
        char name[256], by[256], album[256];
        double len = 0, at = 0;
        int32_t st = 0;
        uint64_t rev = 0;
        AcquireSRWLockShared(&g_now_lock);
        memcpy(name, g_now_name, sizeof name);
        memcpy(by, g_now_by, sizeof by);
        memcpy(album, g_now_album, sizeof album);
        len = g_now_len; at = g_now_at; st = g_now_state; rev = g_now_rev;
        ReleaseSRWLockShared(&g_now_lock);

        if (!want || st != 1 || !name[0]) {
            if (pipe != INVALID_HANDLE_VALUE && sent_rev != rev) {
                char clr[160];
                snprintf(clr, sizeof clr, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":%lu,\"activity\":null},\"nonce\":\"%u\"}", (unsigned long)GetCurrentProcessId(), nonce++);
                if (!rpc_send(pipe, 1, clr) || !rpc_drain(pipe)) { CloseHandle(pipe); pipe = INVALID_HANDLE_VALUE; }
                sent_rev = rev;
            }
        } else if (rev != sent_rev) {
            if (pipe == INVALID_HANDLE_VALUE) pipe = rpc_connect(client_id);
            if (pipe != INVALID_HANDLE_VALUE) {
                char en[520], es[520], state_buf[300], payload[2048];
                if (by[0] && album[0]) snprintf(state_buf, sizeof state_buf, "%s - %s", by, album);
                else if (by[0]) snprintf(state_buf, sizeof state_buf, "%s", by);
                else snprintf(state_buf, sizeof state_buf, "Bloodify");
                json_escape(en, sizeof en, name);
                json_escape(es, sizeof es, state_buf);
                long long now_s = (long long)time(NULL);
                long long start_s = now_s - (long long)(at > 0 ? at : 0);
                long long end_s = len > 1.0 ? start_s + (long long)len : 0;
                int pn = 0;
                if (end_s > start_s) {
                    pn = snprintf(payload, sizeof payload,
                        "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":%lu,\"activity\":{\"type\":2,\"details\":\"%s\",\"state\":\"%s\",\"timestamps\":{\"start\":%lld,\"end\":%lld}}},\"nonce\":\"%u\"}",
                        (unsigned long)GetCurrentProcessId(), en, es, start_s, end_s, nonce++);
                } else {
                    pn = snprintf(payload, sizeof payload,
                        "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":%lu,\"activity\":{\"type\":2,\"details\":\"%s\",\"state\":\"%s\",\"timestamps\":{\"start\":%lld}}},\"nonce\":\"%u\"}",
                        (unsigned long)GetCurrentProcessId(), en, es, start_s, nonce++);
                }
                if (pn > 0 && (size_t)pn < sizeof payload && rpc_send(pipe, 1, payload) && rpc_drain(pipe)) {
                    sent_rev = rev;
                } else if (pn > 0 && (size_t)pn < sizeof payload) {
                    CloseHandle(pipe);
                    pipe = INVALID_HANDLE_VALUE;
                }
            }
        }
        WaitForSingleObject(g_rpc_ev, 15000);
    }
    if (pipe != INVALID_HANDLE_VALUE) {
        char clr[160];
        snprintf(clr, sizeof clr, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":%lu,\"activity\":null},\"nonce\":\"%u\"}", (unsigned long)GetCurrentProcessId(), nonce++);
        rpc_send(pipe, 1, clr);
        CloseHandle(pipe);
    }
    return 0;
}

static bool taskbar_is_light(void) {
    DWORD val = 0, sz = sizeof val;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, NULL, &val, &sz) == ERROR_SUCCESS) return val != 0;
    return false;
}

static HICON make_tb_icon(int kind, int side, bool light) {
    BITMAPV5HEADER bi = { .bV5Size = sizeof bi, .bV5Width = side, .bV5Height = -side, .bV5Planes = 1, .bV5BitCount = 32, .bV5Compression = BI_BITFIELDS,
        .bV5RedMask = 0x00FF0000, .bV5GreenMask = 0x0000FF00, .bV5BlueMask = 0x000000FF, .bV5AlphaMask = 0xFF000000 };
    void *bits = NULL;
    HDC scr = GetDC(NULL);
    HBITMAP color = CreateDIBSection(scr, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HBITMAP mask = CreateBitmap(side, side, 1, 1, NULL);
    if (!color || !mask || !bits) {
        if (color) DeleteObject(color);
        if (mask) DeleteObject(mask);
        ReleaseDC(NULL, scr);
        return NULL;
    }
    memset(bits, 0, (size_t)side * (size_t)side * 4);
    HDC dc = CreateCompatibleDC(scr);
    HGDIOBJ old_bmp = SelectObject(dc, color);
    COLORREF fg = light ? RGB(24, 24, 24) : RGB(245, 245, 245);
    HBRUSH br = CreateSolidBrush(fg);
    HPEN pen = CreatePen(PS_SOLID, 1, fg);
    HGDIOBJ old_br = SelectObject(dc, br), old_pen = SelectObject(dc, pen);
    int p = side / 5, mid = side / 2;
    if (kind == 0) { // Previous
        Rectangle(dc, p, p, p + side / 8 + 1, side - p);
        POINT tri[3] = { { p + side / 8 + 1, mid }, { side - p, p }, { side - p, side - p } };
        Polygon(dc, tri, 3);
    } else if (kind == 1) { // Play
        POINT tri[3] = { { p + 2, p }, { side - p, mid }, { p + 2, side - p } };
        Polygon(dc, tri, 3);
    } else if (kind == 2) { // Pause
        int w = side / 5;
        Rectangle(dc, p + 1, p, p + 1 + w, side - p);
        Rectangle(dc, side - p - 1 - w, p, side - p - 1, side - p);
    } else { // Next
        POINT tri[3] = { { p, p }, { side - p - side / 8 - 1, mid }, { p, side - p } };
        Polygon(dc, tri, 3);
        Rectangle(dc, side - p - side / 8 - 1, p, side - p, side - p);
    }
    SelectObject(dc, old_br); SelectObject(dc, old_pen); SelectObject(dc, old_bmp);
    DeleteObject(br); DeleteObject(pen); DeleteDC(dc); ReleaseDC(NULL, scr);
    // Mark drawn pixels opaque in the alpha channel.
    uint32_t *px = (uint32_t *)bits;
    for (int i = 0; i < side * side; i++) if (px[i] & 0x00FFFFFFu) px[i] |= 0xFF000000u;
    ICONINFO ii = { .fIcon = TRUE, .hbmMask = mask, .hbmColor = color };
    HICON ico = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return ico;
}

static void build_tb_icons(void) {
    if (!g_window || !g_taskbar) return;
    int side = GetSystemMetricsForDpi(SM_CXSMICON, GetDpiForWindow(g_window));
    if (side < 16) side = 16;
    HIMAGELIST list = ImageList_Create(side, side, ILC_COLOR32 | ILC_MASK, 4, 0);
    if (!list) return;
    bool light = taskbar_is_light();
    for (int k = 0; k < 4; k++) {
        HICON ic = make_tb_icon(k, side, light);
        if (ic) { ImageList_AddIcon(list, ic); DestroyIcon(ic); }
    }
    if (SUCCEEDED(g_taskbar->lpVtbl->ThumbBarSetImageList(g_taskbar, g_window, list))) {
        if (g_tb_icons) ImageList_Destroy(g_tb_icons);
        g_tb_icons = list;
    } else ImageList_Destroy(list);
}

static void sync_tb_buttons(int32_t state) {
    if (!g_window || !g_taskbar || !g_tb_added) return;
    bool playing = state == 1;
    THUMBBUTTON btn = { .dwMask = THB_BITMAP | THB_TOOLTIP | THB_FLAGS, .iId = THUMB_PLAY, .iBitmap = playing ? 2 : 1, .dwFlags = THBF_ENABLED };
    wcscpy_s(btn.szTip, ARRAYSIZE(btn.szTip), playing ? L"Pause" : L"Play");
    g_taskbar->lpVtbl->ThumbBarUpdateButtons(g_taskbar, g_window, 1, &btn);
}

static void init_taskbar(void) {
    if (!g_window) return;
    if (!g_taskbar && FAILED(CoCreateInstance(&CLSID_TaskbarList, NULL, CLSCTX_INPROC_SERVER, &IID_ITaskbarList3, (void **)&g_taskbar))) return;
    if (FAILED(g_taskbar->lpVtbl->HrInit(g_taskbar))) { LET_GO(g_taskbar); return; }
    build_tb_icons();
    if (!g_tb_added) {
        THUMBBUTTON btns[3] = {
            { .dwMask = THB_BITMAP | THB_TOOLTIP | THB_FLAGS, .iId = THUMB_PREV, .iBitmap = 0, .dwFlags = THBF_ENABLED },
            { .dwMask = THB_BITMAP | THB_TOOLTIP | THB_FLAGS, .iId = THUMB_PLAY, .iBitmap = 1, .dwFlags = THBF_ENABLED },
            { .dwMask = THB_BITMAP | THB_TOOLTIP | THB_FLAGS, .iId = THUMB_NEXT, .iBitmap = 3, .dwFlags = THBF_ENABLED },
        };
        wcscpy_s(btns[0].szTip, ARRAYSIZE(btns[0].szTip), L"Previous");
        wcscpy_s(btns[1].szTip, ARRAYSIZE(btns[1].szTip), L"Play");
        wcscpy_s(btns[2].szTip, ARRAYSIZE(btns[2].szTip), L"Next");
        if (SUCCEEDED(g_taskbar->lpVtbl->ThumbBarAddButtons(g_taskbar, g_window, 3, btns))) g_tb_added = true;
    }
    sync_tb_buttons(atomic_load(&g_last_state));
}

static void apply_dark_titlebar(HWND w) {
    HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dwm) return;
    HRESULT(WINAPI *set_attr)(HWND, DWORD, LPCVOID, DWORD) = (void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (set_attr) {
        BOOL dark = TRUE;
        if (FAILED(set_attr(w, 20, &dark, sizeof dark))) set_attr(w, 19, &dark, sizeof dark);
        COLORREF caption = RGB(0x0e, 0x0a, 0x0b);
        set_attr(w, 35, &caption, sizeof caption);
    }
    FreeLibrary(dwm);
}

static void update_tray_tip(const wchar_t *tip) {
    if (!g_window || !g_tray_added) return;
    NOTIFYICONDATAW nid = { .cbSize = sizeof nid, .hWnd = g_window, .uID = TRAY_UID, .uFlags = NIF_TIP };
    wcsncpy_s(nid.szTip, ARRAYSIZE(nid.szTip), tip, _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void init_tray(HICON icon) {
    if (!g_window || g_tray_added) return;
    NOTIFYICONDATAW nid = { .cbSize = sizeof nid, .hWnd = g_window, .uID = TRAY_UID, .uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP, .uCallbackMessage = WM_TRAY, .hIcon = icon };
    wcscpy_s(nid.szTip, ARRAYSIZE(nid.szTip), L"Bloodify");
    g_tray_added = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}

static void remove_tray(void) {
    if (!g_tray_added) return;
    NOTIFYICONDATAW nid = { .cbSize = sizeof nid, .hWnd = g_window, .uID = TRAY_UID };
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_tray_added = false;
}

static void toggle_topmost(void) {
    if (!g_window) return;
    bool on = !atomic_load(&g_topmost);
    atomic_store(&g_topmost, on);
    SetWindowPos(g_window, on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

static void show_tray_menu(HWND w) {
    HMENU m = CreatePopupMenu();
    if (!m) return;
    bool shown = IsWindowVisible(w) && !IsIconic(w);
    AppendMenuW(m, MF_STRING, shown ? CMD_TRAY_MIN : CMD_TRAY_SHOW, shown ? L"Minimize to Tray" : L"Show Bloodify");
    AppendMenuW(m, MF_STRING, CMD_TRAY_MINI, g_mini ? L"Close Miniplayer" : L"Open Miniplayer");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CMD_TRAY_PLAY, atomic_load(&g_last_state) == 1 ? L"Pause" : L"Play");
    AppendMenuW(m, MF_STRING, CMD_TRAY_NEXT, L"Next song");
    AppendMenuW(m, MF_STRING, CMD_TRAY_PREV, L"Previous song");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CMD_TRAY_VIS, L"Visualizer");
    AppendMenuW(m, MF_STRING | (atomic_load(&g_topmost) ? MF_CHECKED : 0), CMD_TRAY_TOP, L"Always on top");
    if (g_rpc_thread) AppendMenuW(m, MF_STRING | (atomic_load(&g_rpc_on) ? MF_CHECKED : 0), CMD_TRAY_RPC, L"Discord Rich Presence");
    AppendMenuW(m, MF_STRING | (atomic_load(&g_private) ? MF_CHECKED : 0), CMD_TRAY_PRIV, L"Private Session");
    AppendMenuW(m, MF_STRING | (atomic_load(&g_close_to_tray) ? MF_CHECKED : 0), CMD_TRAY_CLOSE_TRAY, L"Close button minimizes to tray");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CMD_TRAY_QUIT, L"Exit");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(w);
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, w, NULL);
    PostMessageW(w, WM_NULL, 0, 0);
    DestroyMenu(m);
    switch (cmd) {
    case CMD_TRAY_PLAY: say(1, 0); break;
    case CMD_TRAY_NEXT: say(2, 0); break;
    case CMD_TRAY_PREV: say(3, 0); break;
    case CMD_TRAY_VIS: ShowWindow(w, SW_RESTORE); SetForegroundWindow(w); say(30, 0); break;
    case CMD_TRAY_TOP: toggle_topmost(); break;
    case CMD_TRAY_RPC:
        atomic_store(&g_rpc_on, !atomic_load(&g_rpc_on));
        AcquireSRWLockExclusive(&g_now_lock); g_now_rev++; ReleaseSRWLockExclusive(&g_now_lock);
        if (g_rpc_ev) SetEvent(g_rpc_ev);
        break;
    case CMD_TRAY_PRIV: say(44, 0); break;
    case CMD_TRAY_CLOSE_TRAY: atomic_store(&g_close_to_tray, !atomic_load(&g_close_to_tray)); break;
    case CMD_TRAY_MINI: bl_miniplayer(); break;
    case CMD_TRAY_MIN: ShowWindow(w, SW_HIDE); atomic_store(&g_visible, false); bl_wake(); break;
    case CMD_TRAY_SHOW: ShowWindow(w, IsIconic(w) ? SW_RESTORE : SW_SHOW); atomic_store(&g_visible, true); SetForegroundWindow(w); bl_wake(); break;
    case CMD_TRAY_QUIT: atomic_store(&g_quitting, true); say(45, 0); break;
    default: break;
    }
}

// ---- Floating Always-on-Top Miniplayer (independent of main window visibility; closing it never exits Bloodify)

static void fmt_clock_w(double sec, wchar_t *out, size_t cap) {
    if (sec < 0.0 || isnan(sec)) sec = 0.0;
    unsigned long s = (unsigned long)sec;
    _snwprintf_s(out, cap, _TRUNCATE, L"%lu:%02lu", s / 60ul, s % 60ul);
}

static LRESULT CALLBACK mini_proc(HWND w, UINT m, WPARAM a, LPARAM b) {
    switch (m) {
    case WM_NCHITTEST: {
        POINT pt = { GET_X_LPARAM(b), GET_Y_LPARAM(b) };
        ScreenToClient(w, &pt);
        // Top header bar (except close X on top-right) drags the miniplayer smoothly.
        if (pt.y < 30 && pt.x < 268) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_LBUTTONDBLCLK:
        if (g_window) {
            ShowWindow(g_window, IsIconic(g_window) ? SW_RESTORE : SW_SHOW);
            atomic_store(&g_visible, true);
            SetForegroundWindow(g_window);
            bl_wake();
        }
        return 0;
    case WM_LBUTTONUP: {
        int x = GET_X_LPARAM(b), y = GET_Y_LPARAM(b);
        if (y < 30 && x >= 268) { DestroyWindow(w); return 0; } // X closes ONLY miniplayer
        if (y >= 268 && y <= 316) {
            if (x >= 44 && x < 96) { say(3, 0); return 0; }   // Previous
            if (x >= 118 && x <= 182) { say(1, 0); return 0; } // Play / Pause
            if (x > 204 && x <= 256) { say(2, 0); return 0; }  // Next
            if (x > 258 && x <= 294) { say(11, 0); return 0; } // Like
        }
        return 0;
    }
    case WM_TIMER:
        if (a == MINI_TIMER) InvalidateRect(w, NULL, FALSE);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(w, &ps);
        RECT rc;
        GetClientRect(w, &rc);
        HDC dc = CreateCompatibleDC(hdc);
        HBITMAP bmp = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
        HGDIOBJ old_b = SelectObject(dc, bmp);

        HBRUSH bg = CreateSolidBrush(RGB(16, 12, 14));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);

        // Border
        HPEN bp = CreatePen(PS_SOLID, 1, RGB(46, 36, 40));
        HGDIOBJ obp = SelectObject(dc, bp), obr = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Rectangle(dc, 0, 0, rc.right, rc.bottom);
        SelectObject(dc, obp); SelectObject(dc, obr); DeleteObject(bp);

        // Snapshot current track state
        char cn[256], cb[256];
        double len = 0, at = 0;
        int32_t st = 0;
        uint64_t tick = 0;
        AcquireSRWLockShared(&g_now_lock);
        memcpy(cn, g_now_name, sizeof cn);
        memcpy(cb, g_now_by, sizeof cb);
        len = g_now_len; at = g_now_at; st = g_now_state; tick = g_now_tick_ms;
        ReleaseSRWLockShared(&g_now_lock);
        if (st == 1 && tick > 0) {
            double elapsed = (double)(GetTickCount64() - tick) / 1000.0;
            if (elapsed > 0.0 && elapsed < 3600.0) at += elapsed;
            if (len > 0.0 && at > len) at = len;
        }

        // Top grip dots + close X
        HBRUSH grip = CreateSolidBrush(RGB(130, 118, 122));
        for (int gx = 0; gx < 3; gx++) {
            RECT d1 = { 138 + gx * 8, 10, 141 + gx * 8, 13 }, d2 = { 138 + gx * 8, 16, 141 + gx * 8, 19 };
            FillRect(dc, &d1, grip); FillRect(dc, &d2, grip);
        }
        DeleteObject(grip);
        HPEN xp = CreatePen(PS_SOLID, 2, RGB(210, 198, 202));
        HGDIOBJ oxp = SelectObject(dc, xp);
        MoveToEx(dc, 276, 10, NULL); LineTo(dc, 286, 20);
        MoveToEx(dc, 286, 10, NULL); LineTo(dc, 276, 20);
        SelectObject(dc, oxp); DeleteObject(xp);

        // Album art (196x196 centered) — draw under shared lock so `bl_art` cannot free the buffer mid-blit.
        RECT art_r = { 52, 32, 248, 228 };
        AcquireSRWLockShared(&g_now_lock);
        if (g_mini_bgra && g_mini_side > 0) {
            BITMAPINFO bi = { .bmiHeader = { .biSize = sizeof(BITMAPINFOHEADER), .biWidth = (LONG)g_mini_side, .biHeight = -(LONG)g_mini_side, .biPlanes = 1, .biBitCount = 32, .biCompression = BI_RGB } };
            SetStretchBltMode(dc, HALFTONE);
            StretchDIBits(dc, art_r.left, art_r.top, art_r.right - art_r.left, art_r.bottom - art_r.top, 0, 0, (int)g_mini_side, (int)g_mini_side, g_mini_bgra, &bi, DIB_RGB_COLORS, SRCCOPY);
        } else {
            HBRUSH ph = CreateSolidBrush(RGB(34, 24, 28));
            FillRect(dc, &art_r, ph);
            DeleteObject(ph);
        }
        ReleaseSRWLockShared(&g_now_lock);

        // Progress bar + timestamps
        RECT bar_bg = { 18, 250, 282, 254 };
        HBRUSH bbg = CreateSolidBrush(RGB(52, 42, 46));
        FillRect(dc, &bar_bg, bbg); DeleteObject(bbg);
        if (len > 0.1) {
            double frac = at / len;
            if (frac < 0.0) frac = 0.0;
            if (frac > 1.0) frac = 1.0;
            RECT bar_fg = { 18, 250, 18 + (int)(264.0 * frac), 254 };
            HBRUSH bfg = CreateSolidBrush(RGB(224, 18, 47));
            FillRect(dc, &bar_fg, bfg); DeleteObject(bfg);
        }

        SetBkMode(dc, TRANSPARENT);
        HFONT f_sm = CreateFontW(-11, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HFONT f_title = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HFONT f_sub = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        HGDIOBJ of = SelectObject(dc, f_sm);
        SetTextColor(dc, RGB(165, 152, 156));
        wchar_t t_at[24], t_len[24];
        fmt_clock_w(at, t_at, 24); fmt_clock_w(len, t_len, 24);
        RECT rt1 = { 18, 234, 90, 248 }, rt2 = { 210, 234, 282, 248 };
        DrawTextW(dc, t_at, -1, &rt1, DT_LEFT | DT_SINGLELINE);
        DrawTextW(dc, t_len, -1, &rt2, DT_RIGHT | DT_SINGLELINE);

        // Transport controls (Prev, Play/Pause circle, Next, Like)
        HBRUSH wbr = CreateSolidBrush(RGB(246, 240, 240));
        HBRUSH dbr = CreateSolidBrush(RGB(18, 12, 14));
        HPEN wp = CreatePen(PS_SOLID, 1, RGB(246, 240, 240));
        HGDIOBJ o1 = SelectObject(dc, wbr), o2 = SelectObject(dc, wp);
        // Prev (centered at x=76, y=288)
        Rectangle(dc, 68, 281, 71, 295);
        POINT ptri[3] = { { 83, 281 }, { 72, 288 }, { 83, 295 } };
        Polygon(dc, ptri, 3);
        // Play/Pause circle (centered at x=150, y=288, r=19)
        Ellipse(dc, 131, 269, 169, 307);
        SelectObject(dc, dbr);
        HPEN dp = CreatePen(PS_SOLID, 1, RGB(18, 12, 14));
        SelectObject(dc, dp);
        if (st == 1) {
            Rectangle(dc, 144, 280, 148, 296);
            Rectangle(dc, 152, 280, 156, 296);
        } else {
            POINT gtri[3] = { { 145, 280 }, { 158, 288 }, { 145, 296 } };
            Polygon(dc, gtri, 3);
        }
        // Next (centered at x=224, y=288)
        SelectObject(dc, wbr); SelectObject(dc, wp);
        POINT ntri[3] = { { 217, 281 }, { 228, 288 }, { 217, 295 } };
        Polygon(dc, ntri, 3);
        Rectangle(dc, 229, 281, 232, 295);
        SelectObject(dc, o1); SelectObject(dc, o2);
        DeleteObject(wbr); DeleteObject(dbr); DeleteObject(wp); DeleteObject(dp);

        // Like icon (+) on right
        SelectObject(dc, f_title);
        SetTextColor(dc, RGB(224, 18, 47));
        RECT rlike = { 260, 276, 288, 300 };
        DrawTextW(dc, L"\u2665", -1, &rlike, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // Track title & artist at bottom
        wchar_t *wn = cn[0] ? wide((const uint8_t *)cn, strlen(cn)) : NULL;
        wchar_t *wb = cb[0] ? wide((const uint8_t *)cb, strlen(cb)) : NULL;
        SelectObject(dc, f_title);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT rn = { 18, 314, 282, 334 };
        DrawTextW(dc, wn ? wn : L"Nothing playing", -1, &rn, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, f_sub);
        SetTextColor(dc, RGB(181, 170, 172));
        RECT rb = { 18, 334, 282, 352 };
        DrawTextW(dc, wb ? wb : L"Bloodify Miniplayer", -1, &rb, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        free(wn); free(wb);
        SelectObject(dc, of);
        DeleteObject(f_sm); DeleteObject(f_title); DeleteObject(f_sub);

        BitBlt(hdc, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old_b);
        DeleteObject(bmp);
        DeleteDC(dc);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(w, MINI_TIMER);
        g_mini = NULL;
        return 0;
    default:
        return DefWindowProcW(w, m, a, b);
    }
}

void bl_miniplayer(void) {
    if (g_mini && IsWindow(g_mini)) {
        DestroyWindow(g_mini);
        g_mini = NULL;
        return;
    }
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc = { .cbSize = sizeof wc, .style = CS_DBLCLKS, .lpfnWndProc = mini_proc, .hInstance = GetModuleHandleW(NULL), .hCursor = LoadCursorW(NULL, MAKEINTRESOURCEW(32512)), .lpszClassName = L"BloodifyMiniplayer" };
        if (RegisterClassExW(&wc)) reg = true;
    }
    int w = 300, h = 362;
    RECT wa = { 0, 0, 1280, 720 };
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    HWND mw = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"BloodifyMiniplayer", L"Bloodify Miniplayer",
        WS_POPUP | WS_VISIBLE, wa.right - w - 24, wa.bottom - h - 24, w, h, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!mw) return;
    g_mini = mw;
    HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (dwm) {
        HRESULT(WINAPI *set_attr)(HWND, DWORD, LPCVOID, DWORD) = (void *)GetProcAddress(dwm, "DwmSetWindowAttribute");
        if (set_attr) {
            DWORD corner = 2; // DWMWCP_ROUND
            set_attr(mw, 33, &corner, sizeof corner);
        }
        FreeLibrary(dwm);
    }
    SetTimer(mw, MINI_TIMER, 500, NULL);
    InvalidateRect(mw, NULL, TRUE);
}

// Offline Windows OneCore / SAPI voice for local BloodDJ announcements — 0 external DLLs.
static const GUID id_spvoice_cls = { 0x96749377, 0x3391, 0x11d2, { 0x9e, 0xe3, 0x00, 0xc0, 0x4f, 0x79, 0x73, 0x96 } };
static const GUID id_spvoice_iid = { 0x6c44df74, 0x72b9, 0x4992, { 0xa1, 0xec, 0xef, 0x99, 0x6e, 0x04, 0x22, 0xd4 } };
static const GUID id_sptoken_cls = { 0xef411752, 0x3736, 0x4cb4, { 0x9c, 0x8c, 0x8e, 0xf4, 0xcc, 0xb5, 0x8e, 0xfe } };
static const GUID id_sptoken_iid = { 0x14056589, 0xe16c, 0x11d2, { 0xbb, 0x90, 0x00, 0xc0, 0x4f, 0x8e, 0xe6, 0xc0 } };

static DWORD WINAPI speak_worker(void *arg) {
    wchar_t *text = (wchar_t *)arg;
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    ISpVoice *v = NULL;
    if (SUCCEEDED(CoCreateInstance(&id_spvoice_cls, NULL, CLSCTX_ALL, &id_spvoice_iid, (void **)&v)) && v) {
        // Prefer modern Windows OneCore voice ("Microsoft Mark") when installed; fallback to default voice cleanly.
        ISpObjectToken *tok = NULL;
        if (SUCCEEDED(CoCreateInstance(&id_sptoken_cls, NULL, CLSCTX_ALL, &id_sptoken_iid, (void **)&tok)) && tok) {
            if (SUCCEEDED(ISpObjectToken_SetId(tok, NULL, L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices\\Tokens\\MSTTS_V110_enUS_MarkM", FALSE))) {
                ISpVoice_SetVoice(v, tok);
            }
            ISpObjectToken_Release(tok);
        }
        ISpVoice_SetRate(v, 1);
        ISpVoice_Speak(v, text, SPF_IS_NOT_XML, NULL);
        ISpVoice_Release(v);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    free(text);
    atomic_store(&g_speaking, false);
    return 0;
}

void bl_speak(const uint8_t *s, size_t n) {
    if (!s || !n || n > 1024) return;
    if (atomic_exchange(&g_speaking, true)) return;
    wchar_t *w = wide(s, n);
    if (!w) { atomic_store(&g_speaking, false); return; }
    HANDLE t = CreateThread(NULL, 0, speak_worker, w, 0, NULL);
    if (t) CloseHandle(t); else { free(w); atomic_store(&g_speaking, false); }
}

void bl_private(int32_t on) {
    atomic_store(&g_private, on != 0);
    AcquireSRWLockExclusive(&g_now_lock);
    g_now_rev++;
    char name[256], by[256], album[256];
    memcpy(name, g_now_name, sizeof name);
    memcpy(by, g_now_by, sizeof by);
    memcpy(album, g_now_album, sizeof album);
    double len = g_now_len, at = g_now_at;
    int32_t st = g_now_state;
    ReleaseSRWLockExclusive(&g_now_lock);
    write_obs_files(name, by, album, len, at, st);
    if (g_rpc_ev) SetEvent(g_rpc_ev);
}

void bl_exclusive(int32_t on) { sm_speaker_set_exclusive(on); }

// Without the place in the song: Windows shows it only for a timeline that is told anew all the time.
void bl_now(const uint8_t *name, size_t nn, const uint8_t *by, size_t bn, const uint8_t *album, size_t an, double length, double at, int32_t state) {
    atomic_store(&g_last_state, state);
    char cn[256] = { 0 }, cb[256] = { 0 }, ca[256] = { 0 };
    if (name && nn) { size_t k = nn < 255 ? nn : 255; memcpy(cn, name, k); cn[k] = 0; }
    if (by && bn) { size_t k = bn < 255 ? bn : 255; memcpy(cb, by, k); cb[k] = 0; }
    if (album && an) { size_t k = an < 255 ? an : 255; memcpy(ca, album, k); ca[k] = 0; }
    AcquireSRWLockExclusive(&g_now_lock);
    memcpy(g_now_name, cn, sizeof cn);
    memcpy(g_now_by, cb, sizeof cb);
    memcpy(g_now_album, ca, sizeof ca);
    g_now_len = length;
    g_now_at = at;
    g_now_state = state;
    g_now_tick_ms = GetTickCount64();
    g_now_rev++;
    ReleaseSRWLockExclusive(&g_now_lock);
    if (g_mini && IsWindow(g_mini)) InvalidateRect(g_mini, NULL, FALSE);
    write_obs_files(cn, cb, ca, length, at, state);
    if (g_rpc_ev) SetEvent(g_rpc_ev);

    sync_tb_buttons(state);
    if (g_taskbar && g_window) {
        g_taskbar->lpVtbl->SetProgressState(g_taskbar, g_window, state == 1 ? TBPF_NORMAL : state == 2 ? TBPF_PAUSED : TBPF_NOPROGRESS);
        if (state != 0 && length > 0.0) g_taskbar->lpVtbl->SetProgressValue(g_taskbar, g_window, (ULONGLONG)(at > 0 ? at * 1000.0 : 0), (ULONGLONG)(length * 1000.0));
    }
    if (g_tray_added) {
        if (state == 0 || !cn[0]) update_tray_tip(L"Bloodify");
        else {
            wchar_t *wn = wide((const uint8_t *)cn, strlen(cn)), *wb = wide((const uint8_t *)cb, strlen(cb)), tip[128];
            if (wn && wb && wb[0]) _snwprintf_s(tip, 128, _TRUNCATE, L"%ls - %ls (Bloodify)", wn, wb);
            else if (wn) _snwprintf_s(tip, 128, _TRUNCATE, L"%ls (Bloodify)", wn);
            else wcscpy_s(tip, 128, L"Bloodify");
            update_tray_tip(tip);
            free(wn); free(wb);
        }
    }

    if (!g_controls) return;
    g_controls->lpVtbl->put_IsEnabled(g_controls, state != 0);
    g_controls->lpVtbl->put_PlaybackStatus(g_controls, state == 0 ? MediaPlaybackStatus_Closed : state == 1 ? MediaPlaybackStatus_Playing : MediaPlaybackStatus_Paused);
    Panel *p = NULL;
    Music *m = NULL;
    if (FAILED(g_controls->lpVtbl->get_DisplayUpdater(g_controls, &p))) return;
    if (state == 0) p->lpVtbl->ClearAll(p);
    else if (SUCCEEDED(p->lpVtbl->put_Type(p, MediaPlaybackType_Music)) && SUCCEEDED(p->lpVtbl->get_MusicProperties(p, &m))) {
        put(m, (Put)(void *)m->lpVtbl->put_Title, name, nn);
        put(m, (Put)(void *)m->lpVtbl->put_Artist, by, bn);
        Music2 *more = NULL;
        if (SUCCEEDED(m->lpVtbl->QueryInterface(m, &id_music2, (void **)&more))) put(more, (Put)(void *)more->lpVtbl->put_AlbumTitle, album, an);
        LET_GO(more);
        put_art(p);
    }
    p->lpVtbl->Update(p);
    LET_GO(m);
    LET_GO(p);
}
// The cover as a BMP in memory, the picture that needs no maker.
void bl_art(const uint8_t *rgba, size_t n, uint32_t side) {
    LET_GO(g_art);
    if (!side || n != (size_t)side * side * 4) return;
    BITMAPFILEHEADER f = { .bfType = 0x4D42, .bfSize = (DWORD)(54 + n), .bfOffBits = 54 };
    BITMAPINFOHEADER i = { .biSize = 40, .biWidth = (LONG)side, .biHeight = -(LONG)side, .biPlanes = 1, .biBitCount = 32 };
    uint8_t *b = malloc(54 + n);
    if (!b) return;
    memcpy(b, &f, 14);
    memcpy(b + 14, &i, 40);
    for (size_t k = 0; k < n; k += 4) { b[54 + k] = rgba[k + 2]; b[55 + k] = rgba[k + 1]; b[56 + k] = rgba[k]; b[57 + k] = 255; }
    g_art = SHCreateMemStream(b, (UINT)(54 + n));
    uint8_t *copy = malloc(n);
    if (copy) memcpy(copy, b + 54, n);
    AcquireSRWLockExclusive(&g_now_lock);
    free(g_mini_bgra);
    g_mini_bgra = copy;
    g_mini_side = copy ? side : 0;
    ReleaseSRWLockExclusive(&g_now_lock);
    if (g_mini && IsWindow(g_mini)) InvalidateRect(g_mini, NULL, FALSE);
    free(b);
}

// ---- the window

static bool place_file(wchar_t *out, size_t room) {
    wchar_t home[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", home, MAX_PATH);
    return n && n < MAX_PATH && _snwprintf_s(out, room, _TRUNCATE, L"%ls\\Bloodify\\window", home) > 0;
}
static void keep_place(void) {
    WINDOWPLACEMENT p = { .length = sizeof p };
    wchar_t path[MAX_PATH + 32];
    // In full screen it has no frame, and that place isn't the one to come back to.
    if (!g_window || !(GetWindowLongW(g_window, GWL_STYLE) & WS_CAPTION) || !GetWindowPlacement(g_window, &p) || !place_file(path, MAX_PATH + 32)) return;
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD n;
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, &p, sizeof p, &n, NULL); CloseHandle(f); }
}
static void take_place(void) {
    WINDOWPLACEMENT p = { 0 };
    wchar_t path[MAX_PATH + 32];
    if (!place_file(path, MAX_PATH + 32)) return;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    DWORD n = 0;
    if (f == INVALID_HANDLE_VALUE) return;
    ReadFile(f, &p, sizeof p, &n, NULL);
    CloseHandle(f);
    if (n != sizeof p || p.length != sizeof p) return;
    // A screen that is gone: Windows brings the window back onto one that is there.
    p.showCmd = p.showCmd == SW_SHOWMAXIMIZED ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
    p.flags = 0;
    // Twice: on the way to a screen of another scale the toolkit makes the window as much larger or smaller, and the next
    // start would do it again.
    SetWindowPlacement(g_window, &p);
    SetWindowPlacement(g_window, &p);
}

// How many copies the clipboard had seen when the person went to get a key; 0 while nobody does.
static DWORD g_copies;

#define WAKE_TIMER 0xB100D
static LRESULT CALLBACK beside(HWND w, UINT m, WPARAM a, LPARAM b, UINT_PTR id, DWORD_PTR data) {
    (void)id; (void)data;
    if (g_tb_msg && m == g_tb_msg) { init_taskbar(); return 0; }
    if (m == WM_MOUSEWHEEL) {
        // Everything rolls 70 % further than the toolkit would. What is lost to rounding comes with the next step.
        static int rest = 0;
        int by = GET_WHEEL_DELTA_WPARAM(a) * 17 + rest, step = by / 10;
        rest = by % 10;
        if (step > 32767) step = 32767;
        if (step < -32768) step = -32768;
        return DefSubclassProc(w, m, MAKEWPARAM(GET_KEYSTATE_WPARAM(a), (WORD)(SHORT)step), b);
    }
    if (m == WM_CLOSE && atomic_load(&g_close_to_tray) && !atomic_load(&g_quitting) && g_tray_added) {
        ShowWindow(w, SW_HIDE);
        atomic_store(&g_visible, false);
        bl_wake();
        return 0;
    }
    if (m == WM_COMMAND && HIWORD(a) == THBN_CLICKED) {
        switch (LOWORD(a)) {
        case THUMB_PREV: say(3, 0); break;
        case THUMB_PLAY: say(1, 0); break;
        case THUMB_NEXT: say(2, 0); break;
        default: break;
        }
        return 0;
    }
    if (m == WM_TRAY) {
        if (b == WM_LBUTTONUP || b == WM_LBUTTONDBLCLK) {
            if (!IsWindowVisible(w) || IsIconic(w)) {
                ShowWindow(w, SW_SHOW);
                ShowWindow(w, SW_RESTORE);
                atomic_store(&g_visible, true);
                bl_wake();
            }
            SetForegroundWindow(w);
            return 0;
        }
        if (b == WM_RBUTTONUP) { show_tray_menu(w); return 0; }
    }
    if (m == WM_HOTKEY) {
        switch (a) {
        case HK_NEXT: say(2, 0); break;
        case HK_PREV: say(3, 0); break;
        case HK_VOLUP: say(7, 0); break;
        case HK_VOLDN: say(8, 0); break;
        case HK_LIKE: say(11, 0); break;
        case HK_VIS: say(30, 0); break;
        case HK_PLAY: say(1, 0); break;
        case HK_TOP: toggle_topmost(); break;
        default: break;
        }
        return 0;
    }
    if (m == WM_DROPFILES) {
        HDROP drop = (HDROP)a;
        UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, NULL, 0);
        for (UINT i = 0; i < count && i < 16; i++) {
            UINT len = DragQueryFileW(drop, i, NULL, 0);
            if (!len || len >= 4096) continue;
            wchar_t *p = CoTaskMemAlloc(((size_t)len + 1) * sizeof *p);
            if (!p) continue;
            DragQueryFileW(drop, i, p, len + 1);
            DWORD attr = GetFileAttributesW(p);
            if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                wchar_t *slash = wcsrchr(p, L'\\');
                if (slash && slash > p) *slash = 0;
                else { CoTaskMemFree(p); continue; }
            }
            AcquireSRWLockExclusive(&g_lock);
            bool room = g_path_tail - g_path_head < 64 && g_tail - g_head < 64;
            if (room) g_paths[g_path_tail++ % 64] = p;
            ReleaseSRWLockExclusive(&g_lock);
            if (room) say(40, 0); else CoTaskMemFree(p);
        }
        DragFinish(drop);
        return 0;
    }
    if (m == WM_SETTINGCHANGE && b && !_wcsicmp((const wchar_t *)b, L"ImmersiveColorSet")) {
        build_tb_icons();
        sync_tb_buttons(atomic_load(&g_last_state));
    }
    if (m == WM_RBUTTONDOWN || m == WM_RBUTTONUP) {
        // The toolkit leaves the right button alone. Here it goes the way of the left one: 4 is down, 5 is up, the place in
        // sixteenths of a point, the button from bit 16 on.
        uint64_t h = atomic_load(&g_host);
        double k = 16.0 / (GetDpiForWindow(w) / 96.0 * fmax(blood_ui_ui_scale(h), 0.1));
        uint64_t mods = (a & MK_CONTROL ? 1 : 0) | (a & MK_SHIFT ? 2 : 0) | (GetKeyState(VK_MENU) < 0 ? 4 : 0);
        blood_ui_post_event(h, m == WM_RBUTTONDOWN ? 4 : 5, mods | 1u << 16, lround(GET_X_LPARAM(b) * k), lround(GET_Y_LPARAM(b) * k));
        return 0;
    }
    if (m == WM_XBUTTONDOWN) { say(GET_XBUTTON_WPARAM(a) == XBUTTON1 ? 42 : 43, 0); return TRUE; } // back and forward
    if (m == WM_ACTIVATE && LOWORD(a) == WA_INACTIVE) say(46, 0); // dismiss open context menus on focus loss
    if (m == WM_ACTIVATE && LOWORD(a) != WA_INACTIVE && g_copies) say(41, 0);
    if (m == WM_DESTROY) {
        if (g_mini && IsWindow(g_mini)) { DestroyWindow(g_mini); g_mini = NULL; }
        AcquireSRWLockExclusive(&g_now_lock);
        free(g_mini_bgra); g_mini_bgra = NULL; g_mini_side = 0;
        ReleaseSRWLockExclusive(&g_now_lock);
        for (int hk = HK_NEXT; hk <= HK_TOP; hk++) UnregisterHotKey(w, hk);
        remove_tray();
        if (g_tb_icons) { ImageList_Destroy(g_tb_icons); g_tb_icons = NULL; }
        LET_GO(g_taskbar);
        g_tb_added = false;
        keep_place();
        g_window = NULL;
    }
    if (m == WM_SIZE && atomic_exchange(&g_visible, a != SIZE_MINIMIZED) != (a != SIZE_MINIMIZED)) bl_wake();
    if (m == WM_SIZE && a != SIZE_MINIMIZED) vd_fit();
    if (m == WM_ENTERSIZEMOVE || m == WM_EXITSIZEMOVE) { atomic_store(&g_pulled, m == WM_ENTERSIZEMOVE); bl_wake(); }
    if (m == WM_TIMER && a == WAKE_TIMER) { KillTimer(w, WAKE_TIMER); bl_wake(); return 0; }
    return DefSubclassProc(w, m, a, b);
}

int32_t bl_setup(uint64_t host) {
    atomic_store(&g_host, host);
    g_window = ui_win_hwnd_for_host(host);
    if (!g_window) return 0;
    g_tb_msg = RegisterWindowMessageW(L"TaskbarButtonCreated");
    SetWindowSubclass(g_window, beside, 1, 0);
    apply_dark_titlebar(g_window);
    DragAcceptFiles(g_window, TRUE);
    wchar_t at[MAX_PATH];
    DWORD n = GetModuleFileNameW(NULL, at, MAX_PATH);
    wchar_t *end = n && n < MAX_PATH ? wcsrchr(at, L'\\') : NULL;
    if (end && !wcscpy_s(end + 1, (size_t)(at + MAX_PATH - end - 1), L"icon.ico")) for (int big = 0; big < 2; big++) {
        int side = GetSystemMetricsForDpi(big ? SM_CXICON : SM_CXSMICON, GetDpiForWindow(g_window));
        HANDLE i = LoadImageW(NULL, at, IMAGE_ICON, side, side, LR_LOADFROMFILE);
        if (i) {
            SendMessageW(g_window, WM_SETICON, big ? ICON_BIG : ICON_SMALL, (LPARAM)i);
            if (!big) g_tray_icon = (HICON)i;
        }
    }
    if (!g_tray_icon) g_tray_icon = LoadIconW(NULL, MAKEINTRESOURCEW(32512));
    init_tray(g_tray_icon);
    init_taskbar();
    // Global hotkeys (ignore failures if already bound by another app).
    RegisterHotKey(g_window, HK_NEXT, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_RIGHT);
    RegisterHotKey(g_window, HK_PREV, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_LEFT);
    RegisterHotKey(g_window, HK_VOLUP, MOD_CONTROL | MOD_ALT, VK_UP);
    RegisterHotKey(g_window, HK_VOLDN, MOD_CONTROL | MOD_ALT, VK_DOWN);
    RegisterHotKey(g_window, HK_LIKE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'L');
    RegisterHotKey(g_window, HK_VIS, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'V');
    RegisterHotKey(g_window, HK_PLAY, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_SPACE);
    RegisterHotKey(g_window, HK_TOP, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'T');
    static char discord_id[64];
    if (!g_rpc_ev && load_discord_id(discord_id, sizeof discord_id)) {
        g_rpc_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
        if (g_rpc_ev) g_rpc_thread = CreateThread(NULL, 0, discord_worker, discord_id, 0, NULL);
    }
    take_place();
    vd_window(g_window);
    take_media_keys();
    return 1;
}

int32_t bl_alone(void) {
    CreateMutexW(NULL, FALSE, L"Local\\com.awesamarth.bloodify");
    if (GetLastError() != ERROR_ALREADY_EXISTS) return 1;
    HWND w = FindWindowW(L"BloodUiWindowClass", L"Bloodify");
    if (!w) return 0;
    if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
    SetForegroundWindow(w);
    return 0;
}

// Only macOS keeps the thread meanwhile in a way that the toolkit doesn't follow by itself.
void bl_before(void) {}
int32_t bl_follow(void) { return 0; }
// While the window is moved or pulled the visuals keep their pixels, and are stretched.
int32_t bl_live(void) { return atomic_load(&g_pulled); }
void bl_size(double *w, double *h) {
    RECT r = { 0 };
    // Put away, it has no size: the last one stays.
    if (!g_window || IsIconic(g_window) || !GetClientRect(g_window, &r)) return;
    double k = GetDpiForWindow(g_window) / 96.0;
    *w = r.right / k;
    *h = r.bottom / k;
}
void bl_lights(int32_t on) { (void)on; }
void bl_drag(int32_t twice) {
    if (twice) { ShowWindow(g_window, IsZoomed(g_window) ? SW_RESTORE : SW_MAXIMIZE); return; }
    if (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) >= 0) return;
    ReleaseCapture();
    PostMessageW(g_window, WM_NCLBUTTONDOWN, HTCAPTION, (LPARAM)GetMessagePos());
}
void bl_fullscreen(void) { blood_ui_toggle_fullscreen(atomic_load(&g_host)); }
// Until the pointer moves, when the toolkit sets it again.
void bl_hide_pointer(void) { SetCursor(NULL); }
// The window draws the song's place itself; only the wish to be asked again in `wake` ms is heard.
void bl_line(int32_t what, double at, double total, double wake, double zoom, const uint8_t *font, size_t n) {
    (void)what; (void)zoom; (void)font; (void)n;
    if (!g_window) return;
    if (g_taskbar && g_last_state != 0 && total > 0.0) {
        g_taskbar->lpVtbl->SetProgressValue(g_taskbar, g_window, (ULONGLONG)(at > 0 ? at : 0), (ULONGLONG)total);
    }
    if (wake > 0) SetTimer(g_window, WAKE_TIMER, (UINT)wake, NULL); else KillTimer(g_window, WAKE_TIMER);
}
double bl_pointer_up(void) { return -1; }
// Windows keeps a program that makes sound awake by itself, and there is no second Bloodify inside another program.
void bl_busy(int32_t on) { (void)on; }
void bl_playing(void) {}

static void copy(const wchar_t *w) {
    size_t n = (wcslen(w) + 1) * sizeof *w;
    if (!OpenClipboard(g_window)) return;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n);
    if (g) {
        memcpy(GlobalLock(g), w, n);
        GlobalUnlock(g);
        EmptyClipboard();
        if (!SetClipboardData(CF_UNICODETEXT, g)) GlobalFree(g);
    }
    CloseClipboard();
}
void bl_copy(const uint8_t *s, size_t n) {
    wchar_t *w = wide(s, n);
    if (w) copy(w);
    free(w);
}
int32_t bl_still(void) {
    BOOL moves = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &moves, 0);
    return !moves;
}

// ---- a key from the clipboard: nothing is read unless something was copied after they went to get one, and then once

void bl_key_watch(void) { g_copies = GetClipboardSequenceNumber(); }
// A key of Spotify's, with room around it: `spak_` and 12 to 400 signs of its kind. Where it begins, and how long it is.
static size_t key_in(const wchar_t **s) {
    const wchar_t *p = *s + wcsspn(*s, L" \t\r\n");
    size_t n = wcscspn(p, L" \t\r\n"), signs = 0;
    *s = p;
    if (wcsncmp(p, L"spak_", 5) || n < 17 || n > 405 || p[n + wcsspn(p + n, L" \t\r\n")]) return 0;
    for (const wchar_t *c = p + 5; c < p + n; c++) signs += (*c < 128 && iswalnum(*c)) || wcschr(L"_.~+/=-", *c);
    return signs == n - 5 ? n : 0;
}
uint64_t bl_key_copied(uint8_t *out, size_t room) {
    DWORD now = GetClipboardSequenceNumber();
    if (!g_copies || now == g_copies || !OpenClipboard(g_window)) return 0;
    g_copies = now;
    HGLOBAL g = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *p = g ? GlobalLock(g) : NULL;
    size_t n = p ? key_in(&p) : 0;
    if (n > room) n = 0;
    for (size_t i = 0; i < n; i++) out[i] = (uint8_t)p[i];
    if (g) GlobalUnlock(g);
    CloseClipboard();
    return n;
}

int32_t bl_pid(void) { return (int32_t)GetCurrentProcessId(); }

// The last steps on the way to a song, and when: any thread may tell one.
static struct { ULONGLONG at; char what[160]; } g_steps[40];
static uint32_t g_step;
void bl_step(const uint8_t *s, size_t n) {
    char b[512];
    if (n >= sizeof b) n = sizeof b - 1;
    memcpy(b, s, n);
    b[n] = 0;
    char *what = strstr(b, " ms: ");
    what = what ? what + 5 : b;
    while (*what == '+' || *what == ' ') what++;
    AcquireSRWLockExclusive(&g_lock);
    g_steps[g_step % 40].at = GetTickCount64();
    strncpy_s(g_steps[g_step++ % 40].what, 160, what, _TRUNCATE);
    ReleaseSRWLockExclusive(&g_lock);
}
// Only what helps: no names, no account, no songs.
void bl_details(const uint8_t *why, size_t n) {
    static char t[12000];
    LONG(WINAPI *ask)(OSVERSIONINFOW *) = (void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW v = { .dwOSVersionInfoSize = sizeof v };
    if (ask) ask(&v);
    int k = snprintf(t, sizeof t, "Bloodify %s, Windows %lu.%lu.%lu\r\n%.*s\r\nSteps, in seconds before now:\r\n", VERSION, v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber, (int)(n < 2000 ? n : 2000), (const char *)why);
    if (k < 0) k = 0;
    if ((size_t)k >= sizeof t) k = (int)(sizeof t - 1);
    AcquireSRWLockShared(&g_lock);
    for (uint32_t i = g_step > 40 ? g_step - 40 : 0; i < g_step && (size_t)k + 1 < sizeof t; i++) {
        int added = snprintf(t + k, sizeof t - (size_t)k, "%8.1f  %s\r\n", (double)(GetTickCount64() - g_steps[i % 40].at) / 1000, g_steps[i % 40].what);
        if (added < 0) break;
        if ((size_t)added >= sizeof t - (size_t)k) { k = (int)(sizeof t - 1); break; }
        k += added;
    }
    ReleaseSRWLockShared(&g_lock);
    bl_copy((const uint8_t *)t, strlen(t));
}
void bl_reveal(const uint8_t *s, size_t n) {
    wchar_t *w = wide(s, n);
    if (!w) return;
    for (wchar_t *c = w; *c; c++) if (*c == L'/') *c = L'\\';
    DWORD a = GetFileAttributesW(w);
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) ShellExecuteW(g_window, L"open", w, NULL, NULL, SW_SHOWNORMAL);
    else if (a != INVALID_FILE_ATTRIBUTES) {
        size_t room = wcslen(w) + 12;
        wchar_t *say_ = calloc(room, sizeof *say_);
        if (say_) { _snwprintf_s(say_, room, _TRUNCATE, L"/select,\"%ls\"", w); ShellExecuteW(g_window, L"open", L"explorer.exe", say_, NULL, SW_SHOWNORMAL); }
        free(say_);
    }
    free(w);
}
void bl_browse(const uint8_t *s, size_t n) {
    wchar_t *w = wide(s, n);
    // Called on threads which have no COM of their own, and the shell may want it.
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (w && !_wcsnicmp(w, L"https://", 8)) {
        bool safe = true;
        for (const wchar_t *p = w; *p; p++) {
            if (*p <= 0x20 || *p == L'"' || *p == L'<' || *p == L'>') { safe = false; break; }
        }
        if (safe) ShellExecuteW(NULL, L"open", w, NULL, NULL, SW_SHOWNORMAL);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    free(w);
}

// ---- pictures the visuals are drawn on; the window shows them

void bl_texture_free(uint64_t t) { vd_sheet_free(t); }
// `out` has room for a second view of each, which only the Mac has: those stay 0.
int32_t bl_textures(uint64_t w, uint64_t h, uint64_t *out, size_t n) {
    for (size_t i = 0; i < n / 2; i++) if (!(out[i] = vd_sheet_new(w, h))) {
        while (i--) vd_sheet_free(out[i]);
        return 0;
    }
    return 1;
}

// ---- itself

// The program's folder when it has the fonts beside it, else "".
uint64_t bl_resources(uint8_t *out, size_t room) {
    wchar_t at[MAX_PATH + 8];
    DWORD n = GetModuleFileNameW(NULL, at, MAX_PATH);
    wchar_t *end = n && n < MAX_PATH ? wcsrchr(at, L'\\') : NULL;
    if (!end || wcscpy_s(end, (size_t)(at + MAX_PATH + 8 - end), L"\\fonts") || GetFileAttributesW(at) == INVALID_FILE_ATTRIBUTES) return 0;
    *end = 0;
    return give(at, out, room);
}
// Megabytes in use as the Task Manager counts them, and the seconds of processor time so far.
double bl_memory(void) {
    PROCESS_MEMORY_COUNTERS_EX c = { .cb = sizeof c };
    return GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&c, sizeof c) ? c.PrivateUsage / 1048576.0 : 0;
}
double bl_cpu(void) {
    FILETIME a, b, k, u;
    if (!GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u)) return 0;
    return (double)(((uint64_t)k.dwHighDateTime << 32 | k.dwLowDateTime) + ((uint64_t)u.dwHighDateTime << 32 | u.dwLowDateTime)) / 1e7;
}
// Memory that was freed but kept for later goes back to Windows.
void bl_give_back(void) { HeapCompact(GetProcessHeap(), 0); }
// Everything is saved: the threads that wait for the network need not be waited for.
void bl_leave(void) {
    atomic_store(&g_rpc_stop, true);
    if (g_rpc_ev) SetEvent(g_rpc_ev);
    if (g_rpc_thread) {
        WaitForSingleObject(g_rpc_thread, 400);
        CloseHandle(g_rpc_thread);
        g_rpc_thread = NULL;
    }
    write_obs_files("", "", "", 0, 0, 0);
    remove_tray();
    keep_place();
    TerminateProcess(GetCurrentProcess(), 0);
}
