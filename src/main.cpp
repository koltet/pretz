// Pretz: a tiny, fast bulk music tag editor for Windows, built to work with yt-dlp.
// Raw Win32 + WIC, no frameworks, single translation unit (tags.h holds the tag engine).
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define _WIN32_WINNT 0x0A00
#define WINVER 0x0A00
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <uxtheme.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <tlhelp32.h>
#include <string>
#include <vector>
#include <memory>
#include <algorithm>
#include "tags.h"

// libc++abi's terminate handler would otherwise pull in a ~130 KB demangler.
extern "C" char* __cxa_demangle(const char*, char*, size_t*, int* status) {
    if (status) *status = -2;
    return nullptr;
}

// ---------------------------------------------------------------------------
// IDs, colours, globals

enum {
    IDC_OPEN = 100, IDC_URL, IDC_FMT, IDC_DOWNLOAD, IDC_SAVE,
    IDC_COVER_LOAD, IDC_COVER_PASTE, IDC_COVER_SQUARE, IDC_COVER_REMOVE,
    IDC_FIX, IDC_NUMBER, IDC_PARSE, IDC_RENAME, IDC_REVERT, IDC_REMOVE, IDC_SETTINGS, IDC_PAUSE,
    IDC_LIST = 200, IDC_EDIT0 = 300,
    IDM_SELALL = 400, IDM_RELOAD, IDM_UP, IDM_DOWN,
};
enum { WM_APP_SEL = WM_APP + 1, WM_APP_DLLINE, WM_APP_DLDONE, WM_APP_TOOLS, WM_APP_ART, WM_APP_DLINFO, WM_APP_ARTIST, WM_APP_UPDATE };
static const wchar_t kVersionTag[] = L"v1.0.1";  // must equal the release tag, or Check for updates keeps offering it

// AMOLED: true black surfaces, a barely lifted inspector card, one warm accent.
static const COLORREF C_BG = RGB(0, 0, 0), C_LIST = RGB(0, 0, 0), C_FIELD = RGB(20, 20, 23), C_CARD = RGB(13, 13, 15),
                      C_BTN = RGB(24, 24, 28), C_BTN_HOT = RGB(36, 36, 41), C_BTN_DOWN = RGB(52, 52, 58),
                      C_ACCENT = RGB(250, 250, 252), C_ACCENT_HOT = RGB(214, 214, 220), C_TEXT = RGB(236, 236, 240),
                      C_SUB = RGB(170, 170, 180), C_DIM = RGB(112, 112, 122), C_OFF = RGB(70, 70, 78),
                      C_ERR = RGB(240, 96, 96), C_LINE = RGB(30, 30, 34), C_RULE = RGB(40, 40, 46),
                      C_SEL = RGB(44, 39, 20), C_HOVER = RGB(18, 18, 21);

struct Track {
    std::wstring path;
    Fmt fmt = FMT_NONE;
    Tags orig, cur;
    bool hasCover = false;
    CoverOp coverOp = COVER_KEEP;
    std::shared_ptr<Cover> cover;  // COVER_SET: shared by every track given the same image
    bool bad = false;
    bool tidied = false;  // a download that TidyDownload has been run on
};

static HINSTANCE g_inst;
static HWND g_wnd, g_list, g_url, g_tip, g_edit[F_COUNT], g_label[F_COUNT];
static HWND g_btn[IDC_PAUSE - IDC_OPEN + 1];
static HFONT g_font, g_fontBold, g_fontSmall, g_fontLabel, g_fontTitle, g_fontArtist, g_fontHead, g_fontIcon, g_fontIconBig;
static HBRUSH g_brBg, g_brField, g_brCard;
static HIMAGELIST g_rowImages;  // empty image list that only sets the list's row height
static int g_dpi = 96;
static std::vector<Track> g_tracks;
static std::vector<int> g_rows;  // display order -> track index
static bool g_filling, g_selPosted;
static bool g_mixed[F_COUNT];
static int g_sortCol = -1;
static bool g_sortDesc;
static HBITMAP g_coverBmp;
static int g_coverW, g_coverH;
static std::wstring g_coverInfo;
static RECT g_coverRect, g_coverInfoRect, g_frame[F_COUNT], g_urlFrame, g_statusRect, g_headRect, g_cardRect;
static std::wstring g_status = L"Open a folder, drop files here, or paste a YouTube link above.";
static HWND g_hot;
static IWICImagingFactory* g_wic;

// settings
static std::wstring g_folder, g_parsePattern = L"%track% - %title%", g_renamePattern = L"%track% - %title%",
                    g_ytArgs, g_settingsPath;
static int g_fmtIdx = 0;
static int g_artSize = 1200;  // YouTube Music album art for downloads: 0 off, else pixels (kArtMax = original size)
static const int kArtMax = 9999;
static bool g_cropThumbs = true, g_dlRename = true;  // after a download: square-crop a 16:9 cover, rename
static const wchar_t* const kFormats[] = { L"mp3", L"m4a", L"opus", L"flac" };

static int S(int v) { return MulDiv(v, g_dpi, 96); }
static std::wstring Count(size_t n, const wchar_t* noun) { return std::to_wstring(n) + L" " + noun + (n == 1 ? L"" : L"s"); }

static std::wstring FileName(const std::wstring& p) {
    size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? p : p.substr(s + 1);
}
static std::wstring DirOf(const std::wstring& p) {
    size_t s = p.find_last_of(L"\\/");
    return s == std::wstring::npos ? L"" : p.substr(0, s);
}
static std::wstring Stem(const std::wstring& p) {
    std::wstring n = FileName(p);
    size_t d = n.rfind(L'.');
    return d == std::wstring::npos ? n : n.substr(0, d);
}
static std::wstring ExtOf(const std::wstring& p) {
    std::wstring n = FileName(p);
    size_t d = n.rfind(L'.');
    return d == std::wstring::npos ? L"" : n.substr(d);
}
static std::wstring Lower(std::wstring s) {
    CharLowerBuffW(&s[0], (DWORD)s.size());
    return s;
}
static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
static bool ReadWholeFile(const std::wstring& p, Bytes& out, size_t cap = 64u << 20) {
    FileH f;
    if (!f.Open(p.c_str(), false)) return false;
    int64_t n = f.Size();
    if (n < 0 || (uint64_t)n > cap) return false;
    return f.Read(0, (size_t)n, out);
}
static std::wstring AppDataDir(int csidl) {
    wchar_t buf[MAX_PATH];
    if (FAILED(SHGetFolderPathW(nullptr, csidl, nullptr, 0, buf))) return L".";
    std::wstring d = std::wstring(buf) + L"\\Pretz";
    // Renamed from Pretzel (2026-12): move the old folder (settings, downloaded tools) over once.
    if (GetFileAttributesW(d.c_str()) == INVALID_FILE_ATTRIBUTES) MoveFileExW((std::wstring(buf) + L"\\Pretzel").c_str(), d.c_str(), 0);
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}
static std::wstring InfoDir() {
    wchar_t t[MAX_PATH];
    GetTempPathW(MAX_PATH, t);
    std::wstring d = std::wstring(t) + L"Pretz";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}
static std::wstring ToolsDir() {
    std::wstring d = AppDataDir(CSIDL_LOCAL_APPDATA) + L"\\tools";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

// ---------------------------------------------------------------------------
// Settings (%APPDATA%\Pretz\settings.txt, UTF-8 key=value lines)

static void LoadSettings() {
    g_settingsPath = AppDataDir(CSIDL_APPDATA) + L"\\settings.txt";
    Bytes b;
    if (!ReadWholeFile(g_settingsPath, b)) return;
    std::string s(b.begin(), b.end());
    if (s.compare(0, 3, "\xEF\xBB\xBF") == 0) s.erase(0, 3);
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find('\n', p);
        if (e == std::string::npos) e = s.size();
        std::string line = s.substr(p, e - p);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        p = e + 1;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string k = line.substr(0, eq);
        std::wstring v = FromUtf8(line.substr(eq + 1));
        if (k == "folder") g_folder = v;
        else if (k == "parse" && !v.empty()) g_parsePattern = v;
        else if (k == "rename" && !v.empty()) g_renamePattern = v;
        else if (k == "ytdlp_args") g_ytArgs = v;
        else if (k == "art_size") g_artSize = _wtoi(v.c_str());
        else if (k == "crop_thumbs") g_cropThumbs = v != L"0";
        else if (k == "dl_rename") g_dlRename = v != L"0";
        else if (k == "format") { for (int i = 0; i < 4; i++) if (v == kFormats[i]) g_fmtIdx = i; }
    }
}
static void SaveSettings() {
    std::wstring s = L"folder=" + g_folder + L"\nformat=" + kFormats[g_fmtIdx] + L"\nparse=" + g_parsePattern +
                     L"\nrename=" + g_renamePattern + L"\nytdlp_args=" + g_ytArgs + L"\nart_size=" + std::to_wstring(g_artSize) +
                     L"\ncrop_thumbs=" + (g_cropThumbs ? L"1" : L"0") + 
                     L"\ndl_rename=" + (g_dlRename ? L"1" : L"0") + L"\n";
    std::string u = ToUtf8(s);
    std::wstring tmp = g_settingsPath + L".tmp";
    FileH f;
    if (!f.Create(tmp.c_str())) return;
    bool ok = f.Write(u.data(), u.size());
    f.Close();
    if (ok) MoveFileExW(tmp.c_str(), g_settingsPath.c_str(), MOVEFILE_REPLACE_EXISTING);
}

// ---------------------------------------------------------------------------
// Images (WIC): decode, thumbnail, JPEG encode, square crop

static IWICBitmapSource* DecodeImage(const Bytes& b) {
    if (!g_wic || b.empty()) return nullptr;
    IStream* s = SHCreateMemStream(b.data(), (UINT)b.size());
    if (!s) return nullptr;
    IWICBitmapDecoder* d = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    if (SUCCEEDED(g_wic->CreateDecoderFromStream(s, nullptr, WICDecodeMetadataCacheOnLoad, &d))) d->GetFrame(0, &fr);
    if (d) d->Release();
    s->Release();
    return fr;
}

static bool EncodeJpeg(IWICBitmapSource* src, Cover& out) {
    bool ok = false;
    IWICFormatConverter* conv = nullptr;
    IStream* s = nullptr;
    IWICBitmapEncoder* e = nullptr;
    IWICBitmapFrameEncode* fe = nullptr;
    IPropertyBag2* bag = nullptr;
    UINT w = 0, h = 0;
    if (SUCCEEDED(g_wic->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(src, GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(conv->GetSize(&w, &h)) && SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &s)) &&
        SUCCEEDED(g_wic->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &e)) &&
        SUCCEEDED(e->Initialize(s, WICBitmapEncoderNoCache)) && SUCCEEDED(e->CreateNewFrame(&fe, &bag))) {
        PROPBAG2 opt = {};
        opt.pstrName = (LPOLESTR)L"ImageQuality";
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_R4;
        v.fltVal = 0.92f;
        bag->Write(1, &opt, &v);
        WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
        if (SUCCEEDED(fe->Initialize(bag)) && SUCCEEDED(fe->SetSize(w, h)) && SUCCEEDED(fe->SetPixelFormat(&pf)) &&
            SUCCEEDED(fe->WriteSource(conv, nullptr)) && SUCCEEDED(fe->Commit()) && SUCCEEDED(e->Commit())) {
            HGLOBAL hg = nullptr;
            STATSTG st = {};
            if (SUCCEEDED(GetHGlobalFromStream(s, &hg)) && SUCCEEDED(s->Stat(&st, STATFLAG_NONAME))) {
                void* p = GlobalLock(hg);
                out.data.assign((uint8_t*)p, (uint8_t*)p + st.cbSize.LowPart);
                GlobalUnlock(hg);
                out.mime = "image/jpeg";
                out.w = w;
                out.h = h;
                ok = true;
            }
        }
    }
    if (bag) bag->Release();
    if (fe) fe->Release();
    if (e) e->Release();
    if (s) s->Release();
    if (conv) conv->Release();
    return ok;
}

// Keeps JPEG/PNG bytes as they are (only measuring them); anything else WIC reads (WebP, BMP, GIF...) becomes JPEG.
static std::shared_ptr<Cover> CoverFromBytes(Bytes data) {
    IWICBitmapSource* src = DecodeImage(data);
    if (!src) return nullptr;
    auto c = std::make_shared<Cover>();
    UINT w = 0, h = 0;
    src->GetSize(&w, &h);
    bool jpeg = data.size() > 3 && data[0] == 0xFF && data[1] == 0xD8;
    bool png = data.size() > 8 && data[0] == 0x89 && data[1] == 'P';
    if (jpeg || png) {
        c->data = std::move(data);
        c->mime = png ? "image/png" : "image/jpeg";
        c->w = w;
        c->h = h;
    } else if (!EncodeJpeg(src, *c)) {
        c = nullptr;
    }
    src->Release();
    return c;
}

static std::shared_ptr<Cover> SquareCrop(const Cover& in) {
    IWICBitmapSource* src = DecodeImage(in.data);
    if (!src) return nullptr;
    std::shared_ptr<Cover> out;
    UINT w = 0, h = 0;
    src->GetSize(&w, &h);
    IWICBitmapClipper* clip = nullptr;
    if (w && h && w != h && SUCCEEDED(g_wic->CreateBitmapClipper(&clip))) {
        UINT s = std::min(w, h);
        WICRect r = { (INT)(w - s) / 2, (INT)(h - s) / 2, (INT)s, (INT)s };
        out = std::make_shared<Cover>();
        if (FAILED(clip->Initialize(src, &r)) || !EncodeJpeg(clip, *out)) out = nullptr;
        clip->Release();
    }
    src->Release();
    return out;
}

static HBITMAP MakeThumb(const Bytes& data, int box, int& tw, int& th, UINT& ow, UINT& oh) {
    IWICBitmapSource* src = DecodeImage(data);
    if (!src) return nullptr;
    HBITMAP bmp = nullptr;
    src->GetSize(&ow, &oh);
    if (ow && oh) {
        tw = ow >= oh ? box : std::max(1, (int)((int64_t)box * ow / oh));
        th = oh >= ow ? box : std::max(1, (int)((int64_t)box * oh / ow));
        IWICBitmapScaler* sc = nullptr;
        IWICFormatConverter* conv = nullptr;
        if (SUCCEEDED(g_wic->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(src, tw, th, WICBitmapInterpolationModeFant)) &&
            SUCCEEDED(g_wic->CreateFormatConverter(&conv)) &&
            SUCCEEDED(conv->Initialize(sc, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
            BITMAPINFO bi = {};
            bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
            bi.bmiHeader.biWidth = tw;
            bi.bmiHeader.biHeight = -th;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            void* bits = nullptr;
            bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (bmp && FAILED(conv->CopyPixels(nullptr, tw * 4, tw * 4 * th, (BYTE*)bits))) { DeleteObject(bmp); bmp = nullptr; }
        }
        if (conv) conv->Release();
        if (sc) sc->Release();
    }
    src->Release();
    return bmp;
}

// ---------------------------------------------------------------------------
// Tracks

static unsigned DirtyMask(const Track& t) {
    unsigned m = 0;
    for (int f = 0; f < F_COUNT; f++) if (t.cur.v[f] != t.orig.v[f]) m |= 1u << f;
    return m;
}
static bool IsDirty(const Track& t) {
    return DirtyMask(t) || t.coverOp == COVER_SET || (t.coverOp == COVER_REMOVE && t.hasCover);
}
static int DirtyCount() {
    int n = 0;
    for (auto& t : g_tracks) n += IsDirty(t);
    return n;
}

static bool IsUntaggable(const wchar_t* name) {
    const wchar_t* d = wcsrchr(name, L'.');
    return d && (!_wcsicmp(d, L".webm") || !_wcsicmp(d, L".weba") || !_wcsicmp(d, L".mka"));
}

static void CollectAudio(const std::wstring& root, std::vector<std::wstring>& out, int& skipped) {
    std::vector<std::wstring> stack = { root };
    while (!stack.empty()) {
        std::wstring dir = stack.back();
        stack.pop_back();
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                    FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.cFileName[0] == L'.' && (!fd.cFileName[1] || (fd.cFileName[1] == L'.' && !fd.cFileName[2]))) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            std::wstring p = dir + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) stack.push_back(p);
            else if (FormatOf(fd.cFileName) != FMT_NONE) out.push_back(p);
            else if (IsUntaggable(fd.cFileName)) skipped++;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
}

static void SetStatus(const std::wstring& s);
static void RefreshAll();

// Adds files not already listed; returns the track indices added.
static std::vector<int> AddFiles(std::vector<std::wstring> paths) {
    std::sort(paths.begin(), paths.end(), [](const std::wstring& a, const std::wstring& b) {
        return StrCmpLogicalW(a.c_str(), b.c_str()) < 0;
    });
    std::vector<std::wstring> have;
    for (auto& t : g_tracks) have.push_back(Lower(t.path));
    std::sort(have.begin(), have.end());
    std::vector<int> added;
    for (auto& p : paths) {
        if (std::binary_search(have.begin(), have.end(), Lower(p))) continue;
        Track t;
        t.path = p;
        t.fmt = FormatOf(p.c_str());
        t.bad = !ReadTags(p.c_str(), t.fmt, t.orig, t.hasCover, nullptr);
        t.cur = t.orig;
        added.push_back((int)g_tracks.size());
        g_rows.push_back((int)g_tracks.size());
        g_tracks.push_back(std::move(t));
    }
    return added;
}

// ---------------------------------------------------------------------------
// yt-dlp .info.json (top-level scalar fields only)

typedef std::vector<std::pair<std::string, std::wstring>> Info;

static void JWs(const char*& p, const char* e) { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++; }
static void Utf8Put(std::string& o, uint32_t c) {
    if (c < 0x80) o += (char)c;
    else if (c < 0x800) { o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { o += (char)(0xE0 | c >> 12); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
    else { o += (char)(0xF0 | c >> 18); o += (char)(0x80 | ((c >> 12) & 63)); o += (char)(0x80 | ((c >> 6) & 63)); o += (char)(0x80 | (c & 63)); }
}
static bool JStr(const char*& p, const char* e, std::string* out) {
    if (p >= e || *p != '"') return false;
    p++;
    while (p < e && *p != '"') {
        if (*p != '\\') { if (out) *out += *p; p++; continue; }
        if (++p >= e) return false;
        char c = *p++;
        if (c == 'u') {
            if (e - p < 4) return false;
            uint32_t u = (uint32_t)strtoul(std::string(p, 4).c_str(), nullptr, 16);
            p += 4;
            if (u >= 0xD800 && u < 0xDC00 && e - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                uint32_t lo = (uint32_t)strtoul(std::string(p + 2, 4).c_str(), nullptr, 16);
                if (lo >= 0xDC00 && lo < 0xE000) { u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00); p += 6; }
            }
            if (out) Utf8Put(*out, u);
        } else if (out) {
            *out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' ? '\b' : c == 'f' ? '\f' : c;
        }
    }
    if (p >= e) return false;
    p++;
    return true;
}
static bool JVal(const char*& p, const char* e, int depth, Info* top, const std::string* key) {
    JWs(p, e);
    if (p >= e || depth > 64) return false;
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        bool obj = *p == '{';
        p++;
        JWs(p, e);
        if (p < e && *p == close) { p++; return true; }
        while (p < e) {
            std::string k;
            if (obj) {
                JWs(p, e);
                if (!JStr(p, e, &k)) return false;
                JWs(p, e);
                if (p >= e || *p != ':') return false;
                p++;
            }
            if (!JVal(p, e, depth + 1, top, obj && depth == 0 ? &k : nullptr)) return false;
            JWs(p, e);
            if (p < e && *p == ',') { p++; continue; }
            if (p < e && *p == close) { p++; return true; }
            return false;
        }
        return false;
    }
    if (*p == '"') {
        std::string s;
        if (!JStr(p, e, key ? &s : nullptr)) return false;
        if (key) top->push_back({ *key, FromUtf8(s) });
        return true;
    }
    const char* st = p;
    while (p < e && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' && *p != '\r') p++;
    std::string lit(st, p);
    if (key && lit != "null" && lit != "true" && lit != "false") {
        if (lit.size() > 2 && lit.compare(lit.size() - 2, 2, ".0") == 0) lit.resize(lit.size() - 2);
        top->push_back({ *key, FromUtf8(lit) });
    }
    return p > st;
}
static bool LoadInfo(const std::wstring& audio, Info& info) {
    std::wstring stem = Stem(audio);
    for (const std::wstring& dir : { DirOf(audio), InfoDir() }) {
        Bytes b;
        if (!ReadWholeFile(dir + L"\\" + stem + L".info.json", b)) continue;
        const char* p = (const char*)b.data();
        info.clear();
        if (JVal(p, p + b.size(), 0, &info, nullptr)) return true;
    }
    return false;
}
static std::wstring IGet(const Info& in, const char* k) {
    for (auto& kv : in) if (kv.first == k) return Trim(kv.second);
    return {};
}

// ---------------------------------------------------------------------------
// Title / artist clean-up for YouTube-style names

static bool StartsWithI(const std::wstring& s, const wchar_t* pre) { return _wcsnicmp(s.c_str(), pre, wcslen(pre)) == 0; }

static std::wstring CollapseSpaces(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        if (c == L' ' && (o.empty() || o.back() == L' ')) continue;
        o += c;
    }
    return Trim(o);
}

static bool IsJunk(std::wstring inner) {
    inner = Lower(Trim(inner));
    static const wchar_t* const contains[] = { L"official", L"lyric", L"video", L"audio", L"visuali", L"clip officiel",
                                               L"full album", L"music vid", L"color coded" };
    for (auto* k : contains) if (inner.find(k) != std::wstring::npos) return true;
    static const wchar_t* const whole[] = { L"hd", L"hq", L"4k", L"mv", L"m/v", L"1080p", L"720p", L"explicit", L"lyrics", L"audio" };
    for (auto* k : whole) if (inner == k) return true;
    return false;
}

static std::wstring CleanTitle(std::wstring s) {
    static const wchar_t opens[] = L"([\x3010", closes[] = L")]\x3011";
    for (int pass = 0; pass < 8; pass++) {
        bool changed = false;
        for (int k = 0; k < 3; k++) {
            size_t a = 0;
            while ((a = s.find(opens[k], a)) != std::wstring::npos) {
                size_t b = s.find(closes[k], a + 1);
                if (b == std::wstring::npos) break;
                if (IsJunk(s.substr(a + 1, b - a - 1))) { s.erase(a, b - a + 1); changed = true; }
                else a = b + 1;
            }
        }
        if (!changed) break;
    }
    for (const wchar_t* sep : { L" | ", L" // " }) {
        size_t p = s.find(sep);
        if (p != std::wstring::npos && IsJunk(s.substr(p + wcslen(sep)))) s.erase(p);
    }
    return CollapseSpaces(s);
}

static std::wstring CleanArtist(std::wstring a) {
    a = Trim(a);
    for (const wchar_t* suf : { L" - Topic", L"VEVO", L" Official" }) {
        size_t n = wcslen(suf);
        if (a.size() > n && a.compare(a.size() - n, n, suf) == 0) a = Trim(a.substr(0, a.size() - n));
    }
    return a;
}

// Splits "Artist - Title". Returns false when there's no separator, or the right side is a version tag ("Live", ...).
static bool SplitArtistTitle(const std::wstring& s, std::wstring& left, std::wstring& right) {
    for (const wchar_t* sep : { L" - ", L" \x2013 ", L" \x2014 ", L" ~ " }) {
        size_t p = s.find(sep);
        if (p == std::wstring::npos || p == 0) continue;
        std::wstring r = Trim(s.substr(p + wcslen(sep)));
        static const wchar_t* const version[] = { L"live", L"remaster", L"acoustic", L"remix", L"demo", L"version",
                                                  L"edit", L"mix", L"instrumental", L"bonus", L"mono", L"stereo",
                                                  L"radio", L"extended", L"original", L"unplugged", L"session" };
        for (auto* v : version) if (StartsWithI(r, v)) return false;
        if (r.empty()) return false;
        left = Trim(s.substr(0, p));
        right = r;
        return true;
    }
    return false;
}

// Strips "01 - " / "01. " / "01 " style prefixes; returns the number (0 if none).
static int StripTrackPrefix(std::wstring& s) {
    size_t i = 0;
    while (i < s.size() && i < 3 && iswdigit(s[i])) i++;
    if (!i || i >= s.size()) return 0;
    size_t j = i;
    while (j < s.size() && (s[j] == L' ' || s[j] == L'.' || s[j] == L'-' || s[j] == L'_' || s[j] == L')')) j++;
    if (j == i || j >= s.size()) return 0;
    int n = _wtoi(s.substr(0, i).c_str());
    s = s.substr(j);
    return n;
}

// Downloads are named "<title> [pz-<id>]" until they're finished, so yt-dlp never finds (and skips, or re-tags) a song
// that's already in the folder. Returns the name without that mark.
static std::wstring StripDlMark(const std::wstring& stem) {
    size_t p = stem.rfind(L" [pz-");
    return p == std::wstring::npos || !p || stem.back() != L']' ? stem : stem.substr(0, p);
}

// The link box's links: one per line, without blanks and repeats.
static std::vector<std::wstring> SplitLinks(const std::wstring& text) {
    std::vector<std::wstring> out;
    for (size_t p = 0; p < text.size();) {
        size_t e = std::min(text.find_first_of(L"\r\n", p), text.size());
        std::wstring l = Trim(text.substr(p, e - p));
        l.erase(std::remove(l.begin(), l.end(), L'"'), l.end());  // pasted with quotes around it
        while (!l.empty()) {
            // Two links pasted without Enter between them (but not a link inside a link: "?url=https://", "/https://").
            size_t cut = l.size();
            for (size_t i = 1; i < l.size() && cut == l.size(); i++)
                if ((!l.compare(i, 8, L"https://") || !l.compare(i, 7, L"http://")) && !wcschr(L"/=:?&%", l[i - 1])) cut = i;
            std::wstring one = Trim(l.substr(0, cut));
            if (!one.empty() && std::find(out.begin(), out.end(), one) == out.end()) out.push_back(one);
            l.erase(0, cut);
        }
        p = e + 1;
    }
    return out;
}

// The artist a YouTube Music link is for: "UC..." (a channel ID) or "@handle"; empty for any other link.
static std::wstring ArtistOfLink(const std::wstring& link) {
    size_t p = link.find(L"://");
    std::wstring u = p == std::wstring::npos ? link : link.substr(p + 3);
    static const wchar_t kHost[] = L"music.youtube.com/";
    if (!StartsWithI(u, kHost)) return {};
    u = u.substr(wcslen(kHost));
    for (const wchar_t* pre : { L"channel/", L"browse/" }) if (StartsWithI(u, pre)) { u = u.substr(wcslen(pre)); if (u.compare(0, 2, L"UC")) return {}; }
    u = u.substr(0, u.find_first_of(L"/?#&"));
    return u.size() > 1 && (u[0] == L'@' || (!u.compare(0, 2, L"UC") && u.size() == 24)) ? u : std::wstring();
}

// The yt-dlp fix: fills tags from the .info.json if there is one, then tidies YouTube-style titles.
static void FixTrack(Track& t) {
    Tags& c = t.cur;
    Info in;
    bool have = LoadInfo(t.path, in);
    bool musicTitle = false, trustedArtist = false;
    if (have) {
        std::wstring v;
        if (!(v = IGet(in, "track")).empty()) { c.v[F_TITLE] = v; musicTitle = true; }
        else if (c.v[F_TITLE].empty()) c.v[F_TITLE] = IGet(in, "title");
        if ((v = IGet(in, "artist")).empty()) v = IGet(in, "creator");
        if (!v.empty()) { c.v[F_ARTIST] = v; trustedArtist = true; }
        else if (c.v[F_ARTIST].empty()) {
            if ((v = IGet(in, "uploader")).empty()) v = IGet(in, "channel");
            c.v[F_ARTIST] = v;
        }
        if (!(v = IGet(in, "album")).empty()) c.v[F_ALBUM] = v;
        else if (c.v[F_ALBUM].empty() && !(v = IGet(in, "playlist_title")).empty() && !IGet(in, "playlist_index").empty())
            c.v[F_ALBUM] = CleanTitle(v);
        if (!(v = IGet(in, "album_artist")).empty()) c.v[F_ALBUMARTIST] = v;
        if ((v = IGet(in, "release_year")).empty()) v = IGet(in, "release_date").substr(0, 4);
        if (!v.empty()) c.v[F_YEAR] = v;
        else if (c.v[F_YEAR].empty()) c.v[F_YEAR] = IGet(in, "upload_date").substr(0, 4);
        if ((v = IGet(in, "track_number")).empty()) v = IGet(in, "playlist_index");
        if (!v.empty()) c.v[F_TRACK] = v;
        if (!(v = IGet(in, "disc_number")).empty()) c.v[F_DISC] = v;
    }
    if (c.v[F_TITLE].empty()) c.v[F_TITLE] = StripDlMark(Stem(t.path));
    if (!musicTitle) {
        std::wstring title = c.v[F_TITLE];
        int n = StripTrackPrefix(title);
        if (n && c.v[F_TRACK].empty()) c.v[F_TRACK] = std::to_wstring(n);
        title = CleanTitle(title);
        std::wstring left, right;
        if (SplitArtistTitle(title, left, right)) {
            if (!trustedArtist) { c.v[F_ARTIST] = left; title = right; }
            else if (!_wcsicmp(left.c_str(), CleanArtist(c.v[F_ARTIST]).c_str())) title = right;
        }
        c.v[F_TITLE] = CleanTitle(title);
    }
    c.v[F_ARTIST] = CleanArtist(c.v[F_ARTIST]);
    std::wstring cm = Lower(c.v[F_COMMENT]);
    if (StartsWithI(cm, L"http") && (cm.find(L"youtube.com/") != std::wstring::npos || cm.find(L"youtu.be/") != std::wstring::npos))
        c.v[F_COMMENT].clear();  // the video link yt-dlp puts in the comment
    if (c.v[F_TRACK].empty() && !have) {  // yt-dlp's metadata would have it: "12 Fractures" isn't track 12
        std::wstring stem = Stem(t.path);
        int n = StripTrackPrefix(stem);
        if (n) c.v[F_TRACK] = std::to_wstring(n);
    }
}

// ---------------------------------------------------------------------------
// Filename patterns: "%track% - %artist% - %title%", optionally with folders ("%artist%\%album%\%track% %title%")

static int FieldByKey(const std::wstring& k) {
    for (int f = 0; f < F_COUNT; f++) if (!_wcsicmp(k.c_str(), kFieldKeys[f])) return f;
    return -1;
}

static bool ParseName(const std::wstring& pattern, Track& t) {
    int slashes = 0;
    for (wchar_t c : pattern) slashes += c == L'\\' || c == L'/';
    std::wstring full = t.path.substr(0, t.path.size() - ExtOf(t.path).size());
    for (auto& c : full) if (c == L'/') c = L'\\';
    size_t cut = full.size();
    for (int i = 0; i <= slashes && cut != std::wstring::npos; i++) cut = cut ? full.rfind(L'\\', cut - 1) : std::wstring::npos;
    std::wstring subj = cut == std::wstring::npos ? full : full.substr(cut + 1);
    std::wstring pat = pattern;
    for (auto& c : pat) if (c == L'/') c = L'\\';
    struct Tok { bool var; std::wstring s; };
    std::vector<Tok> toks;
    for (size_t i = 0; i < pat.size();) {
        if (pat[i] == L'%') {
            size_t e = pat.find(L'%', i + 1);
            if (e != std::wstring::npos) { toks.push_back({ true, pat.substr(i + 1, e - i - 1) }); i = e + 1; continue; }
        }
        size_t e = pat.find(L'%', i + 1);
        if (e == std::wstring::npos) e = pat.size();
        toks.push_back({ false, pat.substr(i, e - i) });
        i = e;
    }
    Tags out = t.cur;
    size_t pos = 0;
    for (size_t k = 0; k < toks.size(); k++) {
        if (!toks[k].var) {
            if (_wcsnicmp(subj.c_str() + pos, toks[k].s.c_str(), toks[k].s.size())) return false;
            pos += toks[k].s.size();
            continue;
        }
        int f = FieldByKey(toks[k].s);
        size_t end;
        if (f == F_TRACK || f == F_DISC || f == F_YEAR) {
            end = pos;
            while (end < subj.size() && iswdigit(subj[end])) end++;
            if (end == pos) return false;
        } else if (k + 1 < toks.size() && !toks[k + 1].var) {
            end = subj.find(toks[k + 1].s, pos);
            if (end == std::wstring::npos) return false;
        } else {
            end = k + 1 == toks.size() ? subj.size() : pos;
        }
        std::wstring v = Trim(subj.substr(pos, end - pos));
        if (f == F_TRACK || f == F_DISC) v = std::to_wstring(_wtoi(v.c_str()));
        if (f >= 0) out.v[f] = v;
        pos = end;
    }
    if (pos != subj.size()) return false;
    t.cur = out;
    return true;
}

// Same replacements yt-dlp makes, so renamed files look like downloaded ones.
static std::wstring SafeName(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        switch (c) {
        case L'/': o += L'\x29F8'; break;
        case L'\\': o += L'\x29F9'; break;
        case L':': o += L'\xFF1A'; break;
        case L'?': o += L'\xFF1F'; break;
        case L'*': o += L'\xFF0A'; break;
        case L'"': o += L'\xFF02'; break;
        case L'<': o += L'\xFF1C'; break;
        case L'>': o += L'\xFF1E'; break;
        case L'|': o += L'\xFF5C'; break;
        default: if (c >= 32) o += c;
        }
    }
    while (!o.empty() && (o.back() == L'.' || o.back() == L' ')) o.pop_back();
    return Trim(o);
}

// Finds the first of the words at or after 'from', case-insensitively. Returns its position and length.
static size_t FindAnyI(const std::wstring& s, std::initializer_list<const wchar_t*> words, size_t& len, size_t from = 0) {
    std::wstring l = Lower(s);
    size_t best = std::wstring::npos;
    for (const wchar_t* w : words) {
        size_t p = l.find(w, from);
        if (p < best) { best = p; len = wcslen(w); }
    }
    return best;
}

// "Title - Artist" or "Title - Artist ft. A, B". Featured artists come from the artist tag ("Main feat. A",
// "Main, A, B" as YouTube Music joins them) and from a "(feat. A)" / "[ft. A]" in the title, which is dropped.
static std::wstring SongFileName(std::wstring title, std::wstring artist) {
    std::vector<std::wstring> feats;
    auto addFeats = [&](const std::wstring& list) {
        std::wstring s = list;
        size_t n;
        for (size_t p; (p = FindAnyI(s, { L" & " }, n)) != std::wstring::npos;) s.replace(p, n, L", ");
        for (size_t a = 0; a <= s.size();) {
            size_t b = s.find(L',', a);
            if (b == std::wstring::npos) b = s.size();
            std::wstring f = Trim(s.substr(a, b - a));
            bool dup = f.empty();
            for (auto& g : feats) dup = dup || !_wcsicmp(g.c_str(), f.c_str());
            if (!dup) feats.push_back(f);
            a = b + 1;
        }
    };
    title = Trim(title);
    for (size_t from = 0;;) {
        size_t n, p = FindAnyI(title, { L"(feat. ", L"(feat ", L"(ft. ", L"(ft ", L"(featuring ", L"(with ",
                                         L"[feat. ", L"[feat ", L"[ft. ", L"[ft ", L"[featuring ", L"[with " }, n, from);
        if (p == std::wstring::npos) break;
        size_t e = title.find(title[p] == L'(' ? L')' : L']', p);
        if (e == std::wstring::npos) break;
        addFeats(title.substr(p + n, e - p - n));
        title = CollapseSpaces(title.erase(p, e - p + 1));
        from = p;
    }
    artist = CleanArtist(artist);
    std::wstring main = artist;
    size_t n, p = FindAnyI(artist, { L" feat. ", L" feat ", L" ft. ", L" ft ", L" featuring " }, n);
    if (p != std::wstring::npos) { main = Trim(artist.substr(0, p)); addFeats(artist.substr(p + n)); }
    size_t comma = main.find(L", ");
    if (comma != std::wstring::npos) {
        std::vector<std::wstring> keep;
        keep.swap(feats);
        addFeats(main.substr(comma + 2));
        for (auto& f : keep) {
            bool dup = false;
            for (auto& g : feats) dup = dup || !_wcsicmp(g.c_str(), f.c_str());
            if (!dup) feats.push_back(f);
        }
        main = Trim(main.substr(0, comma));
    }
    if (title.empty()) return {};
    std::wstring o = title;
    if (!main.empty()) o += L" - " + main;
    bool first = true;
    for (auto& f : feats) {
        if (!_wcsicmp(f.c_str(), main.c_str())) continue;
        o += first ? L" ft. " : L", ";
        o += f;
        first = false;
    }
    return o;
}

static std::wstring BuildName(const std::wstring& pattern, const Track& t) {
    std::wstring o;
    for (size_t i = 0; i < pattern.size();) {
        if (pattern[i] == L'%') {
            size_t e = pattern.find(L'%', i + 1);
            if (e != std::wstring::npos) {
                std::wstring k = pattern.substr(i + 1, e - i - 1);
                int f = FieldByKey(k);
                std::wstring v;
                if (f == F_TRACK) {
                    int n = LeadingInt(t.cur.v[F_TRACK]);
                    if (n) { wchar_t b[16]; swprintf(b, 16, L"%02d", n); v = b; }
                } else if (f == F_DISC) {
                    int n = LeadingInt(t.cur.v[F_DISC]);
                    if (n) v = std::to_wstring(n);
                } else if (f >= 0) {
                    v = t.cur.v[f];
                } else if (!_wcsicmp(k.c_str(), L"filename")) {
                    v = Stem(t.path);
                }
                if (v.empty()) return {};
                o += SafeName(v);
                i = e + 1;
                continue;
            }
        }
        o += pattern[i] == L'/' ? L'\\' : pattern[i];
        i++;
    }
    return o;
}

// ---------------------------------------------------------------------------
// Selection helpers

static std::vector<int> SelRows() {
    std::vector<int> r;
    for (int i = ListView_GetNextItem(g_list, -1, LVNI_SELECTED); i >= 0; i = ListView_GetNextItem(g_list, i, LVNI_SELECTED))
        r.push_back(i);
    return r;
}
static std::vector<int> SelTracks() {
    std::vector<int> r;
    for (int row : SelRows()) if (row < (int)g_rows.size()) r.push_back(g_rows[row]);
    return r;
}
static void SelectTracks(const std::vector<int>& tracks) {
    ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    bool first = true;
    for (size_t row = 0; row < g_rows.size(); row++) {
        if (std::find(tracks.begin(), tracks.end(), g_rows[row]) == tracks.end()) continue;
        ListView_SetItemState(g_list, (int)row, LVIS_SELECTED | (first ? LVIS_FOCUSED : 0), LVIS_SELECTED | LVIS_FOCUSED);
        if (first) ListView_EnsureVisible(g_list, (int)row, FALSE);
        first = false;
    }
}

// ---------------------------------------------------------------------------
// Fields, cover preview, status

static void UpdateSaveButton();

static void SetStatus(const std::wstring& s) {
    g_status = s;
    InvalidateRect(g_wnd, &g_statusRect, FALSE);
}

static std::shared_ptr<Cover> CoverOf(const Track& t) {
    if (t.coverOp == COVER_SET) return t.cover;
    if (t.coverOp == COVER_REMOVE || !t.hasCover) return nullptr;
    auto c = std::make_shared<Cover>();
    Tags tmp;
    bool has;
    if (!ReadTags(t.path.c_str(), t.fmt, tmp, has, c.get()) || c->data.empty()) return nullptr;
    return c;
}

static void UpdateCoverView() {
    if (g_coverBmp) DeleteObject(g_coverBmp);
    g_coverBmp = nullptr;
    g_coverInfo.clear();
    std::vector<int> sel = SelTracks();
    if (!sel.empty()) {
        const Track& t = g_tracks[sel[0]];
        auto c = CoverOf(t);
        if (c) {
            UINT ow = 0, oh = 0;
            g_coverBmp = MakeThumb(c->data, g_coverRect.right - g_coverRect.left, g_coverW, g_coverH, ow, oh);
            g_coverInfo = std::to_wstring(ow) + L"\x00D7" + std::to_wstring(oh) + (c->mime == "image/png" ? L" PNG" : L" JPEG");
            if (ow != oh) g_coverInfo += L" \x00B7 not square";
        } else {
            g_coverInfo = L"No cover";
        }
        for (int i : sel) {
            const Track& o = g_tracks[i];
            if (o.coverOp != t.coverOp || o.cover != t.cover || o.hasCover != t.hasCover) { g_coverInfo += L" \x00B7 varies"; break; }
        }
        if (t.coverOp == COVER_SET || (t.coverOp == COVER_REMOVE && t.hasCover)) g_coverInfo += L" \x00B7 unsaved";
    }
    InvalidateRect(g_wnd, &g_coverRect, FALSE);
    InvalidateRect(g_wnd, &g_coverInfoRect, FALSE);
}

static void FillFields(int only = -1) {
    g_filling = true;
    std::vector<int> sel = SelTracks();
    for (int f = 0; f < F_COUNT; f++) {
        if (only >= 0 && f != only) continue;
        const wchar_t* text = L"";
        g_mixed[f] = false;
        if (!sel.empty()) {
            text = g_tracks[sel[0]].cur.v[f].c_str();
            for (int i : sel) if (g_tracks[i].cur.v[f] != g_tracks[sel[0]].cur.v[f]) { g_mixed[f] = true; break; }
            if (g_mixed[f]) text = L"";
        }
        SetWindowTextW(g_edit[f], text);
        // Title and artist have no label above them, so their cue banner names them.
        const wchar_t* cue = g_mixed[f] ? L"Multiple values" : sel.empty() || f > F_ARTIST ? L"" : kFieldNames[f];
        SendMessageW(g_edit[f], EM_SETCUEBANNER, TRUE, (LPARAM)cue);
        EnableWindow(g_edit[f], !sel.empty());
    }
    g_filling = false;
    if (only < 0) UpdateCoverView();
}

static void RefreshAll() {
    ListView_SetItemCountEx(g_list, (int)g_rows.size(), LVSICF_NOSCROLL | LVSICF_NOINVALIDATEALL);
    InvalidateRect(g_list, nullptr, FALSE);
    UpdateSaveButton();
    InvalidateRect(g_wnd, &g_statusRect, FALSE);
    InvalidateRect(g_wnd, &g_headRect, FALSE);
}

static void OnFieldEdited(int f) {
    if (g_filling) return;
    int len = GetWindowTextLengthW(g_edit[f]);
    std::wstring v(len, L'\0');
    if (len) GetWindowTextW(g_edit[f], &v[0], len + 1);
    std::vector<int> sel = SelTracks();
    for (int i : sel) g_tracks[i].cur.v[f] = v;
    if (g_mixed[f]) { g_mixed[f] = false; SendMessageW(g_edit[f], EM_SETCUEBANNER, TRUE, (LPARAM)(f <= F_ARTIST ? kFieldNames[f] : L"")); }
    RefreshAll();
}

// ---------------------------------------------------------------------------
// Modal text prompt (pattern / URL input)

static HWND g_promptWnd, g_promptEdit;
static int g_promptResult;

static LRESULT CALLBACK PromptProc(HWND h, UINT m, WPARAM w, LPARAM l);

static void FillRound(HDC dc, const RECT& r, COLORREF fill, COLORREF border, int rad) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

// Button look (low byte of GWLP_USERDATA) and the surface it sits on (next byte), so corners blend in.
enum { BTN_GHOST, BTN_ACCENT, BTN_FILLED, BTN_LINK };
enum { ON_BASE, ON_FIELD, ON_CARD };

static void SetButtonLook(HWND b, int look, int on = -1) {
    LONG_PTR v = GetWindowLongPtrW(b, GWLP_USERDATA);
    if (on < 0) on = (int)((v >> 8) & 0xFF);
    SetWindowLongPtrW(b, GWLP_USERDATA, look | (on << 8));
    InvalidateRect(b, nullptr, FALSE);
}

// Segoe Fluent Icons / MDL2 Assets glyphs (both ship with Windows).
static wchar_t GlyphOf(int id) {
    switch (id) {
    case IDC_OPEN: return 0xE8B7;          // folder
    case IDC_DOWNLOAD: return 0xE896;      // download (DrawButtonItem swaps in stop / sync)
    case IDC_SETTINGS: return 0xE713;      // gear
    case IDC_PAUSE: return 0xE769;         // pause (DrawButtonItem swaps in play)
    case IDC_FIX: return 0xE945;           // lightning
    case IDC_NUMBER: return 0xE8CB;        // sort
    case IDC_PARSE: return 0xE8EC;         // tag
    case IDC_RENAME: return 0xE8AC;        // rename
    case IDC_REVERT: return 0xE7A7;        // undo
    case IDC_COVER_LOAD: return 0xE8B9;    // picture
    case IDC_COVER_PASTE: return 0xE77F;   // paste
    case IDC_COVER_SQUARE: return 0xE7A8;  // crop
    case IDC_COVER_REMOVE: return 0xE74D;  // delete
    }
    return 0;
}

static void DrawButtonItem(const DRAWITEMSTRUCT* d) {
    wchar_t text[64];
    GetWindowTextW(d->hwndItem, text, 64);
    bool hot = g_hot == d->hwndItem, down = d->itemState & ODS_SELECTED, dis = d->itemState & ODS_DISABLED;
    LONG_PTR ud = GetWindowLongPtrW(d->hwndItem, GWLP_USERDATA);
    int look = (int)(ud & 0xFF), on = (int)((ud >> 8) & 0xFF), id = (int)d->CtlID;
    COLORREF bg = on == ON_FIELD ? C_FIELD : on == ON_CARD ? C_CARD : C_BG, fill = bg, fg = C_SUB;
    if (look == BTN_ACCENT && !dis) {
        fill = hot || down ? C_ACCENT_HOT : C_ACCENT;
        fg = RGB(12, 12, 14);
    } else if (look == BTN_FILLED) {
        fill = dis ? C_BTN : down ? C_BTN_DOWN : hot ? C_BTN_HOT : C_BTN;
        if (hot) fg = C_TEXT;
    } else if (!dis) {
        if (hot || down) fill = down ? C_BTN_DOWN : C_BTN_HOT;
        fg = look == BTN_LINK ? (hot ? C_ACCENT_HOT : C_ACCENT) : hot ? C_TEXT : C_SUB;
    }
    if (dis) fg = C_OFF;
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    HBRUSH bb = CreateSolidBrush(bg);
    FillRect(dc, &r, bb);
    DeleteObject(bb);
    if (fill != bg) FillRound(dc, r, fill, fill, S(10));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, fg);
    HFONT tf = look == BTN_ACCENT || look == BTN_LINK ? g_fontBold : g_font;
    wchar_t glyph[2] = { GlyphOf(id), 0 };
    if (id == IDC_DOWNLOAD && !wcscmp(text, L"Stop")) glyph[0] = 0xE71A;                    // stop
    else if (id == IDC_DOWNLOAD && wcscmp(text, L"Download")) glyph[0] = 0xE895;            // sync: setting up
    else if (id == IDC_PAUSE && !wcscmp(text, L"Resume")) glyph[0] = 0xE768;                // play
    if (glyph[0]) {
        // Icon + label, centred as a group; icon only when the label doesn't fit (or the button is square).
        HGDIOBJ of = SelectObject(dc, g_fontIcon);
        SIZE gs, ts = {};
        GetTextExtentPoint32W(dc, glyph, 1, &gs);
        SelectObject(dc, tf);
        GetTextExtentPoint32W(dc, text, (int)wcslen(text), &ts);
        int w = r.right - r.left, gap = S(8);
        bool iconOnly = gs.cx + gap + ts.cx + S(20) > w;
        int x = r.left + (w - (iconOnly ? gs.cx : gs.cx + gap + ts.cx)) / 2;
        RECT gr = { x, r.top, x + gs.cx, r.bottom };
        SelectObject(dc, g_fontIcon);
        DrawTextW(dc, glyph, 1, &gr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOCLIP);
        if (!iconOnly) {
            RECT tr = { x + gs.cx + gap, r.top, r.right, r.bottom };
            SelectObject(dc, tf);
            DrawTextW(dc, text, -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(dc, of);
        return;
    }
    HGDIOBJ of = SelectObject(dc, tf);
    DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, of);
}

static LRESULT CALLBACK ButtonSubclass(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_MOUSEMOVE && g_hot != h) {
        HWND old = g_hot;
        g_hot = h;
        if (old) InvalidateRect(old, nullptr, FALSE);
        InvalidateRect(h, nullptr, FALSE);
        TRACKMOUSEEVENT t = { sizeof(t), TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
    } else if (m == WM_MOUSELEAVE && g_hot == h) {
        g_hot = nullptr;
        InvalidateRect(h, nullptr, FALSE);
    }
    return DefSubclassProc(h, m, w, l);
}

static HWND MakeButton(HWND parent, const wchar_t* text, int id, int look = BTN_GHOST, int on = ON_BASE) {
    HWND b = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 10, 10, parent,
                             (HMENU)(INT_PTR)id, g_inst, nullptr);
    SetWindowLongPtrW(b, GWLP_USERDATA, look | (on << 8));
    SetWindowSubclass(b, ButtonSubclass, 1, 0);
    return b;
}

// Ctrl+Backspace in a text box (an edit control would type U+007F, a box): deletes the selection, or the
// word before the caret with the spaces after it; a run of punctuation counts as a word. At the start of a
// line of the link box it joins the line to the one above.
static void DeleteWord(HWND edit) {
    DWORD a = 0, b = 0;
    SendMessageW(edit, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
    if (a == b) {
        std::wstring t(GetWindowTextLengthW(edit) + 1, L'\0');
        t.resize(GetWindowTextW(edit, &t[0], (int)t.size()));
        auto word = [](wchar_t c) { return c >= 0x80 || c == '_' || c == '\'' || (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z'); };
        auto space = [](wchar_t c) { return c == ' ' || c == '\r' || c == '\n'; };
        if (a > t.size()) a = (DWORD)t.size();
        if (a && t[a - 1] == '\n') a -= a > 1 && t[a - 2] == '\r' ? 2 : 1;
        else {
            while (a && t[a - 1] == ' ') a--;
            if (a && !space(t[a - 1]))
                for (bool kind = word(t[a - 1]); a && !space(t[a - 1]) && word(t[a - 1]) == kind;) a--;
        }
        if (a == b) return;
        SendMessageW(edit, EM_SETSEL, a, b);
    }
    SendMessageW(edit, EM_REPLACESEL, TRUE, (LPARAM)L"");
    SendMessageW(edit, EM_SCROLLCARET, 0, 0);
}

static bool IsDeleteWord(const MSG& msg) { return msg.message == WM_KEYDOWN && msg.wParam == VK_BACK && GetKeyState(VK_CONTROL) < 0; }

static bool Prompt(const wchar_t* title, const wchar_t* hint, std::wstring& text) {
    RECT wr;
    GetWindowRect(g_wnd, &wr);
    int w = S(560), h = S(200);
    int x = (wr.left + wr.right - w) / 2, y = wr.top + S(120);
    g_promptWnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, L"PretzPrompt", title,
                                  WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, w, h, g_wnd, nullptr, g_inst, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_promptWnd, 20, &dark, sizeof(dark));
    RECT cr;
    GetClientRect(g_promptWnd, &cr);
    int pad = S(16), cw = cr.right - 2 * pad;
    HWND lbl = CreateWindowExW(0, L"STATIC", hint, WS_CHILD | WS_VISIBLE, pad, pad, cw, S(40), g_promptWnd, nullptr, g_inst, nullptr);
    g_promptEdit = CreateWindowExW(0, L"EDIT", text.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                   pad + S(8), pad + S(50), cw - S(16), S(20), g_promptWnd, (HMENU)50, g_inst, nullptr);
    HWND ok = MakeButton(g_promptWnd, L"OK", IDOK, BTN_ACCENT), cancel = MakeButton(g_promptWnd, L"Cancel", IDCANCEL, BTN_FILLED);
    int by = cr.bottom - pad - S(32);
    MoveWindow(cancel, cr.right - pad - S(100), by, S(100), S(32), FALSE);
    MoveWindow(ok, cr.right - pad - S(208), by, S(100), S(32), FALSE);
    for (HWND c : { lbl, g_promptEdit, ok, cancel }) SendMessageW(c, WM_SETFONT, (WPARAM)(c == lbl ? g_fontSmall : g_font), 0);
    SendMessageW(g_promptEdit, EM_SETSEL, 0, -1);
    EnableWindow(g_wnd, FALSE);
    ShowWindow(g_promptWnd, SW_SHOW);
    SetFocus(g_promptEdit);
    g_promptResult = 0;
    MSG msg;
    while (!g_promptResult && GetMessageW(&msg, nullptr, 0, 0)) {
        if (msg.message == WM_KEYDOWN && msg.wParam == 'A' && GetKeyState(VK_CONTROL) < 0 && msg.hwnd == g_promptEdit) {
            SendMessageW(g_promptEdit, EM_SETSEL, 0, -1);
            continue;
        }
        if (IsDeleteWord(msg) && msg.hwnd == g_promptEdit) { DeleteWord(g_promptEdit); continue; }
        if (IsDialogMessageW(g_promptWnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (msg.message == WM_QUIT) PostQuitMessage((int)msg.wParam);
    if (g_promptResult == IDOK) {
        int len = GetWindowTextLengthW(g_promptEdit);
        text.assign(len, L'\0');
        if (len) GetWindowTextW(g_promptEdit, &text[0], len + 1);
    }
    EnableWindow(g_wnd, TRUE);
    DestroyWindow(g_promptWnd);
    g_promptWnd = nullptr;
    SetForegroundWindow(g_wnd);
    return g_promptResult == IDOK;
}

// Settings: rows of label + a chip that cycles its value on click (like the format chip), then the extra yt-dlp
// arguments. Shown in the prompt's window class; PromptProc forwards chip clicks (IDs 60+) to SettingsChip.
static int s_art;
static bool s_crop, s_rename;
static HWND s_chip[3], s_updBtn;
static bool g_updating, g_relaunch;
static void CheckForUpdates();
static const int kArtSizes[] = { 0, 256, 512, 800, 1200, kArtMax };

static void SettingsChipText() {
    std::wstring art = s_art == 0 ? L"Off" : s_art == kArtMax ? L"Original" : std::to_wstring(s_art) + L" \x00D7 " + std::to_wstring(s_art);
    const wchar_t* t[3] = { art.c_str(), s_crop ? L"On" : L"Off", s_rename ? L"On" : L"Off" };
    for (int i = 0; i < 3; i++) { SetWindowTextW(s_chip[i], t[i]); InvalidateRect(s_chip[i], nullptr, FALSE); }
}
static void SettingsChip(int i) {
    if (i == 0) {
        int n = sizeof(kArtSizes) / sizeof(kArtSizes[0]), k = 0;
        while (k < n && kArtSizes[k] != s_art) k++;
        s_art = kArtSizes[(k + 1) % n];
    } else if (i == 1) s_crop = !s_crop;
    else s_rename = !s_rename;
    SettingsChipText();
}

static void ShowSettings() {
    s_art = g_artSize;
    s_crop = g_cropThumbs;
    s_rename = g_dlRename;
    RECT wr;
    GetWindowRect(g_wnd, &wr);
    int w = S(600), h = S(366);
    int x = (wr.left + wr.right - w) / 2, y = wr.top + S(90);
    g_promptWnd = CreateWindowExW(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT, L"PretzPrompt", L"Settings",
                                  WS_POPUP | WS_CAPTION | WS_SYSMENU, x, y, w, h, g_wnd, nullptr, g_inst, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(g_promptWnd, 20, &dark, sizeof(dark));
    RECT cr;
    GetClientRect(g_promptWnd, &cr);
    int pad = S(20), cw = cr.right - 2 * pad, chipW = S(130), rowH = S(46);
    struct Row { const wchar_t* name; const wchar_t* hint; };
    const Row rows[3] = {
        { L"Album art from YouTube Music", L"Cover size for downloaded songs. Off keeps the video thumbnail." },
        { L"Square-crop video thumbnails", L"No album art? Crop the 16:9 video thumbnail to a square." },
        { L"Rename downloads", L"Name new files \"Title - Artist\" after saving their tags" },
    };
    std::vector<HWND> small, big;
    int yy = pad;
    for (int i = 0; i < 3; i++) {
        big.push_back(CreateWindowExW(0, L"STATIC", rows[i].name, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, pad, yy, cw - chipW - S(12), S(20),
                                      g_promptWnd, (HMENU)(INT_PTR)(70 + i), g_inst, nullptr));
        small.push_back(CreateWindowExW(0, L"STATIC", rows[i].hint, WS_CHILD | WS_VISIBLE | SS_NOPREFIX, pad, yy + S(20), cw - chipW - S(12),
                                        S(18), g_promptWnd, nullptr, g_inst, nullptr));
        s_chip[i] = MakeButton(g_promptWnd, L"", 60 + i, BTN_FILLED);
        MoveWindow(s_chip[i], cr.right - pad - chipW, yy + S(4), chipW, S(32), FALSE);
        yy += rowH + S(8);
    }
    big.push_back(CreateWindowExW(0, L"STATIC", L"Extra yt-dlp arguments", WS_CHILD | WS_VISIBLE, pad, yy, cw, S(20), g_promptWnd,
                                  (HMENU)74, g_inst, nullptr));
    g_promptEdit = CreateWindowExW(0, L"EDIT", g_ytArgs.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                   pad + S(8), yy + S(32), cw - S(16), S(20), g_promptWnd, (HMENU)50, g_inst, nullptr);
    SendMessageW(g_promptEdit, EM_SETCUEBANNER, TRUE, (LPARAM)L"e.g. --cookies-from-browser firefox");
    HWND ok = MakeButton(g_promptWnd, L"OK", IDOK, BTN_ACCENT), cancel = MakeButton(g_promptWnd, L"Cancel", IDCANCEL, BTN_FILLED);
    int by = cr.bottom - pad - S(32);
    MoveWindow(cancel, cr.right - pad - S(100), by, S(100), S(32), FALSE);
    MoveWindow(ok, cr.right - pad - S(208), by, S(100), S(32), FALSE);
    s_updBtn = MakeButton(g_promptWnd, g_updating ? L"Checking\x2026" : L"Check for updates", 65, BTN_FILLED);
    MoveWindow(s_updBtn, pad, by, S(170), S(32), FALSE);
    for (HWND c : small) SendMessageW(c, WM_SETFONT, (WPARAM)g_fontSmall, 0);
    for (HWND c : big) SendMessageW(c, WM_SETFONT, (WPARAM)g_font, 0);
    for (HWND c : { g_promptEdit, ok, cancel, s_chip[0], s_chip[1], s_chip[2], s_updBtn }) SendMessageW(c, WM_SETFONT, (WPARAM)g_font, 0);
    SettingsChipText();
    EnableWindow(g_wnd, FALSE);
    ShowWindow(g_promptWnd, SW_SHOW);
    SetFocus(ok);
    g_promptResult = 0;
    MSG msg;
    while (!g_promptResult && GetMessageW(&msg, nullptr, 0, 0)) {
        if (IsDeleteWord(msg) && msg.hwnd == g_promptEdit) { DeleteWord(g_promptEdit); continue; }
        if (IsDialogMessageW(g_promptWnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (msg.message == WM_QUIT) PostQuitMessage((int)msg.wParam);
    if (g_promptResult == IDOK) {
        int len = GetWindowTextLengthW(g_promptEdit);
        std::wstring a(len, L'\0');
        if (len) GetWindowTextW(g_promptEdit, &a[0], len + 1);
        g_ytArgs = Trim(a);
        g_artSize = s_art;
        g_cropThumbs = s_crop;
        g_dlRename = s_rename;
        SaveSettings();
    }
    EnableWindow(g_wnd, TRUE);
    DestroyWindow(g_promptWnd);
    g_promptWnd = s_updBtn = nullptr;
    SetForegroundWindow(g_wnd);
}

static LRESULT CALLBACK PromptProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_COMMAND:
        if (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL) g_promptResult = LOWORD(w);
        else if (LOWORD(w) >= 60 && LOWORD(w) < 64) SettingsChip(LOWORD(w) - 60);
        else if (LOWORD(w) == 65) CheckForUpdates();
        return 0;
    case WM_CLOSE: g_promptResult = IDCANCEL; return 0;
    case WM_DRAWITEM: DrawButtonItem((const DRAWITEMSTRUCT*)l); return TRUE;
    case WM_CTLCOLORSTATIC: {
        int cid = GetDlgCtrlID((HWND)l);
        SetTextColor((HDC)w, cid >= 70 && cid < 75 ? C_TEXT : C_DIM);
        SetBkColor((HDC)w, C_BG);
        return (LRESULT)g_brBg;
    }
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, C_TEXT);
        SetBkColor((HDC)w, C_FIELD);
        return (LRESULT)g_brField;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetWindowRect(g_promptEdit, &r);
        MapWindowPoints(nullptr, h, (POINT*)&r, 2);
        InflateRect(&r, S(8), S(7));
        HBRUSH br = CreateSolidBrush(C_FIELD);
        HPEN pen = CreatePen(PS_SOLID, 1, C_ACCENT);
        HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
        RoundRect(dc, r.left, r.top, r.right, r.bottom, S(10), S(10));
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(br);
        DeleteObject(pen);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

// ---------------------------------------------------------------------------
// Actions

static bool ConfirmDiscard(const wchar_t* what) {
    int n = DirtyCount();
    if (!n) return true;
    std::wstring msg = std::to_wstring(n) + L" file" + (n == 1 ? L" has" : L"s have") + L" unsaved changes. Save them before " + what + L"?";
    int r = MessageBoxW(g_wnd, msg.c_str(), L"Pretz", MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return false;
    if (r == IDYES) {
        extern void SaveAll();
        SaveAll();
        return DirtyCount() == 0;
    }
    return true;
}

static void LoadFolder(const std::wstring& dir) {
    g_tracks.clear();
    g_rows.clear();
    g_sortCol = -1;
    std::vector<std::wstring> paths;
    int skipped = 0;
    CollectAudio(dir, paths, skipped);
    AddFiles(paths);
    g_folder = dir;
    SaveSettings();
    ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    RefreshAll();
    FillFields();
    std::wstring s = L"Loaded " + Count(g_tracks.size(), L"file") + L" from " + dir;
    if (skipped) s += L"  \x00B7  skipped " + std::to_wstring(skipped) + L" .webm (can't hold tags; download with an audio format)";
    SetStatus(s);
    std::wstring title = L"Pretz \x2014 " + FileName(dir);
    SetWindowTextW(g_wnd, title.c_str());
}

static bool PickFolder(std::wstring& out, const wchar_t* title) {
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return false;
    DWORD o;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    d->SetTitle(title);
    if (!g_folder.empty()) {
        IShellItem* si = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(g_folder.c_str(), nullptr, IID_PPV_ARGS(&si)))) { d->SetFolder(si); si->Release(); }
    }
    bool ok = false;
    IShellItem* r = nullptr;
    if (SUCCEEDED(d->Show(g_wnd)) && SUCCEEDED(d->GetResult(&r))) {
        PWSTR p = nullptr;
        if (SUCCEEDED(r->GetDisplayName(SIGDN_FILESYSPATH, &p))) { out = p; CoTaskMemFree(p); ok = true; }
        r->Release();
    }
    d->Release();
    return ok;
}

static void OpenFolder() {
    if (!ConfirmDiscard(L"opening another folder")) return;
    std::wstring dir;
    if (PickFolder(dir, L"Open a folder of music")) LoadFolder(dir);
}

static bool SaveTrack(Track& t, std::wstring& err) {
    CoverOp op = t.coverOp == COVER_REMOVE && !t.hasCover ? COVER_KEEP : t.coverOp;
    if (!WriteTags(t.path, t.fmt, t.cur, DirtyMask(t), op, t.cover.get(), err)) return false;
    t.orig = t.cur;
    if (op == COVER_SET) t.hasCover = true;
    if (op == COVER_REMOVE) t.hasCover = false;
    t.coverOp = COVER_KEEP;
    t.cover.reset();
    return true;
}

void SaveAll() {
    int ok = 0, total = DirtyCount();
    if (!total) { SetStatus(L"Nothing to save."); return; }
    std::wstring fails;
    int nfail = 0, done = 0;
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    for (auto& t : g_tracks) {
        if (!IsDirty(t)) continue;
        if (++done % 8 == 0) {
            SetStatus(L"Saving " + std::to_wstring(done) + L" of " + std::to_wstring(total) + L"\x2026");
            UpdateWindow(g_wnd);
        }
        std::wstring err;
        if (SaveTrack(t, err)) {
            ok++;
        } else if (++nfail <= 12) {
            fails += FileName(t.path) + L": " + err + L"\n";
        }
    }
    SetCursor(old);
    RefreshAll();
    UpdateCoverView();
    SetStatus(L"Saved " + std::to_wstring(ok) + L" file" + (ok == 1 ? L"" : L"s") + (nfail ? L", " + std::to_wstring(nfail) + L" failed" : L"") + L".");
    if (nfail) {
        if (nfail > 12) fails += L"\x2026" L"and " + std::to_wstring(nfail - 12) + L" more";
        MessageBoxW(g_wnd, (L"Some files couldn't be saved:\n\n" + fails).c_str(), L"Pretz", MB_ICONWARNING);
    }
}

static bool RequireSelection(std::vector<int>& sel) {
    sel = SelTracks();
    if (sel.empty()) { SetStatus(L"Select some files first (Ctrl+A selects all)."); return false; }
    return true;
}

static void AfterBulk(const std::wstring& msg) {
    RefreshAll();
    FillFields();
    SetStatus(msg);
}

static void DoFix() {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    for (int i : sel) FixTrack(g_tracks[i]);
    AfterBulk(L"Tidied " + Count(sel.size(), L"file") + L" from yt-dlp metadata. Check them, then Save (Ctrl+S).");
}

static void DoNumber() {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    for (size_t k = 0; k < sel.size(); k++) g_tracks[sel[k]].cur.v[F_TRACK] = std::to_wstring(k + 1);
    AfterBulk(L"Numbered " + Count(sel.size(), L"track") + L" in list order (Alt+Up/Down reorders).");
}

static const wchar_t* kPlaceholders = L"Placeholders: %title% %artist% %album% %albumartist% %year% %track% %disc%";

static void DoParse() {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    std::wstring pat = g_parsePattern;
    std::wstring hint = std::wstring(L"Read tags from file names. Use \\ to include folders, e.g. %artist%\\%album%\\%title%\n") + kPlaceholders;
    if (!Prompt(L"File name \x2192 tags", hint.c_str(), pat) || pat.empty()) return;
    g_parsePattern = pat;
    SaveSettings();
    int ok = 0;
    for (int i : sel) ok += ParseName(pat, g_tracks[i]);
    AfterBulk(L"Read tags from " + std::to_wstring(ok) + L" of " + Count(sel.size(), L"file name") +
              (ok < (int)sel.size() ? L" (the rest didn't match the pattern)." : L"."));
}

static void DoRename() {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    std::wstring pat = g_renamePattern;
    std::wstring hint = std::wstring(L"Rename files from their tags (now, not on save). \\ makes folders. %track% is zero-padded.\n") + kPlaceholders;
    if (!Prompt(L"Rename files", hint.c_str(), pat) || pat.empty()) return;
    g_renamePattern = pat;
    SaveSettings();
    int ok = 0, missing = 0, failed = 0;
    for (int i : sel) {
        Track& t = g_tracks[i];
        std::wstring name = BuildName(pat, t);
        if (name.empty()) { missing++; continue; }
        std::wstring dst = DirOf(t.path) + L"\\" + name + ExtOf(t.path);
        if (!_wcsicmp(dst.c_str(), t.path.c_str()) && dst == t.path) continue;
        std::wstring dir = DirOf(dst);
        SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
        bool caseOnly = !_wcsicmp(dst.c_str(), t.path.c_str());
        if (!MoveFileExW(t.path.c_str(), dst.c_str(), caseOnly ? MOVEFILE_REPLACE_EXISTING : 0)) { failed++; continue; }
        std::wstring side = DirOf(t.path) + L"\\" + Stem(t.path) + L".info.json";
        if (FileExists(side)) MoveFileExW(side.c_str(), (dir + L"\\" + Stem(dst) + L".info.json").c_str(), 0);
        t.path = dst;
        ok++;
    }
    std::wstring s = L"Renamed " + Count(ok, L"file") + L".";
    if (missing) s += L" " + std::to_wstring(missing) + L" skipped (a tag in the pattern is empty).";
    if (failed) s += L" " + std::to_wstring(failed) + L" failed (name taken or file in use).";
    AfterBulk(s);
}

// Where a finished download goes: "Title - Artist[ ft. Featured]", or yt-dlp's own name if renaming is off.
static std::wstring DownloadTarget(const Track& t) {
    std::wstring name;
    if (g_dlRename) name = SafeName(SongFileName(t.cur.v[F_TITLE], t.cur.v[F_ARTIST]));
    if (name.empty()) name = StripDlMark(Stem(t.path));
    return DirOf(t.path) + L"\\" + name + ExtOf(t.path);
}

// Renames a file to dst, moving its .info.json along. If dst is taken, replaces it or becomes "... (2)".
static bool RenameDownload(Track& t, std::wstring dst, bool replace) {
    if (dst == t.path) return true;
    std::wstring dir = DirOf(dst), name = Stem(dst), ext = ExtOf(dst), oldStem = Stem(t.path);
    bool over = replace || !_wcsicmp(dst.c_str(), t.path.c_str());  // or only the case changes
    for (int n = 2; !over && FileExists(dst); n++) dst = dir + L"\\" + name + L" (" + std::to_wstring(n) + L")" + ext;
    if (!MoveFileExW(t.path.c_str(), dst.c_str(), over ? MOVEFILE_REPLACE_EXISTING : 0)) return false;
    for (const std::wstring& d : { dir, InfoDir() }) {
        std::wstring side = d + L"\\" + oldStem + L".info.json";
        if (FileExists(side)) MoveFileExW(side.c_str(), (d + L"\\" + Stem(dst) + L".info.json").c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    t.path = dst;
    return true;
}

static void DoRevert() {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    for (int i : sel) {
        Track& t = g_tracks[i];
        t.bad = !ReadTags(t.path.c_str(), t.fmt, t.orig, t.hasCover, nullptr);
        t.cur = t.orig;
        t.coverOp = COVER_KEEP;
        t.cover.reset();
    }
    AfterBulk(L"Reverted " + Count(sel.size(), L"file") + L" to what's on disk.");
}

// Takes the marked tracks out of the list (track indices change).
static void DropTracks(const std::vector<char>& gone) {
    std::vector<Track> keep;
    std::vector<int> remap(g_tracks.size(), -1);
    for (size_t i = 0; i < g_tracks.size(); i++)
        if (!gone[i]) { remap[i] = (int)keep.size(); keep.push_back(std::move(g_tracks[i])); }
    std::vector<int> rows;
    for (int r : g_rows) if (remap[r] >= 0) rows.push_back(remap[r]);
    g_tracks.swap(keep);
    g_rows.swap(rows);
}

static void DoRemove() {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    int dirty = 0;
    for (int i : sel) dirty += IsDirty(g_tracks[i]);
    if (dirty && MessageBoxW(g_wnd, (std::to_wstring(dirty) + L" of these have unsaved changes. Remove them from the list anyway?").c_str(),
                             L"Pretz", MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
        return;
    std::vector<char> gone(g_tracks.size(), 0);
    for (int i : sel) gone[i] = 1;
    DropTracks(gone);
    ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
    AfterBulk(L"Removed " + std::to_wstring(sel.size()) + L" from the list (files untouched).");
}

static void MoveSelection(int dir) {
    std::vector<int> rows = SelRows();
    if (rows.empty()) return;
    std::vector<int> selTracks = SelTracks();
    if (dir < 0) {
        for (int r : rows) if (r > 0 && std::find(rows.begin(), rows.end(), r - 1) == rows.end()) std::swap(g_rows[r], g_rows[r - 1]);
            else if (r == 0) return;
    } else {
        for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
            int r = *it;
            if (r + 1 >= (int)g_rows.size()) return;
            if (std::find(rows.begin(), rows.end(), r + 1) == rows.end()) std::swap(g_rows[r], g_rows[r + 1]);
        }
    }
    g_sortCol = -1;
    SelectTracks(selTracks);
    RefreshAll();
}

// Covers

static void SetCoverOnSelection(std::shared_ptr<Cover> c, const wchar_t* what) {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    if (!c) { SetStatus(L"That image couldn't be read."); return; }
    for (int i : sel) { g_tracks[i].coverOp = COVER_SET; g_tracks[i].cover = c; }
    RefreshAll();
    UpdateCoverView();
    SetStatus(std::wstring(what) + L" cover set on " + Count(sel.size(), L"file") + L".");
}

static bool IsImagePath(const std::wstring& p) {
    std::wstring e = Lower(ExtOf(p));
    return e == L".jpg" || e == L".jpeg" || e == L".png" || e == L".webp" || e == L".bmp" || e == L".gif";
}

static void CoverFromFile(const std::wstring& path) {
    Bytes b;
    if (!ReadWholeFile(path, b)) { SetStatus(L"Couldn't read " + FileName(path)); return; }
    SetCoverOnSelection(CoverFromBytes(std::move(b)), L"Image");
}

static void CoverLoad() {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    IFileOpenDialog* d = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return;
    COMDLG_FILTERSPEC spec[] = { { L"Images", L"*.jpg;*.jpeg;*.png;*.webp;*.bmp;*.gif" } };
    d->SetFileTypes(1, spec);
    d->SetTitle(L"Choose a cover image");
    std::wstring dir = DirOf(g_tracks[sel[0]].path);
    IShellItem* si = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(&si)))) { d->SetFolder(si); si->Release(); }
    IShellItem* r = nullptr;
    if (SUCCEEDED(d->Show(g_wnd)) && SUCCEEDED(d->GetResult(&r))) {
        PWSTR p = nullptr;
        if (SUCCEEDED(r->GetDisplayName(SIGDN_FILESYSPATH, &p))) { CoverFromFile(p); CoTaskMemFree(p); }
        r->Release();
    }
    d->Release();
}

static void CoverPaste() {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    if (!OpenClipboard(g_wnd)) return;
    std::shared_ptr<Cover> c;
    std::wstring file;
    UINT png = RegisterClipboardFormatW(L"PNG");
    if (HANDLE h = GetClipboardData(CF_HDROP)) {
        wchar_t p[MAX_PATH];
        if (DragQueryFileW((HDROP)h, 0, p, MAX_PATH)) file = p;
    } else if (HANDLE h2 = GetClipboardData(png)) {
        void* p = GlobalLock(h2);
        if (p) { c = CoverFromBytes(Bytes((uint8_t*)p, (uint8_t*)p + GlobalSize(h2))); GlobalUnlock(h2); }
    } else if (HANDLE h3 = GetClipboardData(CF_DIB)) {
        const BITMAPINFOHEADER* bi = (const BITMAPINFOHEADER*)GlobalLock(h3);
        if (bi) {
            size_t size = GlobalSize(h3);
            DWORD colors = bi->biClrUsed ? bi->biClrUsed : (bi->biBitCount <= 8 ? 1u << bi->biBitCount : 0);
            DWORD off = 14 + bi->biSize + colors * 4 + (bi->biCompression == BI_BITFIELDS && bi->biSize == 40 ? 12 : 0);
            Bytes bmp(14, 0);
            bmp[0] = 'B'; bmp[1] = 'M';
            PutLE32(&bmp[2], (uint32_t)(14 + size));
            PutLE32(&bmp[10], off);
            Append(bmp, bi, size);
            GlobalUnlock(h3);
            c = CoverFromBytes(std::move(bmp));
            if (c && c->mime != "image/jpeg") { /* BMP input is always re-encoded */ }
        }
    }
    CloseClipboard();
    if (!file.empty()) { if (IsImagePath(file)) CoverFromFile(file); else SetStatus(L"The clipboard file isn't an image."); return; }
    if (!c) { SetStatus(L"No image on the clipboard. Copy an image (or an image file) first."); return; }
    SetCoverOnSelection(c, L"Pasted");
}

static uint64_t Fnv(const Bytes& b) {
    uint64_t h = 1469598103934665603ull;
    for (uint8_t c : b) h = (h ^ c) * 1099511628211ull;
    return h ^ b.size();
}

static void CoverSquare() {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    HCURSOR old = SetCursor(LoadCursor(nullptr, IDC_WAIT));
    std::vector<std::pair<uint64_t, std::shared_ptr<Cover>>> done;  // same art (typical for an album) is cropped once
    int n = 0;
    for (int i : sel) {
        Track& t = g_tracks[i];
        auto c = CoverOf(t);
        if (!c) continue;
        uint64_t h = Fnv(c->data);
        std::shared_ptr<Cover> sq;
        bool found = false;
        for (auto& d : done) if (d.first == h) { sq = d.second; found = true; }
        if (!found) { sq = SquareCrop(*c); done.push_back({ h, sq }); }
        if (!sq) continue;
        t.coverOp = COVER_SET;
        t.cover = sq;
        n++;
    }
    SetCursor(old);
    RefreshAll();
    UpdateCoverView();
    SetStatus(n ? L"Cropped the cover to a centred square on " + Count(n, L"file") + L"." : L"Nothing to crop (no covers, or already square).");
}

static void CoverRemove() {
    std::vector<int> sel;
    if (!RequireSelection(sel)) return;
    for (int i : sel) { g_tracks[i].coverOp = COVER_REMOVE; g_tracks[i].cover.reset(); }
    RefreshAll();
    UpdateCoverView();
    SetStatus(L"Cover will be removed from " + Count(sel.size(), L"file") + L" on save.");
}

// ---------------------------------------------------------------------------
// yt-dlp integration: runs yt-dlp hidden, streams its output into the status bar, then loads and tidies the new files.

static HANDLE g_dlProc, g_dlThread;
static std::vector<std::wstring> g_dlAdded;  // paths, so removing rows meanwhile can't confuse it
static struct ArtRun* g_dlRun;                 // this download's album art lookup, fed as yt-dlp writes info.json
static std::wstring g_dlFmt;                  // the audio format (= extension) of this download
struct DlResult { std::wstring path; std::shared_ptr<Cover> cover; };
static std::vector<DlResult> g_dlEarly;       // album art for songs yt-dlp hasn't finished yet
static std::vector<std::wstring> g_dlQueued;  // lower-cased paths whose lookup has started
static bool g_dlFinishing;  // yt-dlp is done; waiting on the album art before saving and renaming
static CRITICAL_SECTION g_dlLock;
static int g_dlSongs, g_dlListSize;  // for the paused status: songs started in this run (their info.json), the last playlist's size
static bool g_dlPauseWanted;  // Pause was clicked: yt-dlp is suspended once it's done with the song it's on (guarded by g_dlLock)
static void PauseDownload();
static std::vector<std::wstring> g_dlLines;   // recent output (guarded by g_dlLock)
static std::vector<std::wstring> g_dlErrors;  // its ERROR: lines (guarded by g_dlLock)
static std::vector<std::wstring> g_dlLinks;   // the links being downloaded (fixed while yt-dlp runs)
static std::vector<std::wstring> g_dlSources;  // the link box's lines they came from (an artist link becomes many)
static std::vector<char> g_dlIsList;          // per link: it turned out to be a playlist (guarded by g_dlLock)
static std::vector<std::wstring> g_dlFailed;  // links that failed for good (guarded by g_dlLock)
static std::vector<std::wstring> g_dlRetry;   // links to try once more when this run ends (guarded by g_dlLock)
static std::vector<std::wstring> g_dlBroken;  // g_dlCurrent of each song with an error (guarded by g_dlLock)
static std::wstring g_dlVideo;                // the YouTube ID it's on (guarded by g_dlLock)
static int g_dlPass;                          // 0, then 1 and 2 for the retries
static std::wstring g_dlCurrent;              // file name (no extension) of the song it's on (guarded by g_dlLock)
static bool g_dlCustomNames;                  // the extra yt-dlp arguments name the files: no " [pz-" marks
static const int kDlRetries = 2;
static int g_dlLink;                          // the one yt-dlp is on, -1 before the first (guarded by g_dlLock)
static std::wstring g_dlDest;
static std::vector<std::wstring> g_dlBefore;  // lower-cased audio paths in g_dlDest before the download
static bool g_dlStopped;  // the user stopped it: the last file may be cut short, so nothing gets replaced
static bool g_closing;
static bool g_toolsBusy;
static bool g_ytSwitchTried;  // this session already tried replacing the one-file yt-dlp.exe with the folder build

static std::wstring FindTool(const wchar_t* exe) {
    std::wstring t = ToolsDir() + L"\\yt-dlp\\" + exe;  // yt-dlp's folder build
    if (!_wcsicmp(exe, L"yt-dlp.exe") && FileExists(t)) return t;
    t = ToolsDir() + L"\\" + exe;
    if (FileExists(t)) return t;
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    t = DirOf(self) + L"\\" + exe;
    if (FileExists(t)) return t;
    wchar_t buf[MAX_PATH];
    if (SearchPathW(nullptr, exe, nullptr, MAX_PATH, buf, nullptr)) return buf;
    return {};
}

static bool RunHidden(std::wstring cmd, DWORD& code) {
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

// Downloads with Windows' own curl.exe, posting the size so far to the status bar.
static bool Fetch(const wchar_t* url, const std::wstring& to, const wchar_t* label) {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\curl.exe\" -fsSL --retry 2 -o \"" + to + L"\" \"" + url + L"\"";
    STARTUPINFOW si = { sizeof(si) };
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    while (WaitForSingleObject(pi.hProcess, 400) == WAIT_TIMEOUT) {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        double mb = GetFileAttributesExW(to.c_str(), GetFileExInfoStandard, &fa) ? (((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow) / 1048576.0 : 0;
        wchar_t b[200];
        swprintf(b, 200, L"Downloading %ls\x2026 %.1f MB", label, mb);
        PostMessageW(g_wnd, WM_APP_TOOLS, 0, (LPARAM) new std::wstring(b));
    }
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code == 0;
}

// Fetches yt-dlp.exe and/or ffmpeg (yt-dlp's own Windows builds) into %LOCALAPPDATA%\Pretz\tools.
static void DeleteTree(const std::wstring& dir) {
    SHFILEOPSTRUCTW op = {};
    std::wstring dbl = dir + L'\0';
    op.wFunc = FO_DELETE;
    op.pFrom = dbl.c_str();
    op.fFlags = FOF_NO_UI;
    SHFileOperationW(&op);
}

// yt-dlp comes as its folder build (yt-dlp_win.zip -> tools\yt-dlp\yt-dlp.exe + _internal): it starts in about half
// a second, where the one-file yt-dlp.exe unpacks itself to %TEMP% on every run (about 2.5 s).
static DWORD WINAPI ToolsThread(void* arg) {
    int which = (int)(INT_PTR)arg;  // bit 0 yt-dlp, bit 1 ffmpeg, bit 2: replacing the one-file yt-dlp.exe
    std::wstring dir = ToolsDir(), err;
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    if (which & 1) {
        std::wstring zip = dir + L"\\yt-dlp.zip", part = dir + L"\\yt-dlp.part", dest = dir + L"\\yt-dlp";
        DWORD code = 1;
        DeleteTree(part);
        CreateDirectoryW(part.c_str(), nullptr);
        if (Fetch(L"https://github.com/yt-dlp/yt-dlp/releases/latest/download/yt-dlp_win.zip", zip, L"yt-dlp")) {
            PostMessageW(g_wnd, WM_APP_TOOLS, 0, (LPARAM) new std::wstring(L"Unpacking yt-dlp\x2026"));
            RunHidden(L"\"" + std::wstring(sys) + L"\\tar.exe\" -xf \"" + zip + L"\" -C \"" + part + L"\"", code);
        }
        DeleteFileW(zip.c_str());
        bool ok = code == 0 && FileExists(part + L"\\yt-dlp.exe");
        if (ok) {
            DeleteTree(dest);
            ok = MoveFileExW(part.c_str(), dest.c_str(), 0);
        }
        if (ok) DeleteFileW((dir + L"\\yt-dlp.exe").c_str());  // the one-file build it replaces
        else {
            DeleteTree(part);
            err += L"yt-dlp couldn't be downloaded. ";
        }
    }
    if (which & 2) {
        std::wstring zip = dir + L"\\ffmpeg.zip", ex = dir + L"\\ffmpeg-extract";
        DWORD code = 1;
        if (Fetch(L"https://github.com/yt-dlp/FFmpeg-Builds/releases/download/latest/ffmpeg-master-latest-win64-gpl.zip", zip,
                  L"ffmpeg (about 200 MB)")) {
            PostMessageW(g_wnd, WM_APP_TOOLS, 0, (LPARAM) new std::wstring(L"Unpacking ffmpeg\x2026"));
            CreateDirectoryW(ex.c_str(), nullptr);
            RunHidden(L"\"" + std::wstring(sys) + L"\\tar.exe\" -xf \"" + zip + L"\" -C \"" + ex + L"\"", code);
        }
        bool ok = false;
        if (code == 0) {
            std::vector<std::wstring> found;
            std::vector<std::wstring> stack = { ex };
            while (!stack.empty()) {
                std::wstring d = stack.back();
                stack.pop_back();
                WIN32_FIND_DATAW fd;
                HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &fd);
                if (h == INVALID_HANDLE_VALUE) continue;
                do {
                    if (fd.cFileName[0] == L'.') continue;
                    std::wstring p = d + L"\\" + fd.cFileName;
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) stack.push_back(p);
                    else if (!_wcsicmp(fd.cFileName, L"ffmpeg.exe") || !_wcsicmp(fd.cFileName, L"ffprobe.exe")) found.push_back(p);
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            ok = !found.empty();
            for (auto& p : found) ok = MoveFileExW(p.c_str(), (dir + L"\\" + FileName(p)).c_str(), MOVEFILE_REPLACE_EXISTING) && ok;
        }
        DeleteFileW(zip.c_str());
        DeleteTree(ex);
        if (!ok) err += L"ffmpeg couldn't be installed.";
    }
    PostMessageW(g_wnd, WM_APP_TOOLS, which & 4 ? 2 : 1, (LPARAM) new std::wstring(err));
    return 0;
}

// ---------------------------------------------------------------------------
// YouTube Music's own API (album art for downloads, artist pages), through System32 curl.exe like the tool downloads.

struct JNode {  // a parsed JSON value: t = 'o'bject, 'a'rray, 's'tring or 'n' (number / literal, text in s)
    char t = 0;
    std::string s;
    std::vector<std::string> keys;
    std::vector<JNode> kids;
};
static bool JParse(const char*& p, const char* e, JNode& n, int depth) {
    JWs(p, e);
    if (p >= e || depth > 64) return false;
    if (*p == '{' || *p == '[') {
        bool obj = *p == '{';
        char close = obj ? '}' : ']';
        n.t = obj ? 'o' : 'a';
        p++;
        JWs(p, e);
        if (p < e && *p == close) { p++; return true; }
        while (p < e) {
            std::string k;
            if (obj) {
                JWs(p, e);
                if (!JStr(p, e, &k)) return false;
                JWs(p, e);
                if (p >= e || *p != ':') return false;
                p++;
            }
            n.keys.push_back(k);
            n.kids.emplace_back();
            if (!JParse(p, e, n.kids.back(), depth + 1)) return false;
            JWs(p, e);
            if (p < e && *p == ',') { p++; continue; }
            if (p < e && *p == close) { p++; return true; }
            return false;
        }
        return false;
    }
    if (*p == '"') { n.t = 's'; return JStr(p, e, &n.s); }
    n.t = 'n';
    const char* st = p;
    while (p < e && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\n' && *p != '\r') p++;
    n.s.assign(st, p);
    return p > st;
}
static const JNode* JGet(const JNode* n, const char* k) {
    if (!n || n->t != 'o') return nullptr;
    for (size_t i = 0; i < n->keys.size(); i++) if (n->keys[i] == k) return &n->kids[i];
    return nullptr;
}
static std::string JText(const JNode* n) { return n && (n->t == 's' || n->t == 'n') ? n->s : std::string(); }
static const std::vector<JNode>& JItems(const JNode* n) {
    static const std::vector<JNode> none;
    return n && n->t == 'a' ? n->kids : none;
}

// For comparing titles: lower case, accents and punctuation dropped, "&" = "and" ("Don’t Stop" == "dont stop").
static std::wstring MbNorm(std::wstring s) {
    s = Lower(s);
    size_t n;
    for (size_t p; (p = FindAnyI(s, { L" & " }, n)) != std::wstring::npos;) s.replace(p, n, L" and ");
    wchar_t buf[1024];
    int len = FoldStringW(MAP_COMPOSITE, s.c_str(), (int)s.size(), buf, 1024);
    std::wstring o;
    for (int i = 0; i < len; i++)
        if (IsCharAlphaNumericW(buf[i]) && !(buf[i] >= 0x300 && buf[i] < 0x370)) o += buf[i];
    return o;
}
// A title without its featured artists: drop "(feat. X)" / "[ft. X]".
static std::wstring MbTitle(std::wstring t) {
    for (;;) {
        size_t n, p = FindAnyI(t, { L"(feat. ", L"(feat ", L"(ft. ", L"(ft ", L"(featuring ", L"(with ",
                                     L"[feat. ", L"[feat ", L"[ft. ", L"[ft ", L"[featuring ", L"[with " }, n);
        if (p == std::wstring::npos) break;
        size_t e = t.find(t[p] == L'(' ? L')' : L']', p);
        if (e == std::wstring::npos) break;
        t = CollapseSpaces(t.erase(p, e - p + 1));
    }
    return Trim(t);
}

struct ArtJob { std::wstring path, vid; };  // vid: the song's YouTube video id
// A download's album art lookup, the last step before FinishDownload. It starts with the download's first song and
// is fed more while yt-dlp works on the rest (Push), so it overlaps the download; OnDlDone closes it.
struct ArtRun {
    std::vector<ArtJob> jobs;  // guarded by lock until closed
    int artSize;
    bool closed = false;
    CRITICAL_SECTION lock;
    CONDITION_VARIABLE more = CONDITION_VARIABLE_INIT;
    explicit ArtRun(int a) : artSize(a) { InitializeCriticalSection(&lock); }
    ~ArtRun() { DeleteCriticalSection(&lock); }
    void Push(ArtJob j) { EnterCriticalSection(&lock); jobs.push_back(std::move(j)); LeaveCriticalSection(&lock); WakeAllConditionVariable(&more); }
    void Close() { EnterCriticalSection(&lock); closed = true; LeaveCriticalSection(&lock); WakeAllConditionVariable(&more); }
    bool Next(ArtJob& j, size_t& total, size_t& at) {  // waits for job `at`; false once closed and drained
        EnterCriticalSection(&lock);
        while (at >= jobs.size() && !closed) SleepConditionVariableCS(&more, &lock, INFINITE);
        bool have = at < jobs.size();
        if (have) j = jobs[at++];
        total = jobs.size();
        LeaveCriticalSection(&lock);
        return have;
    }
};
struct ArtResult { std::wstring path; Bytes data; };
static volatile bool g_artStop;  // Stop while only the album art is left: skip the rest

// Runs System32 curl.exe with `args` (which must not contain -o) and returns what it fetched.
static bool CurlGet(const std::wstring& args, const wchar_t* tmpName, Bytes& out) {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring tmp = InfoDir() + L"\\" + tmpName;
    std::wstring cmd = L"\"" + std::wstring(sys) + L"\\curl.exe\" -fsS --retry 2 --max-time 30 -o \"" + tmp + L"\" " + args;
    DWORD code = 1;
    bool ok = RunHidden(cmd, code) && code == 0 && ReadWholeFile(tmp, out) && !out.empty();
    DeleteFileW(tmp.c_str());
    return ok;
}

// Check for updates (Settings): reads the latest tag from where github.com/koltet/pretz/releases/latest
// redirects (no JSON), and if it isn't ours downloads that release's pretz.exe beside ours as <exe>.new;
// WM_APP_UPDATE (lParam = new std::wstring tag, "" = failed) asks and swaps it in. Through curl.exe like the rest.
static std::wstring SelfPath() {
    wchar_t b[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, b, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(b, n) : std::wstring();
}

static DWORD WINAPI UpdateThread(void*) {
    std::wstring* tag = new std::wstring;
    Bytes head;
    if (CurlGet(L"-I \"https://github.com/koltet/pretz/releases/latest\"", L"update-head.txt", head)) {
        std::string s(head.begin(), head.end());
        for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32;
        size_t at = s.find("\nlocation:");
        size_t t = at == std::string::npos ? at : s.find("/releases/tag/", at);
        if (t != std::string::npos && t < s.find('\n', at + 1)) {
            std::string orig(head.begin(), head.end());  // the tag as written (case kept)
            for (size_t i = t + 14; i < orig.size() && (isalnum((unsigned char)orig[i]) || orig[i] == '.' || orig[i] == '_' || orig[i] == '-'); i++)
                *tag += (wchar_t)orig[i];
        }
    }
    if (!tag->empty() && *tag != kVersionTag) {
        std::wstring part = SelfPath() + L".new";
        std::wstring url = L"https://github.com/koltet/pretz/releases/download/" + *tag + L"/pretz.exe";
        WIN32_FILE_ATTRIBUTE_DATA fa;
        bool ok = !part.empty() && Fetch(url.c_str(), part, (L"Pretz " + *tag).c_str()) &&
                  GetFileAttributesExW(part.c_str(), GetFileExInfoStandard, &fa) && (fa.nFileSizeLow || fa.nFileSizeHigh);
        if (!ok) { DeleteFileW(part.c_str()); tag->clear(); }
    }
    if (!PostMessageW(g_wnd, WM_APP_UPDATE, 0, (LPARAM)tag)) delete tag;
    return 0;
}

static void CheckForUpdates() {
    if (g_updating) return;
    HANDLE th = CreateThread(nullptr, 0, UpdateThread, nullptr, 0, nullptr);
    if (!th) return;
    CloseHandle(th);
    g_updating = true;
    SetStatus(L"Checking for updates\x2026");
    if (s_updBtn) { SetWindowTextW(s_updBtn, L"Checking\x2026"); InvalidateRect(s_updBtn, nullptr, FALSE); }
}

static void OnUpdateChecked(std::wstring* tagp) {
    std::wstring tag = *tagp;
    delete tagp;
    g_updating = false;
    if (s_updBtn) { SetWindowTextW(s_updBtn, L"Check for updates"); InvalidateRect(s_updBtn, nullptr, FALSE); }
    HWND owner = g_promptWnd ? g_promptWnd : g_wnd;
    std::wstring exe = SelfPath(), fresh = exe + L".new", old = exe + L".old";
    if (tag.empty()) {
        SetStatus(L"Couldn't check for updates.");
        MessageBoxW(owner, L"Couldn't check for updates. Check your internet connection and try again.", L"Pretz", MB_ICONWARNING);
        return;
    }
    if (tag == kVersionTag) {
        SetStatus(L"Pretz is up to date.");
        MessageBoxW(owner, (std::wstring(L"Pretz is up to date (") + kVersionTag + L").").c_str(), L"Pretz", MB_ICONINFORMATION);
        return;
    }
    SetStatus(L"Pretz " + tag + L" is ready.");
    std::wstring q = L"Pretz " + tag + L" is ready (you have " + kVersionTag + L").\nRestart Pretz now to update?";
    if (MessageBoxW(owner, q.c_str(), L"Pretz", MB_YESNO | MB_ICONQUESTION) != IDYES) {
        DeleteFileW(fresh.c_str());
        return;
    }
    DeleteFileW(old.c_str());
    if (!MoveFileExW(exe.c_str(), old.c_str(), 0)) {  // a running exe can be renamed, not overwritten
        DeleteFileW(fresh.c_str());
        MessageBoxW(owner, L"Couldn't update: Pretz's folder isn't writable.", L"Pretz", MB_ICONWARNING);
    } else if (!MoveFileExW(fresh.c_str(), exe.c_str(), 0)) {
        MoveFileExW(old.c_str(), exe.c_str(), 0);
        DeleteFileW(fresh.c_str());
        MessageBoxW(owner, L"Couldn't update: the new version couldn't be put in place.", L"Pretz", MB_ICONWARNING);
    } else {
        // The new exe is in place either way; it's started after the message loop if closing goes ahead
        // (WM_CLOSE can still be cancelled for a download or unsaved edits: then it runs next time).
        g_relaunch = true;
        if (g_promptWnd) g_promptResult = IDCANCEL;
        PostMessageW(g_wnd, WM_CLOSE, 0, 0);
    }
}

// POSTs to YouTube Music's own API (as its web player does). fields: the request's JSON members.
static bool YtMusicPost(const std::string& api, const std::string& fields, const std::wstring& tmpName, JNode& out) {
    std::string body = "{" + fields + ",\"context\":{\"client\":{\"clientName\":\"WEB_REMIX\","
                       "\"clientVersion\":\"1.20241127.01.00\",\"hl\":\"en\"}}}";
    std::wstring req = InfoDir() + L"\\" + tmpName + L"-req.json";
    HANDLE h = CreateFileW(req.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr;
    WriteFile(h, body.data(), (DWORD)body.size(), &wr, nullptr);
    CloseHandle(h);
    Bytes b;
    bool ok = CurlGet(L"-H \"Content-Type: application/json\" -H \"Origin: https://music.youtube.com\" --data-binary \"@" + req +
                      L"\" \"https://music.youtube.com/youtubei/v1/" + FromUtf8(api) + L"?prettyPrint=false\"", (tmpName + L".json").c_str(), b);
    DeleteFileW(req.c_str());
    if (!ok) return false;
    const char* p = (const char*)b.data();
    out = JNode();
    return JParse(p, p + b.size(), out, 0);
}

// YouTube Music's square album art for a song (an "Art Track", what YouTube Music shows as a song rather than a
// video): its player API carries the art on googleusercontent.com, which serves any size. yt-dlp only embeds the
// 16:9 video thumbnail. Music videos (OMV) have no album art there: those keep yt-dlp's thumbnail.
static bool YtMusicArt(const std::wstring& vid, int size, Bytes& out) {
    for (wchar_t c : vid) if (!iswalnum(c) && c != L'-' && c != L'_') return false;
    JNode r;
    if (!YtMusicPost("player", "\"videoId\":\"" + ToUtf8(vid) + "\"", L"ytmusic", r)) return false;
    const JNode* vd = JGet(&r, "videoDetails");
    if (JText(JGet(vd, "musicVideoType")) != "MUSIC_VIDEO_TYPE_ATV") return false;
    auto& th = JItems(JGet(JGet(vd, "thumbnail"), "thumbnails"));
    if (th.empty()) return false;
    std::string url = JText(JGet(&th.back(), "url"));
    size_t eq = url.rfind('=');
    if (url.compare(0, 8, "https://") || url.find(".googleusercontent.com/") == std::string::npos || eq == std::string::npos) return false;
    int px = size >= kArtMax ? 16000 : size;  // larger than the original serves the original (often about 1400 px)
    url = url.substr(0, eq) + "=w" + std::to_string(px) + "-h" + std::to_string(px) + "-l90-rj";  // JPEG
    for (char c : url) if (c == '"' || c <= ' ') return false;
    return CurlGet(L"\"" + FromUtf8(url) + L"\"", L"ytmusic-art.jpg", out);
}

static DWORD WINAPI ArtThread(void* arg) {
    ArtRun* run = (ArtRun*)arg;
    size_t at = 0, total;
    ArtJob j;
    while (run->Next(j, total, at)) {  // drains until yt-dlp is done (OnDlDone closes it)
        if (g_artStop || j.vid.empty()) continue;
        Bytes art;
        if (YtMusicArt(j.vid, run->artSize, art)) PostMessageW(g_wnd, WM_APP_ART, 1, (LPARAM) new ArtResult{ j.path, std::move(art) });
    }
    PostMessageW(g_wnd, WM_APP_ART, 0, 0);  // after its covers, so FinishDownload sees them
    delete run;
    return 0;
}

static ArtJob ArtJobFor(const Track& t) {
    std::wstring vid;
    Info in;
    if (LoadInfo(t.path, in) && Lower(IGet(in, "extractor")).compare(0, 7, L"youtube") == 0) vid = IGet(in, "id");
    return { t.path, vid };
}

// A download's album art lookup, left open for more songs: the caller Pushes them and Closes it.
static ArtRun* StartArt(ArtJob first) {
    ArtRun* run = new ArtRun(g_artSize);
    run->jobs.push_back(std::move(first));
    g_artStop = false;
    CloseHandle(CreateThread(nullptr, 0, ArtThread, run, 0, nullptr));
    return run;
}

static void FinishDownload();

static void OnArtMsg(WPARAM w, LPARAM l) {
    if (w == 0) {  // the lookup is done (closing finishes the download early)
        if (g_dlFinishing) FinishDownload();
        return;
    }
    // album art for a downloaded song: replaces yt-dlp's video thumbnail when the download is saved
    ArtResult* r = (ArtResult*)l;
    if (auto c = CoverFromBytes(std::move(r->data))) {
        bool listed = false;
        for (auto& t : g_tracks)
            if (!_wcsicmp(t.path.c_str(), r->path.c_str())) { t.coverOp = COVER_SET; t.cover = c; listed = true; }
        if (!listed && (g_dlProc || g_dlFinishing)) g_dlEarly.push_back({ r->path, c });
    }
    delete r;
    RefreshAll();
    UpdateCoverView();
}

static DWORD WINAPI DlReader(void* pipe) {
    HANDLE rd = (HANDLE)pipe;
    std::string pending, info;  // info: an info.json yt-dlp is writing; it's done once yt-dlp prints the next line
    char buf[4096];
    DWORD got;
    while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got) {
        pending.append(buf, got);
        size_t p;
        while ((p = pending.find_first_of("\r\n")) != std::string::npos) {
            std::string line = pending.substr(0, p);
            pending.erase(0, p + 1);
            if (line.empty()) continue;
            if (!info.empty()) {
                PostMessageW(g_wnd, WM_APP_DLINFO, 0, (LPARAM) new std::wstring(FromUtf8(info)));
                info.clear();
            }
            static const char kInfo[] = "[info] Writing video metadata as JSON to: ";
            if (!line.compare(0, sizeof(kInfo) - 1, kInfo)) info = line.substr(sizeof(kInfo) - 1);
            std::wstring wl = FromUtf8(line);
            EnterCriticalSection(&g_dlLock);
            if (!info.empty()) g_dlSongs++;
            int item, items;
            if (sscanf(line.c_str(), "[download] Downloading item %d of %d", &item, &items) == 2) g_dlListSize = items;
            size_t u = wl.find(L"] Extracting URL: ");
            if (!info.empty()) {
                g_dlCurrent = FromUtf8(info.substr(info.find_last_of("\\/") + 1));
                g_dlCurrent.resize(std::max<size_t>(g_dlCurrent.size(), 10) - 10);  // ".info.json"
            }
            bool pauseNow = false;
            if (u != std::wstring::npos && g_dlPauseWanted) {  // the last song is done (downloaded, converted, tagged)
                g_dlPauseWanted = false;
                PauseDownload();
                pauseNow = true;
            }
            if (u != std::wstring::npos) {
                g_dlCurrent.clear();
                g_dlVideo.clear();
                auto it = std::find(g_dlLinks.begin() + (g_dlLink + 1), g_dlLinks.end(), wl.substr(u + 18));
                if (it != g_dlLinks.end()) g_dlLink = (int)(it - g_dlLinks.begin());
            }
            if (line.compare(0, 10, "[youtube] ") == 0 && line.size() > 22 && line[21] == ':') g_dlVideo = wl.substr(10, 11);
            if (line.compare(0, 6, "ERROR:") == 0 && g_dlLink >= 0) {
                // A playlist's song is retried and kept by itself, not with the whole playlist.
                std::wstring link = !g_dlIsList[g_dlLink] ? g_dlLinks[g_dlLink]
                                    : g_dlVideo.empty() ? std::wstring() : L"https://www.youtube.com/watch?v=" + g_dlVideo;
                if (!g_dlCurrent.empty()) g_dlBroken.push_back(g_dlCurrent);
                // YouTube refuses some downloads at random (HTTP 403); those usually work the next time.
                bool passing = line.find("HTTP Error") != std::string::npos || line.find("nable to download") != std::string::npos ||
                               line.find("timed out") != std::string::npos;
                if (passing && g_dlPass < kDlRetries && !link.empty()) {
                    if (std::find(g_dlRetry.begin(), g_dlRetry.end(), link) == g_dlRetry.end()) g_dlRetry.push_back(link);
                } else {
                    std::wstring e = wl.substr(0, 300);
                    if (!g_dlCurrent.empty()) e += L" (" + StripDlMark(g_dlCurrent) + L")";
                    g_dlErrors.push_back(e);
                    if (!link.empty() && std::find(g_dlFailed.begin(), g_dlFailed.end(), link) == g_dlFailed.end()) g_dlFailed.push_back(link);
                }
            } else if (line.compare(0, 6, "ERROR:") == 0) {
                g_dlErrors.push_back(wl.substr(0, 300));
            }
            if (g_dlLink >= 0 && wl.compare(0, 28, L"[download] Downloading item ") == 0) g_dlIsList[g_dlLink] = 1;
            g_dlLines.push_back(wl);
            if (g_dlLines.size() > 400) g_dlLines.erase(g_dlLines.begin(), g_dlLines.begin() + 200);
            LeaveCriticalSection(&g_dlLock);
            PostMessageW(g_wnd, WM_APP_DLLINE, pauseNow, 0);
        }
    }
    CloseHandle(rd);
    DWORD code = 1;
    WaitForSingleObject(g_dlProc, INFINITE);
    GetExitCodeProcess(g_dlProc, &code);
    PostMessageW(g_wnd, WM_APP_DLDONE, code, 0);
    return 0;
}

static void ListAudioIn(const std::wstring& dir, std::vector<std::wstring>& out) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && FormatOf(fd.cFileName) != FMT_NONE) out.push_back(dir + L"\\" + fd.cFileName);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void SetButtonText(int id, const wchar_t* t) {
    SetWindowTextW(g_btn[id - IDC_OPEN], t);
    InvalidateRect(g_btn[id - IDC_OPEN], nullptr, FALSE);
}

// ---------------------------------------------------------------------------
// YouTube Music artist links: yt-dlp would fetch the channel's videos, so Pretz reads the artist's page itself and
// gives yt-dlp one link per song.

static bool g_expanding;             // reading artist pages before a download
static volatile bool g_expandStop;
struct SongCredit { std::wstring vid, artist; int track; };  // track: its place on its album, 0 if unknown
static std::vector<SongCredit> g_dlCredits;  // artists as YouTube Music shows them, for an artist link's songs
struct Expansion { std::vector<std::wstring> sources, links; std::vector<SongCredit> credits; std::wstring err; };  // the box's links, what to download

// Every value under the key, at any depth.
static void JAll(const JNode& n, const char* key, std::vector<const JNode*>& out) {
    for (size_t i = 0; i < n.kids.size(); i++) {
        if (n.t == 'o' && n.keys[i] == key) out.push_back(&n.kids[i]);
        JAll(n.kids[i], key, out);
    }
}
static std::vector<const JNode*> JAll(const JNode* n, const char* key) {
    std::vector<const JNode*> out;
    if (n) JAll(*n, key, out);
    return out;
}
static std::wstring JRuns(const JNode* text) {
    std::string s;
    for (auto& r : JItems(JGet(text, "runs"))) s += JText(JGet(&r, "text"));
    return FromUtf8(s);
}
static std::string RunId(const JNode* run) {
    return JText(JGet(JGet(JGet(run, "navigationEndpoint"), "browseEndpoint"), "browseId"));
}

// "Song (feat. B & C)" -> "B, C".
static std::wstring TitleFeats(const std::wstring& title) {
    size_t n, p = FindAnyI(title, { L"(feat. ", L"(feat ", L"(ft. ", L"(ft ", L"(featuring ", L"[feat. ", L"[feat ", L"[ft. ", L"[ft ", L"[featuring " }, n);
    if (p == std::wstring::npos) return {};
    size_t e = title.find(title[p] == L'(' ? L')' : L']', p);
    if (e == std::wstring::npos) return {};
    std::wstring f = title.substr(p + n, e - p - n);
    for (size_t k; (k = f.find(L" & ")) != std::wstring::npos;) f.replace(k, 3, L", ");
    return f;
}

// A title without the labels a release adds to the same recording: "Waiting For You (Bonus Track)" on an album is
// "Waiting For You" in the artist's song list, and a remaster is the same song. Versions (Live, Remix, Demo) stay.
static std::wstring SameSongTitle(std::wstring t) {
    static const wchar_t* kSame[] = { L"bonus", L"remaster", L"album version", L"explicit", L"deluxe" };
    auto same = [](const std::wstring& part) {
        std::wstring l = Lower(part);
        for (auto* w : kSame) if (l.find(w) != std::wstring::npos) return true;
        return false;
    };
    for (size_t p = 0; (p = t.find_first_of(L"([", p)) != std::wstring::npos;) {
        size_t e = t.find(t[p] == L'(' ? L')' : L']', p);
        if (e == std::wstring::npos) break;
        if (same(t.substr(p, e - p + 1))) t.erase(p, e - p + 1);
        else p = e + 1;
    }
    size_t d = t.rfind(L" - ");  // "Song - Remastered 2011"
    if (d != std::wstring::npos && same(t.substr(d))) t.erase(d);
    return CollapseSpaces(Trim(t));
}

struct ArtistPage {
    std::wstring name;
    std::vector<std::string> ids;  // an artist can have two channels; songs name the one its discography uses
    struct Song { std::string vid; std::wstring title; int secs; std::wstring by; int track; };
    std::vector<Song> songs;

    bool IsArtist(const JNode& run) const {
        std::string id = RunId(&run);
        if (!id.empty() && std::find(ids.begin(), ids.end(), id) != ids.end()) return true;
        return !name.empty() && !_wcsicmp(FromUtf8(JText(JGet(&run, "text"))).c_str(), name.c_str());
    }
    // Adds a list's song if it's the artist's own: credited first, or with others on a joint album. credits: the
    // release's artists, for lists that don't repeat them.
    // track: its place on the release being read (0 for the song list).
    void Add(const JNode& item, const JNode* credits, bool joint, int track = 0) {
        std::string vid = JText(JGet(JGet(&item, "playlistItemData"), "videoId"));
        auto& cols = JItems(JGet(&item, "flexColumns"));
        if (vid.size() != 11 || cols.empty()) return;  // not playable
        for (char ch : vid) if (!isalnum((unsigned char)ch) && ch != '-' && ch != '_') return;
        auto col = [&](size_t i) { return i < cols.size() ? JGet(JGet(&cols[i], "musicResponsiveListItemFlexColumnRenderer"), "text") : nullptr; };
        const JNode* by = col(1);
        if (JItems(JGet(by, "runs")).empty()) by = credits;
        auto& runs = JItems(JGet(by, "runs"));
        bool own = !runs.empty() && IsArtist(runs[0]);
        if (joint) for (auto& r : runs) own |= IsArtist(r);
        if (!own) return;
        std::wstring raw = JRuns(col(0)), title = MbNorm(MbTitle(SameSongTitle(raw)));
        if (title.empty()) title = Lower(raw);
        int secs = 0, m, sec;
        for (auto* f : JAll(JGet(&item, "fixedColumns"), "text"))
            if (swscanf(JRuns(f).c_str(), L"%d:%d", &m, &sec) == 2) secs = m * 60 + sec;
        // The same song is often on a single, the album and its reissue: same title and about the same length.
        for (auto& o : songs)
            if (o.vid == vid || (o.title == title && (!o.secs || !secs || abs(o.secs - secs) <= 15))) return;
        std::wstring names;  // "A, B", as the tags have it
        for (auto& r : runs) if (!RunId(&r).empty()) names += (names.empty() ? L"" : L", ") + FromUtf8(JText(JGet(&r, "text")));
        std::wstring feats = TitleFeats(raw);  // only in the title here, and not in the title yt-dlp gets
        if (!feats.empty() && !names.empty()) names += L", " + feats;
        songs.push_back({ vid, title, secs, names, track });
    }
};

static bool Browse(const std::string& id, const std::string& params, JNode& out) {
    if ((id + params).find_first_of("\"\\") != std::string::npos) return false;
    return YtMusicPost("browse", "\"browseId\":\"" + id + "\"" + (params.empty() ? "" : ",\"params\":\"" + params + "\""), L"ytartist", out);
}

// Replaces a page of a long list with its next one; false at the end (ok stays true) or on an error.
static bool NextPage(JNode& page, bool& ok) {
    std::string tok;
    for (auto* c : JAll(&page, "continuationCommand")) if (tok.empty()) tok = JText(JGet(c, "token"));
    for (auto* c : JAll(&page, "nextContinuationData")) if (tok.empty()) tok = JText(JGet(c, "continuation"));
    if (tok.empty() || tok.find_first_of("\"\\") != std::string::npos || g_expandStop) return false;
    return ok = YtMusicPost("browse", "\"continuation\":\"" + tok + "\"", L"ytartist", page);
}

// Adds a link for each of the artist's own songs: everything on their albums, singles and EPs, then whatever else is
// in their song list (compilations, soundtracks). Songs they're only featured on are left out.
static bool ExpandArtist(const std::wstring& artist, std::vector<std::wstring>& links, std::vector<SongCredit>& credited, std::wstring& err) {
    auto status = [](const std::wstring& t) { PostMessageW(g_wnd, WM_APP_ARTIST, 0, (LPARAM) new std::wstring(t)); };
    const std::wstring offline = L"YouTube Music couldn't be read. Check your connection and try again.";
    status(L"Reading the artist's page\x2026");
    std::string id = ToUtf8(artist);
    JNode page;
    if (id[0] == '@') {
        if (id.find_first_of("\"\\") != std::string::npos) { err = L"That isn't a YouTube Music artist link."; return false; }
        if (!YtMusicPost("navigation/resolve_url", "\"url\":\"https://music.youtube.com/" + id + "\"", L"ytartist", page)) { err = offline; return false; }
        id.clear();
        if (auto* e = JGet(JGet(&page, "endpoint"), "browseEndpoint")) id = JText(JGet(e, "browseId"));
        if (id.compare(0, 2, "UC")) { err = L"YouTube Music has no artist called " + artist + L"."; return false; }
    }
    if (!Browse(id, "", page)) { err = offline; return false; }
    ArtistPage a;
    a.ids.push_back(id);
    for (const char* h : { "musicImmersiveHeaderRenderer", "musicVisualHeaderRenderer" })
        for (auto* n : JAll(&page, h)) if (a.name.empty()) a.name = JRuns(JGet(n, "title"));

    // Albums, singles and EPs: the rows of releases, each with a "More" list if it's long.
    struct Release { std::string id; bool album; };
    std::vector<Release> rels;
    auto addRels = [&](const JNode* n, bool album) {
        for (auto* it : JAll(n, "musicTwoRowItemRenderer")) {
            std::string rid = RunId(it);
            if (rid.compare(0, 6, "MPREb_")) continue;
            // The release's own page often links music videos; its audio playlist has the album versions.
            for (auto* pl : JAll(it, "playlistId")) if (JText(pl).compare(0, 4, "OLAK") == 0) { rid = "VL" + JText(pl); break; }
            bool have = false;
            for (auto& r : rels) have |= r.id == rid;
            if (!have) rels.push_back({ rid, album });
        }
    };
    for (auto* row : JAll(&page, "musicCarouselShelfRenderer")) {
        const JNode* head = JGet(JGet(row, "header"), "musicCarouselShelfBasicHeaderRenderer");
        bool album = JRuns(JGet(head, "title")) == L"Albums";
        auto more = JAll(JGet(head, "moreContentButton"), "browseEndpoint");
        std::string mid = more.empty() ? "" : JText(JGet(more[0], "browseId"));
        if (mid.compare(0, 4, "MPAD")) { addRels(row, album); continue; }
        a.ids.push_back(mid.substr(4));
        JNode list;
        bool ok = Browse(mid, JText(JGet(more[0], "params")), list);
        if (ok) do addRels(&list, album); while (NextPage(list, ok));
        if (!ok) { err = offline; return false; }
    }
    for (size_t i = 0; i < rels.size() && !g_expandStop; i++) {
        status(a.name + L": reading release " + std::to_wstring(i + 1) + L" of " + std::to_wstring(rels.size()) + L" (" + Count(a.songs.size(), L"song") + L" so far)\x2026");
        JNode rel;
        if (!Browse(rels[i].id, "", rel)) { err = offline; return false; }
        auto heads = JAll(&rel, "musicResponsiveHeaderRenderer");
        const JNode* credits = heads.empty() ? nullptr : JGet(heads[0], "straplineTextOne");
        bool ok = true;
        int track = 0;  // the release's audio playlist is in album order
        do for (auto* it : JAll(&rel, "musicResponsiveListItemRenderer")) a.Add(*it, credits, rels[i].album, ++track); while (NextPage(rel, ok));
        if (!ok) { err = offline; return false; }
    }
    for (auto* shelf : JAll(&page, "musicShelfRenderer")) {  // Top songs, and the full list behind it
        if (g_expandStop) break;
        status(a.name + L": reading the song list\x2026");
        const JNode* e = JGet(JGet(shelf, "bottomEndpoint"), "browseEndpoint");
        JNode list;
        bool ok = true;
        if (!e) {
            for (auto* it : JAll(shelf, "musicResponsiveListItemRenderer")) a.Add(*it, nullptr, false);
        } else if ((ok = Browse(JText(JGet(e, "browseId")), JText(JGet(e, "params")), list))) {
            do for (auto* it : JAll(&list, "musicResponsiveListItemRenderer")) a.Add(*it, nullptr, false); while (NextPage(list, ok));
        }
        if (!ok) { err = offline; return false; }
    }
    if (a.songs.empty() && !g_expandStop) {
        err = L"No songs found on " + (a.name.empty() ? L"that page" : a.name + L"'s page") + L". Is it an artist's link?";
        return false;
    }
    for (auto& s : a.songs) {
        std::wstring l = L"https://www.youtube.com/watch?v=" + FromUtf8(s.vid);
        if (!s.by.empty() || s.track) credited.push_back({ FromUtf8(s.vid), s.by, s.track });
        if (std::find(links.begin(), links.end(), l) == links.end()) links.push_back(l);
    }
    return true;
}

static DWORD WINAPI ExpandThread(void* arg) {
    Expansion* x = (Expansion*)arg;
    for (auto& l : x->sources) {
        std::wstring artist = ArtistOfLink(l);
        if (g_expandStop) break;
        if (!artist.empty()) { if (!ExpandArtist(artist, x->links, x->credits, x->err)) break; }
        else if (std::find(x->links.begin(), x->links.end(), l) == x->links.end()) x->links.push_back(l);
    }
    PostMessageW(g_wnd, WM_APP_ARTIST, 1, (LPARAM)x);
    return 0;
}

// The link box grows with its lines (Layout) up to kMaxUrlRows, then scrolls.
static const int kMaxUrlRows = 6;
static int g_urlRows = 1;
static bool g_urlEmpty = true;

static std::wstring UrlText() {
    std::wstring t(GetWindowTextLengthW(g_url), L'\0');
    if (!t.empty()) GetWindowTextW(g_url, &t[0], (int)t.size() + 1);
    return t;
}

static void Layout();

static void OnUrlChanged() {
    bool empty = !GetWindowTextLengthW(g_url);
    if (empty != g_urlEmpty) InvalidateRect(g_url, nullptr, TRUE);  // the hint comes or goes
    g_urlEmpty = empty;
    int lines = (int)SendMessageW(g_url, EM_GETLINECOUNT, 0, 0), rows = std::min(lines, kMaxUrlRows);
    if (rows == g_urlRows) return;
    g_urlRows = rows;
    Layout();
}

static void SetUrlText(const std::wstring& t) {
    SetWindowTextW(g_url, t.empty() ? L"" : (t + L"\r\n").c_str());
    SendMessageW(g_url, EM_SETSEL, 0x7FFFFFFF, 0x7FFFFFFF);  // ready for the next link
    OnUrlChanged();  // multi-line edits don't send EN_CHANGE for this
}

// Enter in the link box: on to an empty line for the next link (never splitting the one the caret is in).
static void NextUrlLine() {
    DWORD a, b;
    SendMessageW(g_url, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
    int line = (int)SendMessageW(g_url, EM_LINEFROMCHAR, b, 0);
    int end = (int)SendMessageW(g_url, EM_LINEINDEX, line, 0);
    int len = (int)SendMessageW(g_url, EM_LINELENGTH, end, 0);
    if (len) {
        end += len;
        int next = (int)SendMessageW(g_url, EM_LINEINDEX, line + 1, 0);
        bool blank = next >= 0 && !SendMessageW(g_url, EM_LINELENGTH, next, 0);
        if (blank) end = next;
        SendMessageW(g_url, EM_SETSEL, end, end);
        if (!blank) SendMessageW(g_url, EM_REPLACESEL, TRUE, (LPARAM)L"\r\n");
        SendMessageW(g_url, EM_SCROLLCARET, 0, 0);
    }
    size_t n = SplitLinks(UrlText()).size();
    if (n && !g_dlProc && !g_dlFinishing && !g_expanding) SetStatus(Count(n, L"link") + L" queued. Shift+Enter or the Download button starts " + (n == 1 ? L"it." : L"them."));
}

// Ctrl+Delete in the link box: removes the row the caret is in, or every row the selection touches (Ctrl+Z undoes it).
static void DeleteUrlRows() {
    DWORD a, b;
    SendMessageW(g_url, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
    int first = (int)SendMessageW(g_url, EM_LINEFROMCHAR, a, 0), last = (int)SendMessageW(g_url, EM_LINEFROMCHAR, b, 0);
    if (last > first && (int)b == (int)SendMessageW(g_url, EM_LINEINDEX, last, 0)) last--;  // only its start is selected
    int start = (int)SendMessageW(g_url, EM_LINEINDEX, first, 0), end = (int)SendMessageW(g_url, EM_LINEINDEX, last + 1, 0);
    if (end < 0) {  // the last row: take the line break before it instead
        end = GetWindowTextLengthW(g_url);
        if (start) start -= 2;
    }
    if (start == end) return;
    SendMessageW(g_url, EM_SETSEL, start, end);
    SendMessageW(g_url, EM_REPLACESEL, TRUE, (LPARAM)L"");
    SendMessageW(g_url, EM_SCROLLCARET, 0, 0);
}

static LRESULT CALLBACK UrlSubclass(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    LRESULT r = DefSubclassProc(h, m, w, l);
    if (m == WM_PAINT && !GetWindowTextLengthW(h)) {  // multi-line edits have no cue banner
        HideCaret(h);
        HDC dc = GetDC(h);
        HGDIOBJ of = SelectObject(dc, g_font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, C_DIM);
        RECT rc;
        SendMessageW(h, EM_GETRECT, 0, (LPARAM)&rc);
        DrawTextW(dc, L"Paste YouTube links: Enter for the next one, Shift+Enter to download", -1, &rc, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, of);
        ReleaseDC(h, dc);
        ShowCaret(h);
    }
    return r;
}

static void LaunchDownload(const std::vector<std::wstring>& sources, const std::vector<std::wstring>& links);

// Pause: once yt-dlp is done with the song it's on (downloaded, converted, tagged), DlReader suspends it and
// everything it started as it moves on to the next link ("Extracting URL"); Resume lets it carry on from there.
static std::vector<HANDLE> g_dlPaused;  // the suspended processes; empty when not paused (guarded by g_dlLock)
typedef LONG(NTAPI* NtProcFn)(HANDLE);

// The pause button: "Pause", "Pausing" (filled: waiting for the song to finish) or "Resume" (play icon).
static void UpdatePause() {
    EnterCriticalSection(&g_dlLock);
    bool waiting = g_dlPaused.empty() && g_dlPauseWanted;
    const wchar_t* t = !g_dlPaused.empty() ? L"Resume" : waiting ? L"Pausing" : L"Pause";
    LeaveCriticalSection(&g_dlLock);
    SetButtonText(IDC_PAUSE, t);
    SetButtonLook(g_btn[IDC_PAUSE - IDC_OPEN], waiting ? BTN_FILLED : BTN_LINK);
}

static void ShowPause(bool show) {
    HWND b = g_btn[IDC_PAUSE - IDC_OPEN];
    UpdatePause();
    if (!IsWindowVisible(b) != !show) { ShowWindow(b, show ? SW_SHOWNA : SW_HIDE); Layout(); }
}

static void ResumeDownload(bool closeOnly = false) {
    static NtProcFn resume = (NtProcFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtResumeProcess");
    for (HANDLE p : g_dlPaused) { if (!closeOnly && resume) resume(p); CloseHandle(p); }
    g_dlPaused.clear();
}

static void PauseDownload() {
    static NtProcFn suspend = (NtProcFn)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSuspendProcess");
    if (!g_dlProc || !suspend) return;
    std::vector<DWORD> tree = { GetProcessId(g_dlProc) };
    FILETIME rootMade, x1, x2, x3;
    GetProcessTimes(g_dlProc, &rootMade, &x1, &x2, &x3);
    // Again until nothing new turns up: a child may start between the snapshot and its parent's suspension.
    for (size_t done = 0, found = 1; found;) {
        found = 0;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) break;
        PROCESSENTRY32W pe = { sizeof(pe) };
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
            if (std::find(tree.begin(), tree.end(), pe.th32ProcessID) != tree.end() ||
                std::find(tree.begin(), tree.end(), pe.th32ParentProcessID) == tree.end()) continue;
            HANDLE h = OpenProcess(PROCESS_SUSPEND_RESUME | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            FILETIME made;
            // started after yt-dlp: not an older process left with a reused parent ID
            if (h && GetProcessTimes(h, &made, &x1, &x2, &x3) && CompareFileTime(&made, &rootMade) >= 0) {
                tree.push_back(pe.th32ProcessID);
                found++;
            }
            if (h) CloseHandle(h);
        }
        CloseHandle(snap);
        for (; done < tree.size(); done++) {
            HANDLE h = done ? OpenProcess(PROCESS_SUSPEND_RESUME, FALSE, tree[done]) : nullptr;
            if (!done) DuplicateHandle(GetCurrentProcess(), g_dlProc, GetCurrentProcess(), &h, 0, FALSE, DUPLICATE_SAME_ACCESS);
            if (!h) continue;
            if (suspend(h) >= 0) g_dlPaused.push_back(h);
            else CloseHandle(h);
        }
    }
}

static void TogglePause() {
    if (!g_dlProc) return;
    EnterCriticalSection(&g_dlLock);
    const wchar_t* msg;
    if (!g_dlPaused.empty()) {
        ResumeDownload();
        msg = L"Resuming\x2026";
    } else if (g_dlPauseWanted) {
        g_dlPauseWanted = false;
        msg = L"Not pausing after all.";
    } else {
        g_dlPauseWanted = true;
        msg = L"Pausing once this song is done\x2026";
    }
    LeaveCriticalSection(&g_dlLock);
    UpdatePause();
    SetStatus(msg);
}

static void StartDownload() {
    if (g_dlProc) {
        if (MessageBoxW(g_wnd, L"Stop the download?", L"Pretz", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
            if (!g_dlProc) return;  // it finished while the question was up
            // ffmpeg may be a child of yt-dlp; kill the whole tree.
            g_dlStopped = true;
            DWORD pid = GetProcessId(g_dlProc);
            DWORD code;
            RunHidden(L"taskkill /F /T /PID " + std::to_wstring(pid), code);
        }
        return;
    }
    if (g_dlFinishing) {  // Stop during the album art: skip the rest, save and rename what we have
        g_artStop = true;
        SetStatus(L"Skipping the rest of the album art\x2026");
        return;
    }
    if (g_expanding) { g_expandStop = true; SetStatus(L"Stopping\x2026"); return; }
    if (g_toolsBusy) { SetStatus(L"Still setting up yt-dlp\x2026"); return; }
    std::vector<std::wstring> links = SplitLinks(UrlText());
    if (links.empty()) { SetFocus(g_url); SetStatus(L"Paste a YouTube (or any yt-dlp supported) link into the box first."); return; }
    std::wstring yt = FindTool(L"yt-dlp.exe"), ff = FindTool(L"ffmpeg.exe");
    if (yt.empty() || ff.empty()) {
        std::wstring need = yt.empty() && ff.empty() ? L"yt-dlp and ffmpeg" : yt.empty() ? L"yt-dlp" : L"ffmpeg";
        std::wstring msg = L"Downloading needs " + need + L", which " + (yt.empty() && ff.empty() ? L"aren't" : L"isn't") +
                           L" installed.\n\nPretz can fetch the official builds from GitHub into\n" + ToolsDir() +
                           L"\n(ffmpeg is about 200 MB). Download now?";
        if (MessageBoxW(g_wnd, msg.c_str(), L"Pretz", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) return;
        g_toolsBusy = true;
        SetButtonText(IDC_DOWNLOAD, L"Setting up\x2026");
        CloseHandle(CreateThread(nullptr, 0, ToolsThread, (void*)(INT_PTR)((yt.empty() ? 1 : 0) | (ff.empty() ? 2 : 0)), 0, nullptr));
        return;
    }
    if (!g_ytSwitchTried && !_wcsicmp(yt.c_str(), (ToolsDir() + L"\\yt-dlp.exe").c_str())) {
        // Pretz's own one-file yt-dlp from before: swap it for the faster-starting folder build, once.
        g_ytSwitchTried = true;
        g_toolsBusy = true;
        SetButtonText(IDC_DOWNLOAD, L"Setting up\x2026");
        SetStatus(L"Switching to yt-dlp's faster-starting build (once, about 24 MB)\x2026");
        CloseHandle(CreateThread(nullptr, 0, ToolsThread, (void*)(INT_PTR)(1 | 4), 0, nullptr));
        return;
    }
    std::wstring dest = g_folder;
    if (dest.empty() || GetFileAttributesW(dest.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (!PickFolder(dest, L"Where should downloads go?")) return;
        g_folder = dest;
        SaveSettings();
    }
    g_dlDest = dest;
    for (auto& l : links) {
        if (ArtistOfLink(l).empty()) continue;
        Expansion* x = new Expansion;
        x->sources = links;
        g_expandStop = false;
        g_expanding = true;
        SetButtonText(IDC_DOWNLOAD, L"Stop");
        CloseHandle(CreateThread(nullptr, 0, ExpandThread, x, 0, nullptr));
        return;
    }
    g_dlCredits.clear();
    LaunchDownload(links, links);
}

static void OnArtistMsg(WPARAM w, LPARAM l) {
    if (w == 0) {
        std::wstring* s = (std::wstring*)l;
        if (!g_expandStop) SetStatus(*s);
        delete s;
        return;
    }
    Expansion* x = (Expansion*)l;
    g_expanding = false;
    SetButtonText(IDC_DOWNLOAD, L"Download");
    if (g_expandStop) SetStatus(L"Stopped. Nothing was downloaded.");
    else if (!x->err.empty()) {
        SetStatus(L"Nothing was downloaded.");
        MessageBoxW(g_wnd, x->err.c_str(), L"Pretz", MB_ICONWARNING);
    } else {
        g_dlCredits = x->credits;
        LaunchDownload(x->sources, x->links);
    }
    delete x;
}

// Runs yt-dlp on the links, into g_dlDest.
static bool RunYtDlp(const std::vector<std::wstring>& links) {
    std::wstring yt = FindTool(L"yt-dlp.exe"), ff = FindTool(L"ffmpeg.exe"), dest = g_dlDest;
    std::string list;  // in a file: an artist's songs could be too long for a command line
    for (auto& l : links) list += ToUtf8(l) + "\n";
    std::wstring listPath = InfoDir() + L"\\links.txt";
    HANDLE lf = CreateFileW(listPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD wrote = 0;
    if (lf != INVALID_HANDLE_VALUE) { WriteFile(lf, list.data(), (DWORD)list.size(), &wrote, nullptr); CloseHandle(lf); }
    if (wrote != list.size()) { SetStatus(L"Couldn't write " + listPath + L": " + LastErrorText()); return false; }
    const std::wstring tmpl = L"%(playlist_index&{} - |)s%(title)s [pz-%(id).20s].%(ext)s";  // StripDlMark
    std::wstring cmd = L"\"" + yt + L"\" -x --audio-format " + g_dlFmt +
                       L" --audio-quality 0 --embed-metadata --embed-thumbnail --convert-thumbnails jpg"
                       L" --parse-metadata \":(?P<meta_comment>)\" --parse-metadata \":(?P<meta_purl>)\""  // no video link,
                       L" --parse-metadata \":(?P<meta_description>)\" --parse-metadata \":(?P<meta_synopsis>)\""  // no description,
                       L" --parse-metadata \":(?P<meta_genre>)\""  // no genre (YouTube's video category, \"Music\")
                       L" --newline --no-colors --no-write-playlist-metafiles --write-info-json" +
                       (g_dlCustomNames ? L"" : L" --force-overwrites") +  // leftovers of an interrupted download
                       (g_dlPass ? L" -f \"ba[protocol^=m3u8]/ba/b\"" : L"") +  // a retry: these streams aren't refused
                       L" --ffmpeg-location \"" + DirOf(ff) + L"\" -P \"" + dest + L"\" -o \"" + tmpl + L"\""
                       L" -o \"infojson:" + InfoDir() + L"\\" + tmpl + L"\" " + g_ytArgs + L" -a \"" + listPath + L"\"";
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi;
    SetEnvironmentVariableW(L"PYTHONIOENCODING", L"utf-8");
    SetEnvironmentVariableW(L"PYTHONUTF8", L"1");
    if (!CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, dest.c_str(), &si, &pi)) {
        CloseHandle(rd);
        CloseHandle(wr);
        SetStatus(L"Couldn't start yt-dlp: " + LastErrorText());
        return false;
    }
    CloseHandle(wr);
    CloseHandle(pi.hThread);
    g_dlProc = pi.hProcess;
    EnterCriticalSection(&g_dlLock);
    g_dlLines.clear();
    g_dlLinks = links;
    g_dlIsList.assign(links.size(), 0);
    g_dlVideo.clear();
    g_dlLink = -1;
    g_dlSongs = g_dlListSize = 0;
    g_dlCurrent.clear();
    LeaveCriticalSection(&g_dlLock);
    g_dlThread = CreateThread(nullptr, 0, DlReader, rd, 0, nullptr);
    SetButtonText(IDC_DOWNLOAD, L"Stop");
    ShowPause(true);
    SetStatus(g_dlPass ? L"Trying " + Count(links.size(), L"song") + L" again that YouTube refused\x2026" : L"Starting yt-dlp\x2026");
    return true;
}

static void LaunchDownload(const std::vector<std::wstring>& sources, const std::vector<std::wstring>& links) {
    g_dlAdded.clear();
    g_dlEarly.clear();
    g_dlQueued.clear();
    g_dlStopped = false;
    g_dlCustomNames = (L" " + g_ytArgs).find(L" -o") != std::wstring::npos || g_ytArgs.find(L"--output") != std::wstring::npos;
    g_dlFmt = kFormats[g_fmtIdx];
    g_dlBefore.clear();
    ListAudioIn(g_dlDest, g_dlBefore);
    for (auto& p : g_dlBefore) p = Lower(p);
    std::sort(g_dlBefore.begin(), g_dlBefore.end());
    g_dlPass = 0;
    g_dlSources = sources;
    for (auto* v : { &g_dlErrors, &g_dlFailed, &g_dlRetry, &g_dlBroken }) v->clear();
    RunYtDlp(links);
}

static int g_dlItem, g_dlItems;

static void OnDlLine(bool paused) {
    static int s_link;
    std::wstring line;
    EnterCriticalSection(&g_dlLock);
    int link = g_dlLink;
    bool stopped = !g_dlPaused.empty(), lists = false, waiting = g_dlPauseWanted;
    int done = g_dlSongs, listSize = g_dlListSize;
    for (char l : g_dlIsList) lists |= l;
    if (!g_dlLines.empty()) line = g_dlLines.back();
    LeaveCriticalSection(&g_dlLock);
    if (paused) UpdatePause();
    if (stopped) {  // lines yt-dlp printed just before it was suspended don't replace this
        // how many there are: an album's count (one playlist), or one link per song (an artist, a list of songs)
        int total = g_dlLinks.size() == 1 && lists ? listSize : lists ? 0 : (int)g_dlLinks.size();
        std::wstring s = !done ? L"Paused before the first song" : total > done ? L"Paused after " + std::to_wstring(done) + L" of " + Count(total, L"song")
                                                                             : L"Paused after " + Count(done, L"song");
        SetStatus((g_dlPass ? L"Retry \x00B7 " : L"") + s + L". The play button resumes.");
        return;
    }
    if (line.empty()) return;
    if (link != s_link) { s_link = link; g_dlItem = g_dlItems = 0; }  // the last playlist's count
    int a, b;
    if (swscanf(line.c_str(), L"[download] Downloading item %d of %d", &a, &b) == 2) { g_dlItem = a; g_dlItems = b; }
    std::wstring prefix = g_dlItems > 1 ? L"Item " + std::to_wstring(g_dlItem) + L" of " + std::to_wstring(g_dlItems) + L" \x00B7 " : L"";
    if (g_dlPass) prefix = L"Retry \x00B7 " + prefix;
    if (g_dlLinks.size() > 1 && link >= 0) prefix = L"Link " + std::to_wstring(link + 1) + L" of " + std::to_wstring(g_dlLinks.size()) + L" \x00B7 " + prefix;
    if (waiting) prefix = L"Pausing after this song \x00B7 " + prefix;
    auto starts = [&](const wchar_t* pre) { return line.compare(0, wcslen(pre), pre) == 0; };
    if (starts(L"[download] ") && line.find(L'%') != std::wstring::npos) {
        SetStatus(prefix + L"Downloading " + Trim(line.substr(11)));
    } else if (starts(L"[ExtractAudio]")) {
        SetStatus(prefix + L"Converting to " + kFormats[g_fmtIdx] + L"\x2026");
    } else if (starts(L"[EmbedThumbnail]") || starts(L"[Metadata]")) {
        SetStatus(prefix + L"Embedding tags and cover\x2026");
    } else if (line[0] == L'[') {
        SetStatus(prefix + line);
    }
}

// A download ends in two steps: OnDlDone adds and tidies the new files and closes the album art lookup,
// which started with the first info.json and is usually nearly done (the Download button stays "Stop", which skips
// the rest of it); FinishDownload then saves and renames them.
static DWORD g_dlCode;

// yt-dlp wrote a song's info.json, before downloading it: that's all the album art lookup needs, so it starts now
// and runs while yt-dlp downloads and converts. Covers that arrive before the file is listed wait in g_dlEarly.
static void QueueLookup(const Track& t) {
    if (g_artSize <= 0) return;
    if (std::find(g_dlQueued.begin(), g_dlQueued.end(), Lower(t.path)) != g_dlQueued.end()) return;  // a retry
    g_dlQueued.push_back(Lower(t.path));
    if (g_dlRun) g_dlRun->Push(ArtJobFor(t));
    else g_dlRun = StartArt(ArtJobFor(t));
}

static bool IsDlName(const std::wstring& path) { return StripDlMark(Stem(path)) != Stem(path); }

// FixTrack for a download. Its metadata can list songwriters and band members as artists; an artist page doesn't.
static void FixDownload(Track& t) {
    FixTrack(t);
    for (auto& c : g_dlCredits) {
        if (t.path.find(L" [pz-" + c.vid + L"]") == std::wstring::npos) continue;
        if (!c.artist.empty()) t.cur.v[F_ARTIST] = c.artist;
        // yt-dlp gets one link per song, so it never knows the song's place on the album
        if (c.track && t.cur.v[F_TRACK].empty()) t.cur.v[F_TRACK] = std::to_wstring(c.track);
    }
}

static void OnDlInfo(std::wstring* p) {
    std::wstring name = p->substr(p->find_last_of(L"\\/") + 1);
    delete p;
    static const wchar_t kExt[] = L".info.json";
    size_t n = wcslen(kExt);
    if (!g_dlProc || name.size() <= n || _wcsicmp(name.c_str() + name.size() - n, kExt)) return;
    Track t;
    t.path = g_dlDest + L"\\" + name.substr(0, name.size() - n) + L"." + g_dlFmt;  // where the song will be
    auto old = std::lower_bound(g_dlBefore.begin(), g_dlBefore.end(), Lower(t.path));
    if (old != g_dlBefore.end() && *old == Lower(t.path)) {
        if (!IsDlName(t.path)) return;
        g_dlBefore.erase(old);  // left by an interrupted download, and being downloaded again
    }
    Info in;
    if (!LoadInfo(t.path, in)) return;
    FixDownload(t);  // title and artist from the info.json, as they'll be once downloaded
    QueueLookup(t);
}

static void TidyDownload(Track& t) {
    FixDownload(t);
    t.tidied = true;
    for (auto& e : g_dlEarly) {
        if (_wcsicmp(e.path.c_str(), t.path.c_str())) continue;
        if (e.cover) { t.coverOp = COVER_SET; t.cover = e.cover; }
    }
}

// Lists and tidies the new files, with any lookup results that came in before them (or starts their lookup now,
// if yt-dlp's output didn't show their info.json).
static void AddDownloaded(const std::vector<std::wstring>& paths) {
    for (int i : AddFiles(paths)) {
        Track& t = g_tracks[i];
        TidyDownload(t);
        g_dlAdded.push_back(t.path);
        QueueLookup(t);
    }
}

// Deletes what an unfinished song left in the folder (thumbnail, parts), with audio: the song's own file too.
static void DeleteLeftovers(const std::wstring& stem, bool audio) {
    if (stem.find(L" [pz-") == std::wstring::npos) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((g_dlDest + L"\\" + stem + L".*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring n = fd.cFileName;
        if (StartsWithI(n, (stem + L".").c_str()) && (audio || FormatOf(n.c_str()) == FMT_NONE || StartsWithI(n, (stem + L".temp.").c_str())))
            DeleteFileW((g_dlDest + L"\\" + n).c_str());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

static void OnDlDone(DWORD code) {
    WaitForSingleObject(g_dlThread, 2000);
    CloseHandle(g_dlThread);
    CloseHandle(g_dlProc);
    g_dlThread = g_dlProc = nullptr;
    g_dlItem = g_dlItems = 0;
    EnterCriticalSection(&g_dlLock);
    ResumeDownload(true);  // stopped while paused: those processes are gone
    LeaveCriticalSection(&g_dlLock);
    if (!g_dlStopped && !g_dlRetry.empty()) {
        std::vector<std::wstring> again;
        again.swap(g_dlRetry);
        g_dlPass++;
        if (RunYtDlp(again)) return;
        g_dlFailed.insert(g_dlFailed.end(), again.begin(), again.end());
    }
    g_dlPauseWanted = false;  // a retry pass above keeps it
    ShowPause(false);
    for (auto& stem : g_dlBroken) DeleteLeftovers(stem, false);
    if (g_dlStopped) DeleteLeftovers(g_dlCurrent, true);
    std::vector<std::wstring> now, fresh;
    ListAudioIn(g_dlDest, now);
    for (auto& p : now)  // only files with Pretz's mark: others may have come from elsewhere meanwhile
        if ((g_dlCustomNames || IsDlName(p)) && !std::binary_search(g_dlBefore.begin(), g_dlBefore.end(), Lower(p))) fresh.push_back(p);
    if (!g_folder.empty() && _wcsicmp(g_folder.c_str(), g_dlDest.c_str()) && g_tracks.empty()) g_folder = g_dlDest;
    AddDownloaded(fresh);
    std::vector<int> added;
    for (auto& p : g_dlAdded)
        for (size_t i = 0; i < g_tracks.size(); i++)
            if (!_wcsicmp(g_tracks[i].path.c_str(), p.c_str())) added.push_back((int)i);
    g_dlCode = code;
    RefreshAll();  // first: the list has to know about the new rows to select them
    SelectTracks(added);
    FillFields();
    if (g_dlRun) {  // the lookup finishes the songs still queued, then FinishDownload
        g_dlRun->Close();
        g_dlRun = nullptr;
        g_dlFinishing = true;
        SetStatus(L"Downloaded " + Count(added.size(), L"file") + L". Getting album art\x2026");
        return;
    }
    FinishDownload();
}

// Asks once about all the downloaded songs that are already in the folder. Returns the lower-cased paths to replace.
static std::vector<std::wstring> AskReplace(const std::vector<int>& added) {
    std::vector<std::wstring> taken;
    if (g_dlStopped) return taken;
    std::wstring names;
    for (int i : added) {
        std::wstring dst = DownloadTarget(g_tracks[i]), low = Lower(dst);
        if (!FileExists(dst) || std::find(taken.begin(), taken.end(), low) != taken.end()) continue;
        bool own = false;  // one of the new files, not an older song
        for (int j : added) own |= Lower(g_tracks[j].path) == low;
        if (own) continue;
        taken.push_back(low);
        if (taken.size() <= 10) names += L"\n    " + Stem(dst);
    }
    if (taken.empty()) return taken;
    size_t n = taken.size();
    if (n > 10) names += L"\n    and " + std::to_wstring(n - 10) + L" more";
    std::wstring msg = (n == 1 ? std::wstring(L"This song is") : std::to_wstring(n) + L" of these songs are") + L" already in the folder:\n" + names +
                       (n == 1 ? L"\n\nReplace it with the new download?" : L"\n\nReplace all of them with the new downloads?") +
                       L"\n\nYes deletes the old " + (n == 1 ? L"file" : L"files") + L" for good. No keeps both.";
    if (MessageBoxW(g_wnd, msg.c_str(), L"Pretz", MB_YESNO | MB_ICONQUESTION) != IDYES) taken.clear();
    return taken;
}

static void FinishDownload() {
    g_dlFinishing = false;
    SetButtonText(IDC_DOWNLOAD, L"Download");
    // The list may have been reloaded, or another folder opened, during the lookup: finish the files all the same.
    std::vector<std::wstring> there;
    for (auto& p : g_dlAdded) if (FileExists(p)) there.push_back(p);
    AddFiles(there);
    std::vector<int> added;
    for (auto& p : g_dlAdded)
        for (size_t i = 0; i < g_tracks.size(); i++)
            if (!_wcsicmp(g_tracks[i].path.c_str(), p.c_str())) {
                if (!g_tracks[i].tidied) TidyDownload(g_tracks[i]);
                added.push_back((int)i);
            }
    g_dlAdded.clear();
    g_dlEarly.clear();
    int saveFails = 0, renameFails = 0, replaced = 0, replaceFails = 0;
    std::vector<std::wstring> replace = AskReplace(added);
    std::vector<char> gone(g_tracks.size(), 0);  // rows of replaced files
    for (int i : added) {
        Track& t = g_tracks[i];
        if (g_cropThumbs && t.coverOp == COVER_KEEP && t.hasCover) {  // no album art: crop yt-dlp's video thumbnail
            auto c = CoverOf(t);
            if (c) {
                UINT cw = 0, ch = 0;
                if (IWICBitmapSource* src = DecodeImage(c->data)) { src->GetSize(&cw, &ch); src->Release(); }
                if (cw != ch) if (auto sq = SquareCrop(*c)) { t.coverOp = COVER_SET; t.cover = sq; }
            }
        }
        std::wstring err;
        bool saved = !IsDirty(t) || SaveTrack(t, err);
        saveFails += !saved;
        std::wstring dst = DownloadTarget(t);
        auto r = std::find(replace.begin(), replace.end(), Lower(dst));
        if (saved && r != replace.end()) {
            replace.erase(r);  // a second new song with this name must not replace the first
            if (RenameDownload(t, dst, true)) {
                replaced++;
                for (size_t k = 0; k < g_tracks.size(); k++)
                    if ((int)k != i && !_wcsicmp(g_tracks[k].path.c_str(), t.path.c_str())) gone[k] = 1;
                continue;
            }
            replaceFails++;  // in use: keep both
        }
        if (!RenameDownload(t, dst, false)) renameFails++;
    }
    if (replaced) {
        std::vector<std::wstring> paths;
        for (int i : added) paths.push_back(g_tracks[i].path);
        DropTracks(gone);
        added.clear();
        for (auto& p : paths)
            for (size_t i = 0; i < g_tracks.size(); i++)
                if (g_tracks[i].path == p) added.push_back((int)i);
        ListView_SetItemCountEx(g_list, g_rows.size(), LVSICF_NOSCROLL);
        SelectTracks(added);
    }
    RefreshAll();
    FillFields();
    std::wstring errors;
    EnterCriticalSection(&g_dlLock);
    for (size_t i = 0; i < g_dlErrors.size() && i < 12; i++) errors += g_dlErrors[i] + L"\n";
    if (g_dlErrors.size() > 12) errors += L"and " + std::to_wstring(g_dlErrors.size() - 12) + L" more\n";
    LeaveCriticalSection(&g_dlLock);
    if (!added.empty()) {
        // Left in the box: links that failed, after Stop the ones it didn't finish, and any added meanwhile.
        std::vector<std::wstring> keep;
        keep.insert(keep.end(), g_dlFailed.begin(), g_dlFailed.end());
        keep.insert(keep.end(), g_dlRetry.begin(), g_dlRetry.end());  // stopped before their turn
        if (g_dlStopped) keep.insert(keep.end(), g_dlLinks.begin() + std::max(g_dlLink, 0), g_dlLinks.end());
        for (auto& l : SplitLinks(UrlText()))
            if (std::find(g_dlSources.begin(), g_dlSources.end(), l) == g_dlSources.end()) keep.push_back(l);
        std::wstring left;
        for (auto& l : keep) left += (left.empty() ? L"" : L"\r\n") + l;
        SetUrlText(left);
        std::wstring s = L"Downloaded " + Count(added.size(), L"file") + (g_dlRename ? L", tagged, saved and named \"Title - Artist\"." : L", tagged and saved.");
        if (replaced) s += L" Replaced " + Count(replaced, L"old file") + L".";
        if (replaceFails) s += L" " + std::to_wstring(replaceFails) + L" couldn't be replaced (file in use?), so both were kept.";
        if (saveFails) s += L" " + std::to_wstring(saveFails) + L" couldn't be saved (Ctrl+S to retry).";
        if (renameFails) s += L" " + std::to_wstring(renameFails) + L" couldn't be renamed.";
        SetStatus(s);
    } else {
        SetStatus(g_dlCode ? L"yt-dlp failed (exit code " + std::to_wstring(g_dlCode) + L")." : L"yt-dlp finished, but no new files appeared (already downloaded?).");
    }
    if (!errors.empty() && !g_closing) MessageBoxW(g_wnd, (L"yt-dlp reported:\n\n" + errors).c_str(), L"Pretz", MB_ICONWARNING);
}

// ---------------------------------------------------------------------------
// Layout and painting

static void UpdateSaveButton() {
    int n = DirtyCount();
    HWND b = g_btn[IDC_SAVE - IDC_OPEN];
    std::wstring t = n ? L"Save (" + std::to_wstring(n) + L")" : L"Save";
    SetWindowTextW(b, t.c_str());
    SetButtonLook(b, n ? BTN_ACCENT : BTN_FILLED);
}

// Calibri (a Windows system font; Regular and Bold only) for text, the system icon font for glyphs.
static void CreateFonts() {
    for (HFONT* f : { &g_font, &g_fontBold, &g_fontSmall, &g_fontLabel, &g_fontTitle, &g_fontArtist, &g_fontHead, &g_fontIcon, &g_fontIconBig })
        if (*f) DeleteObject(*f);
    auto mk = [](int px, int weight, const wchar_t* face = L"Calibri") {
        return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
    };
    g_font = mk(16, FW_NORMAL);
    g_fontBold = mk(16, FW_BOLD);
    g_fontSmall = mk(14, FW_NORMAL);
    g_fontLabel = mk(12, FW_BOLD);
    g_fontTitle = mk(24, FW_BOLD);
    g_fontArtist = mk(18, FW_NORMAL);
    g_fontHead = mk(28, FW_BOLD);
    // Segoe Fluent Icons is Windows 11's; Segoe MDL2 Assets has the same code points on Windows 10.
    static const wchar_t* icons = nullptr;
    if (!icons) {
        icons = L"Segoe MDL2 Assets";
        HDC dc = GetDC(nullptr);
        LOGFONTW lf = {};
        lf.lfCharSet = DEFAULT_CHARSET;
        wcscpy(lf.lfFaceName, L"Segoe Fluent Icons");
        EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int { *(const wchar_t**)p = L"Segoe Fluent Icons"; return 0; },
                            (LPARAM)&icons, 0);
        ReleaseDC(nullptr, dc);
    }
    g_fontIcon = mk(16, FW_NORMAL, icons);
    g_fontIconBig = mk(44, FW_NORMAL, icons);
}

static void ApplyFonts() {
    EnumChildWindows(g_wnd, [](HWND c, LPARAM) -> BOOL { SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE); return TRUE; }, 0);
    for (auto l : g_label) if (l) SendMessageW(l, WM_SETFONT, (WPARAM)g_fontLabel, TRUE);
    SendMessageW(g_edit[F_TITLE], WM_SETFONT, (WPARAM)g_fontTitle, TRUE);
    SendMessageW(g_edit[F_ARTIST], WM_SETFONT, (WPARAM)g_fontArtist, TRUE);
    SendMessageW(ListView_GetHeader(g_list), WM_SETFONT, (WPARAM)g_fontLabel, TRUE);
    // Fields have no box, so their text lines up with the labels above them.
    for (auto e : g_edit) SendMessageW(e, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    // A one-pixel-wide image list is the simplest way to give a report list taller rows.
    if (g_rowImages) ImageList_Destroy(g_rowImages);
    g_rowImages = ImageList_Create(1, S(34), ILC_COLOR32, 1, 0);
    ListView_SetImageList(g_list, g_rowImages, LVSIL_SMALL);
}

static const wchar_t* const kCols[] = { L"", L"#", L"Title", L"Artist", L"Album", L"Album artist", L"Year", L"File" };
static const int kColW[] = { 22, 40, 230, 150, 170, 120, 52, 240 };
static const int kColField[] = { -1, F_TRACK, F_TITLE, F_ARTIST, F_ALBUM, F_ALBUMARTIST, F_YEAR, -2 };
static const int kColCount = sizeof(kCols) / sizeof(kCols[0]);

static void Layout() {
    RECT cr;
    GetClientRect(g_wnd, &cr);
    int pad = S(16), W = cr.right, H = cr.bottom;
    int barH = S(38), top = S(12);
    auto mv = [](HWND h, int x, int y, int w, int hh) { if (h) SetWindowPos(h, nullptr, x, y, w, hh, SWP_NOZORDER | SWP_NOACTIVATE); };
    auto btn = [](int id) { return g_btn[id - IDC_OPEN]; };

    // Top bar: Open, the link pill (format + Download inside it), Save.
    int x = pad;
    mv(btn(IDC_OPEN), x, top, S(96), barH);
    x += S(96) + S(8);
    int saveW = S(112);
    mv(btn(IDC_SAVE), W - pad - saveW, top, saveW, barH);
    mv(btn(IDC_SETTINGS), W - pad - saveW - S(8) - barH, top, barH, barH);
    int right = W - pad - saveW - S(8) - barH - S(12);
    const int ip = S(18), lblH = S(18), fldH = S(30), gap = S(10), ib = S(34);  // the inspector card's measures
    const int fieldsH = 4 * (lblH + fldH + gap), cardH = ip + S(8) + ib + S(14) + S(38) + S(30) + S(14) + fieldsH + ip;  // without the cover
    int fh = S(20), urlH = fh;  // the text's height; more lines make the pill taller
    if (g_urlRows > 1) {
        HDC dc = GetDC(g_wnd);
        HGDIOBJ of = SelectObject(dc, g_font);
        TEXTMETRICW tm;
        GetTextMetricsW(dc, &tm);
        SelectObject(dc, of);
        ReleaseDC(g_wnd, dc);
        // Only as many lines as leave room for the inspector's fields under a small cover; the rest scrolls.
        int room = H - (top + barH + S(22) + cardH + S(48) + S(30) + S(10));
        int rows = std::min(g_urlRows, 1 + std::max(0, room) / (int)tm.tmHeight);
        urlH = std::max(fh, (int)tm.tmHeight * rows);
    }
    int grow = urlH - fh;
    g_urlFrame = { x, top, right, top + barH + grow };
    int in = S(4), fmtW = S(58), bh = barH - 2 * in, dlW = bh + S(6);
    mv(btn(IDC_DOWNLOAD), right - in - dlW, top + in, dlW, bh);
    {   // Round its right side to follow the pill's end, so its corners don't poke past the curve.
        HRGN rg = CreateRoundRectRgn(0, 0, dlW + 1, bh + 1, bh, bh), sq = CreateRectRgn(0, 0, dlW / 2, bh);
        CombineRgn(rg, rg, sq, RGN_OR);
        DeleteObject(sq);
        SetWindowRgn(btn(IDC_DOWNLOAD), rg, TRUE);
    }
    int fr = right - in - dlW - S(4);  // the format chip's right edge
    if (IsWindowVisible(btn(IDC_PAUSE))) {  // while yt-dlp runs
        mv(btn(IDC_PAUSE), fr - dlW, top + in, dlW, bh);
        fr -= dlW + S(4);
    }
    mv(btn(IDC_FMT), fr - fmtW, top + in, fmtW, bh);
    int ux = x + S(40);
    mv(g_url, ux, top + (barH - fh) / 2, fr - fmtW - S(12) - ux, urlH);
    if (g_urlRows > 1) {  // it may have scrolled before it grew
        SendMessageW(g_url, EM_LINESCROLL, 0, -(LPARAM)SendMessageW(g_url, EM_GETFIRSTVISIBLELINE, 0, 0));
        SendMessageW(g_url, EM_SCROLLCARET, 0, 0);
    }

    int panelW = S(340), px = W - pad - panelW, statusH = S(30);
    g_statusRect = { 0, H - statusH, W, H };
    int y1 = top + barH + grow + S(22), listR = px - S(20), headH = S(56);

    // Header: folder name on the left, bulk actions as quiet text buttons on the right (icons only when narrow).
    static const int acts[] = { IDC_FIX, IDC_NUMBER, IDC_PARSE, IDC_RENAME, IDC_REVERT };
    const int nacts = sizeof(acts) / sizeof(acts[0]);
    int aw[nacts], total = 0;
    HDC mdc = GetDC(g_wnd);
    HGDIOBJ mof = SelectObject(mdc, g_font);
    for (int i = 0; i < nacts; i++) {
        wchar_t t[64];
        GetWindowTextW(btn(acts[i]), t, 64);
        SIZE ts;
        GetTextExtentPoint32W(mdc, t, (int)wcslen(t), &ts);
        aw[i] = ts.cx + S(16 + 8 + 24);  // icon, gap, padding (DrawButtonItem needs 20 of it)
        total += aw[i] + S(4);
    }
    SelectObject(mdc, mof);
    ReleaseDC(g_wnd, mdc);
    bool compact = total > listR - pad - S(180);
    int bx = listR;
    for (int i = nacts - 1; i >= 0; i--) {
        int w = compact ? S(40) : aw[i];
        bx -= w;
        mv(btn(acts[i]), bx, y1 + (headH - S(36)) / 2, w, S(36));
        bx -= S(4);
    }
    g_headRect = { pad, y1, bx - S(12), y1 + headH };

    int ly = y1 + headH + S(10);
    mv(g_list, pad, ly, listR - pad, H - statusH - S(6) - ly);
    int listW = listR - pad;
    // Columns share the visible width (no horizontal scrolling): fixed ones first, the rest by weight.
    static const int weight[kColCount] = { 0, 0, 30, 20, 20, 14, 0, 22 };
    int fixed = 0, wsum = 0;
    for (int i = 0; i < kColCount; i++) { if (!weight[i]) fixed += S(kColW[i]); wsum += weight[i]; }
    int room = std::max(S(300), listW - fixed - GetSystemMetricsForDpi(SM_CXVSCROLL, g_dpi) - S(4));
    for (int i = 0; i < kColCount; i++) ListView_SetColumnWidth(g_list, i, weight[i] ? room * weight[i] / wsum : S(kColW[i]));

    // Inspector card: cover (as large as the height allows), cover tools, title, artist, then labelled fields.
    g_cardRect = { px, y1, W - pad, H - statusH - S(10) };
    int iw = panelW - 2 * ip, cx = px + ip;
    int C = std::max(S(48), std::min(iw, (int)(g_cardRect.bottom - g_cardRect.top) - cardH));
    int oldC = g_coverRect.right - g_coverRect.left;
    int y = y1 + ip;
    g_coverRect = { cx + (iw - C) / 2, y, cx + (iw - C) / 2 + C, y + C };
    y += C + S(8);
    static const int cov[] = { IDC_COVER_LOAD, IDC_COVER_PASTE, IDC_COVER_SQUARE, IDC_COVER_REMOVE };
    for (int i = 0; i < 4; i++) mv(btn(cov[i]), cx + iw - (4 - i) * (ib + S(2)) + S(2), y, ib, ib);
    g_coverInfoRect = { cx, y, cx + iw - 4 * (ib + S(2)) - S(4), y + ib };
    y += ib + S(14);
    auto field = [&](int f, int fx, int fy, int w, int h, int eh) {
        g_frame[f] = { fx, fy, fx + w, fy + h };
        mv(g_edit[f], fx, fy + (h - eh) / 2 - S(1), w, eh);
    };
    field(F_TITLE, cx, y, iw, S(38), S(30));
    y += S(38);
    field(F_ARTIST, cx, y, iw, S(30), S(23));
    y += S(30) + S(14);
    auto labeled = [&](int f, int fx, int w) {
        mv(g_label[f], fx, y, w, lblH);
        field(f, fx, y + lblH, w, fldH, fh);
    };
    labeled(F_ALBUM, cx, iw);
    y += lblH + fldH + gap;
    labeled(F_ALBUMARTIST, cx, iw);
    y += lblH + fldH + gap;
    int tw = (iw - 2 * S(14)) / 3;
    labeled(F_YEAR, cx, tw);
    labeled(F_TRACK, cx + tw + S(14), tw);
    labeled(F_DISC, cx + 2 * (tw + S(14)), iw - 2 * (tw + S(14)));
    y += lblH + fldH + gap;
    labeled(F_COMMENT, cx, iw);
    if (oldC && oldC != C) SetTimer(g_wnd, 1, 150, nullptr);  // re-render the cover once resizing settles
    InvalidateRect(g_wnd, nullptr, TRUE);
}

static void DrawGlyph(HDC dc, wchar_t g, RECT r, COLORREF col, HFONT f, UINT fmt) {
    wchar_t s[2] = { g, 0 };
    HGDIOBJ of = SelectObject(dc, f);
    SetTextColor(dc, col);
    DrawTextW(dc, s, 1, &r, fmt | DT_SINGLELINE | DT_NOCLIP);
    SelectObject(dc, of);
}

static void Paint(HDC dc, const RECT& clip) {
    FillRect(dc, &clip, g_brBg);
    HWND focus = GetFocus();
    SetBkMode(dc, TRANSPARENT);
    // Link pill
    int ph = S(38);  // Layout's barH: the corners and the icon stay put when the box grows
    FillRound(dc, g_urlFrame, C_FIELD, focus == g_url ? C_ACCENT : C_FIELD, ph);
    RECT lg = { g_urlFrame.left + S(16), g_urlFrame.top, g_urlFrame.left + S(40), g_urlFrame.top + ph };
    DrawGlyph(dc, 0xE71B, lg, focus == g_url ? C_ACCENT : C_DIM, g_fontIcon, DT_LEFT | DT_VCENTER);
    // Header: the folder as the page title, its parent as the subtitle.
    std::wstring name = g_folder.empty() ? L"Pretz" : FileName(g_folder);
    if (name.empty()) name = g_folder;
    std::wstring sub = g_folder.empty() ? L"Open a folder, drop music here, or paste a YouTube link above" : DirOf(g_folder);
    RECT hr = { g_headRect.left, g_headRect.top, g_headRect.right, g_headRect.top + S(34) };
    HGDIOBJ of = SelectObject(dc, g_fontHead);
    SetTextColor(dc, C_TEXT);
    DrawTextW(dc, name.c_str(), -1, &hr, DT_LEFT | DT_BOTTOM | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    RECT sr2 = { g_headRect.left, hr.bottom + S(2), g_headRect.right, g_headRect.bottom };
    SelectObject(dc, g_fontSmall);
    SetTextColor(dc, C_DIM);
    DrawTextW(dc, sub.c_str(), -1, &sr2, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX);
    // Inspector card
    FillRound(dc, g_cardRect, C_CARD, C_CARD, S(18));
    RECT c = g_coverRect;
    HRGN rg = CreateRoundRectRgn(c.left, c.top, c.right + 1, c.bottom + 1, S(14), S(14));
    SelectClipRgn(dc, rg);
    FillRect(dc, &c, g_brField);
    bool none = SelTracks().empty();
    if (g_coverBmp) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, g_coverBmp);
        int bx = c.left + (c.right - c.left - g_coverW) / 2, by = c.top + (c.bottom - c.top - g_coverH) / 2;
        BitBlt(dc, bx, by, g_coverW, g_coverH, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
    } else {
        int mid = (c.top + c.bottom) / 2;
        bool text = c.bottom - c.top >= S(110);  // a small window has room for the icon only
        RECT gr = { c.left, mid - (text ? S(52) : S(28)), c.right, mid + (text ? S(4) : S(28)) };
        DrawGlyph(dc, 0xE8D6, gr, C_OFF, g_fontIconBig, DT_CENTER | DT_VCENTER);
        RECT tr = { c.left + S(8), mid + S(10), c.right - S(8), mid + S(50) };
        SelectObject(dc, g_fontSmall);
        SetTextColor(dc, C_DIM);
        if (text) DrawTextW(dc, none ? L"Select tracks to edit" : L"Drop, paste or click\nto add a cover", -1, &tr, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    }
    SelectClipRgn(dc, nullptr);
    DeleteObject(rg);
    SelectObject(dc, g_fontSmall);
    SetTextColor(dc, C_DIM);
    RECT ci = g_coverInfoRect;
    DrawTextW(dc, g_coverInfo.c_str(), -1, &ci, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    // Fields are bare text on the card with a hairline under them (amber while typing).
    for (int f = 0; f < F_COUNT; f++) {
        bool foc = focus == g_edit[f];
        RECT u = { g_frame[f].left, g_frame[f].bottom - (foc ? S(2) : 1), g_frame[f].right, g_frame[f].bottom };
        HBRUSH b = CreateSolidBrush(foc ? C_ACCENT : f <= F_ARTIST ? C_CARD : C_RULE);
        FillRect(dc, &u, b);
        DeleteObject(b);
    }
    // Status line
    RECT s = g_statusRect;
    FillRect(dc, &s, g_brBg);
    int dirty = DirtyCount(), sel = (int)SelRows().size();
    std::wstring counts = Count(g_tracks.size(), L"track");
    if (sel) counts += L"  \x00B7  " + std::to_wstring(sel) + L" selected";
    if (dirty) counts += L"  \x00B7  " + std::to_wstring(dirty) + L" unsaved";
    RECT sr = s;
    sr.left += S(18);
    sr.right -= S(18);
    RECT cr = sr;
    SetTextColor(dc, dirty ? C_ACCENT : C_DIM);
    DrawTextW(dc, counts.c_str(), -1, &cr, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    SIZE cs;
    GetTextExtentPoint32W(dc, counts.c_str(), (int)counts.size(), &cs);
    sr.right -= cs.cx + S(24);
    SetTextColor(dc, C_SUB);
    DrawTextW(dc, g_status.c_str(), -1, &sr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, of);
}

// ---------------------------------------------------------------------------
// List view

static std::wstring CellText(const Track& t, int col) {
    int f = kColField[col];
    if (f == -1) return IsDirty(t) ? L"\x25CF" : t.bad ? L"!" : L"";
    if (f == -2) return FileName(t.path);
    return t.cur.v[f];
}

static void SortBy(int col) {
    if (col == 0) return;
    std::vector<int> sel = SelTracks();
    g_sortDesc = g_sortCol == col ? !g_sortDesc : false;
    g_sortCol = col;
    std::stable_sort(g_rows.begin(), g_rows.end(), [col](int a, int b) {
        const Track &x = g_tracks[a], &y = g_tracks[b];
        int r;
        if (kColField[col] == F_TRACK) {
            int dx = LeadingInt(x.cur.v[F_DISC]), dy = LeadingInt(y.cur.v[F_DISC]);
            r = dx != dy ? dx - dy : LeadingInt(x.cur.v[F_TRACK]) - LeadingInt(y.cur.v[F_TRACK]);
        } else {
            r = StrCmpLogicalW(CellText(x, col).c_str(), CellText(y, col).c_str());
        }
        return g_sortDesc ? r > 0 : r < 0;
    });
    SelectTracks(sel);
    RefreshAll();
}

// Rows are drawn whole: a rounded fill for selection/hover, the title bright, other columns quieter,
// and each edited-but-unsaved cell in amber so you can see exactly what will change.
static void DrawRow(HDC dc, int row, bool hot) {
    if (row < 0 || row >= (int)g_rows.size()) return;
    const Track& t = g_tracks[g_rows[row]];
    RECT rr, cl;
    ListView_GetItemRect(g_list, row, &rr, LVIR_BOUNDS);
    GetClientRect(g_list, &cl);
    RECT full = { cl.left, rr.top, cl.right, rr.bottom };
    FillRect(dc, &full, g_brBg);
    bool sel = ListView_GetItemState(g_list, row, LVIS_SELECTED) & LVIS_SELECTED;
    hot = hot || ListView_GetHotItem(g_list) == row;
    if (sel || hot) {
        RECT p = { full.left + S(2), full.top + S(1), full.right - S(2), full.bottom - S(1) };
        FillRound(dc, p, sel ? C_SEL : C_HOVER, sel ? C_SEL : C_HOVER, S(10));
    }
    HWND hdr = ListView_GetHeader(g_list);
    int n = Header_GetItemCount(hdr);
    bool dirty = IsDirty(t);
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ of = SelectObject(dc, g_font);
    for (int i = 0; i < n; i++) {
        RECT hr;
        Header_GetItemRect(hdr, i, &hr);
        RECT c = { rr.left + hr.left, rr.top, rr.left + hr.right, rr.bottom };
        int f = kColField[i];
        if (f == -1) {
            if (dirty) {
                int cx = (c.left + c.right) / 2 + S(2), cy = (c.top + c.bottom) / 2, rad = S(3);
                RECT dot = { cx - rad, cy - rad, cx + rad + 1, cy + rad + 1 };
                FillRound(dc, dot, C_ACCENT, C_ACCENT, rad * 2 + 1);
            } else if (t.bad) {
                SetTextColor(dc, C_ERR);
                DrawTextW(dc, L"!", 1, &c, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            continue;
        }
        COLORREF col = f == F_TITLE ? C_TEXT : f == -2 || f == F_TRACK ? C_DIM : C_SUB;
        bool edited = f >= 0 && t.cur.v[f] != t.orig.v[f];  // unsaved edit: bright and bold
        if (edited) col = C_ACCENT;
        if (t.bad) col = C_ERR;
        SetTextColor(dc, col);
        SelectObject(dc, edited ? g_fontBold : g_font);
        std::wstring s = CellText(t, i);
        c.left += S(8);
        c.right -= S(8);
        DrawTextW(dc, s.c_str(), (int)s.size(), &c,
                  DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX | (i == 1 ? DT_RIGHT : DT_LEFT));
    }
    SelectObject(dc, of);
}

static void DrawEmptyList(HDC dc) {
    RECT cl, hr;
    GetClientRect(g_list, &cl);
    GetWindowRect(ListView_GetHeader(g_list), &hr);
    cl.top += hr.bottom - hr.top;
    int mid = (cl.top + cl.bottom) / 2 - S(20);
    SetBkMode(dc, TRANSPARENT);
    RECT g = { cl.left, mid - S(60), cl.right, mid };
    DrawGlyph(dc, 0xE8D6, g, C_OFF, g_fontIconBig, DT_CENTER | DT_BOTTOM);
    HGDIOBJ of = SelectObject(dc, g_fontArtist);
    SetTextColor(dc, C_SUB);
    RECT t1 = { cl.left, mid + S(14), cl.right, mid + S(40) };
    DrawTextW(dc, L"Drop music files or a folder here", -1, &t1, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, g_fontSmall);
    SetTextColor(dc, C_DIM);
    RECT t2 = { cl.left, t1.bottom + S(4), cl.right, t1.bottom + S(26) };
    DrawTextW(dc, L"or open a folder (Ctrl+O), or paste a YouTube link above", -1, &t2, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, of);
}

// Every bulk action, by right-clicking the list.
static void ShowListMenu() {
    if (SelRows().empty()) return;
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDC_FIX, L"yt-dlp fix\tCtrl+K");
    AppendMenuW(m, MF_STRING, IDC_NUMBER, L"Auto-number\tCtrl+N");
    AppendMenuW(m, MF_STRING, IDC_PARSE, L"Name \x2192 tags\x2026\tCtrl+P");
    AppendMenuW(m, MF_STRING, IDC_RENAME, L"Rename files\x2026\tCtrl+R");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDC_COVER_LOAD, L"Set cover\x2026");
    AppendMenuW(m, MF_STRING, IDC_COVER_PASTE, L"Paste cover\tCtrl+V");
    AppendMenuW(m, MF_STRING, IDC_COVER_SQUARE, L"Crop cover to square");
    AppendMenuW(m, MF_STRING, IDC_COVER_REMOVE, L"Remove cover");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, IDC_REVERT, L"Revert changes");
    AppendMenuW(m, MF_STRING, IDC_REMOVE, L"Remove from list\tDel");
    POINT p;
    GetCursorPos(&p);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_wnd, nullptr);
    DestroyMenu(m);
    if (cmd) SendMessageW(g_wnd, WM_COMMAND, cmd, 0);
}

static LRESULT OnListNotify(NMHDR* h) {
    switch (h->code) {
    case LVN_GETDISPINFOW: {
        auto* d = (NMLVDISPINFOW*)h;
        if ((d->item.mask & LVIF_TEXT) && d->item.iItem < (int)g_rows.size()) {
            static std::wstring buf;
            buf = CellText(g_tracks[g_rows[d->item.iItem]], d->item.iSubItem);
            d->item.pszText = (LPWSTR)buf.c_str();
        }
        return 0;
    }
    case LVN_ITEMCHANGED:
    case LVN_ODSTATECHANGED:
        if (!g_selPosted) { g_selPosted = true; PostMessageW(g_wnd, WM_APP_SEL, 0, 0); }
        return 0;
    case LVN_COLUMNCLICK: SortBy(((NMLISTVIEW*)h)->iSubItem); return 0;
    case NM_CUSTOMDRAW: {
        auto* cd = (NMLVCUSTOMDRAW*)h;
        if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
        if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
            DrawRow(cd->nmcd.hdc, (int)cd->nmcd.dwItemSpec, (cd->nmcd.uItemState & CDIS_HOT) != 0);
            return CDRF_SKIPDEFAULT;
        }
        if (cd->nmcd.dwDrawStage == CDDS_POSTPAINT) {
            // The dark theme draws column lines in the empty space under the rows: paint over them.
            RECT cl, hr;
            GetClientRect(g_list, &cl);
            GetWindowRect(ListView_GetHeader(g_list), &hr);
            int top = cl.top + (hr.bottom - hr.top);
            // the last row showing at all: CountPerPage leaves out a partly visible one, and blanking that one
            // gets scrolled up into the list as black bands (only a repaint, like hovering, brings the rows back)
            int last = ListView_GetTopIndex(g_list) + ListView_GetCountPerPage(g_list);
            last = std::min(last, (int)g_rows.size() - 1);
            if (last >= 0) {
                RECT ir;
                ListView_GetItemRect(g_list, last, &ir, LVIR_BOUNDS);
                top = std::max(top, (int)ir.bottom);
            }
            RECT below = { cl.left, top, cl.right, cl.bottom };
            if (below.top < below.bottom) FillRect(cd->nmcd.hdc, &below, g_brBg);
            if (g_rows.empty()) DrawEmptyList(cd->nmcd.hdc);
        }
        return CDRF_DODEFAULT;
    }
    case NM_RCLICK: ShowListMenu(); return 0;
    case LVN_KEYDOWN: {
        auto* k = (NMLVKEYDOWN*)h;
        if (k->wVKey == VK_DELETE) DoRemove();
        return 0;
    }
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Window

static void AddTip(HWND ctl, const wchar_t* text) {
    TOOLINFOW ti = { sizeof(ti) };
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = g_wnd;
    ti.uId = (UINT_PTR)ctl;
    ti.lpszText = (LPWSTR)text;
    SendMessageW(g_tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
}

static void DarkenControl(HWND h, const wchar_t* theme) {
    typedef BOOL(WINAPI * AllowDark)(HWND, BOOL);
    static AllowDark allow = (AllowDark)GetProcAddress(GetModuleHandleW(L"uxtheme.dll"), MAKEINTRESOURCEA(133));
    if (allow) allow(h, TRUE);
    SetWindowTheme(h, theme, nullptr);
}

// The header is painted entirely by us: the dark theme's header is grey, not black.
static LRESULT CALLBACK HeaderSubclass(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_ERASEBKGND) return 1;
    if (m == HDM_LAYOUT) {  // a roomier header than the font alone would give
        LRESULT r = DefSubclassProc(h, m, w, l);
        auto* hl = (HDLAYOUT*)l;
        int extra = S(34) - hl->pwpos->cy;
        hl->pwpos->cy += extra;
        hl->prc->top += extra;
        return r;
    }
    if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT cr;
        GetClientRect(h, &cr);
        FillRect(dc, &cr, g_brBg);
        HBRUSH line = CreateSolidBrush(C_LINE);
        RECT bottom = { cr.left, cr.bottom - 1, cr.right, cr.bottom };
        FillRect(dc, &bottom, line);
        DeleteObject(line);
        SetBkMode(dc, TRANSPARENT);
        HGDIOBJ of = SelectObject(dc, g_fontLabel);
        int n = Header_GetItemCount(h);
        for (int i = 0; i < n; i++) {
            RECT r;
            Header_GetItemRect(h, i, &r);
            wchar_t text[64] = {};
            HDITEMW it = {};
            it.mask = HDI_TEXT | HDI_FORMAT;
            it.pszText = text;
            it.cchTextMax = 64;
            Header_GetItem(h, i, &it);
            CharUpperW(text);
            bool right = (it.fmt & HDF_JUSTIFYMASK) == HDF_RIGHT, sorted = i == g_sortCol;
            RECT t = r;
            t.left += S(8);
            t.right -= S(8);
            SetTextColor(dc, sorted ? C_TEXT : C_DIM);
            DrawTextW(dc, text, -1, &t, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX | (right ? DT_RIGHT : DT_LEFT));
            if (sorted && !right) {
                SIZE ts;
                GetTextExtentPoint32W(dc, text, (int)wcslen(text), &ts);
                RECT a = { t.left + ts.cx + S(6), t.top, t.right, t.bottom };
                if (a.left < a.right) {
                    LOGFONTW lf;
                    GetObjectW(g_fontIcon, sizeof(lf), &lf);
                    lf.lfHeight = -S(10);
                    HFONT small = CreateFontIndirectW(&lf);
                    DrawGlyph(dc, g_sortDesc ? 0xE70D : 0xE70E, a, C_ACCENT, small, DT_LEFT | DT_VCENTER);
                    DeleteObject(small);
                }
            }
        }
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    return DefSubclassProc(h, m, w, l);
}

static void CreateControls(HWND hwnd) {
    struct B { int id; const wchar_t* text; const wchar_t* tip; };
    const B buttons[] = {
        { IDC_OPEN, L"Open", L"Open a folder of music (Ctrl+O). You can also drop files or folders onto the window." },
        { IDC_URL, nullptr, nullptr },
        { IDC_FMT, kFormats[g_fmtIdx], L"Audio format yt-dlp saves (click to change). mp3 converts; m4a/opus keep YouTube's audio as is." },
        { IDC_DOWNLOAD, L"Download", L"Download the links with yt-dlp into the open folder (Shift+Enter). A YouTube Music artist link gets all of their own songs." },
        { IDC_SAVE, L"Save", L"Write all changes to the files (Ctrl+S)" },
        { IDC_COVER_LOAD, L"Load image\x2026", L"Set a cover image on the selected files (or drop an image onto the window)" },
        { IDC_COVER_PASTE, L"Paste", L"Use the image on the clipboard as the cover (Ctrl+V in the list)" },
        { IDC_COVER_SQUARE, L"Square crop", L"Crop 16:9 YouTube thumbnails to a centred square" },
        { IDC_COVER_REMOVE, L"Remove", L"Remove the cover from the selected files" },
        { IDC_FIX, L"yt-dlp fix", L"Fill tags from yt-dlp metadata and tidy YouTube titles: split \"Artist - Title\", drop (Official Video) etc. (Ctrl+K)" },
        { IDC_NUMBER, L"Auto-number", L"Number the selected tracks 1, 2, 3\x2026 in list order (Ctrl+N; Alt+Up/Down reorders)" },
        { IDC_PARSE, L"Name \x2192 tags", L"Read tags from the file names with a pattern (Ctrl+P)" },
        { IDC_RENAME, L"Rename files", L"Rename the files from their tags with a pattern (Ctrl+R)" },
        { IDC_REVERT, L"Revert", L"Throw away unsaved changes on the selected files" },
        { IDC_SETTINGS, L"Settings", L"Settings: album art size, what happens after a download, extra yt-dlp arguments" },
    };
    g_tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, hwnd, nullptr, g_inst, nullptr);
    SendMessageW(g_tip, TTM_SETMAXTIPWIDTH, 0, S(360));
    DarkenControl(g_tip, L"DarkMode_Explorer");
    g_btn[IDC_OPEN - IDC_OPEN] = MakeButton(hwnd, buttons[0].text, IDC_OPEN);
    g_url = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_AUTOVSCROLL | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd,
                            (HMENU)IDC_URL, g_inst, nullptr);
    SetWindowSubclass(g_url, UrlSubclass, 1, 0);
    SendMessageW(g_url, EM_SETLIMITTEXT, 0, 0);  // the default is 30,000 characters
    g_btn[IDC_FMT - IDC_OPEN] = MakeButton(hwnd, buttons[2].text, IDC_FMT, BTN_FILLED, ON_FIELD);
    g_btn[IDC_DOWNLOAD - IDC_OPEN] = MakeButton(hwnd, buttons[3].text, IDC_DOWNLOAD, BTN_LINK, ON_FIELD);
    g_btn[IDC_PAUSE - IDC_OPEN] = MakeButton(hwnd, L"Pause", IDC_PAUSE, BTN_LINK, ON_FIELD);
    ShowWindow(g_btn[IDC_PAUSE - IDC_OPEN], SW_HIDE);  // only while yt-dlp runs
    AddTip(g_btn[IDC_PAUSE - IDC_OPEN], L"Pause the download once the song it's on is done (click again to resume)");
    g_btn[IDC_SAVE - IDC_OPEN] = MakeButton(hwnd, buttons[4].text, IDC_SAVE, BTN_FILLED);
    g_list = CreateWindowExW(0, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_OWNERDATA | LVS_SHOWSELALWAYS,
                             0, 0, 10, 10, hwnd, (HMENU)IDC_LIST, g_inst, nullptr);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
    DarkenControl(g_list, L"DarkMode_Explorer");
    DarkenControl(ListView_GetHeader(g_list), L"DarkMode_ItemsView");
    SetWindowSubclass(ListView_GetHeader(g_list), HeaderSubclass, 1, 0);
    ListView_SetBkColor(g_list, C_LIST);
    ListView_SetTextBkColor(g_list, C_LIST);
    ListView_SetTextColor(g_list, C_TEXT);
    for (int i = 0; i < kColCount; i++) {
        LVCOLUMNW c = {};
        c.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        c.pszText = (LPWSTR)kCols[i];
        c.cx = S(kColW[i]);
        c.fmt = i <= 1 ? LVCFMT_RIGHT : LVCFMT_LEFT;
        ListView_InsertColumn(g_list, i, &c);
    }
    for (int f = 0; f < F_COUNT; f++) {
        if (f > F_ARTIST) {  // title and artist are big, unlabelled text; the rest get small caps labels
            wchar_t up[32];
            wcscpy(up, kFieldNames[f]);
            CharUpperW(up);
            g_label[f] = CreateWindowExW(0, L"STATIC", up, WS_CHILD | WS_VISIBLE, 0, 0, 10, 10, hwnd, nullptr, g_inst, nullptr);
        }
        g_edit[f] = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | WS_DISABLED, 0, 0, 10, 10,
                                    hwnd, (HMENU)(INT_PTR)(IDC_EDIT0 + f), g_inst, nullptr);
    }
    for (int i = 5; i < (int)(sizeof(buttons) / sizeof(buttons[0])); i++) {
        bool cover = buttons[i].id <= IDC_COVER_REMOVE && buttons[i].id >= IDC_COVER_LOAD;
        g_btn[buttons[i].id - IDC_OPEN] = MakeButton(hwnd, buttons[i].text, buttons[i].id, BTN_GHOST, cover ? ON_CARD : ON_BASE);
    }
    for (auto& b : buttons) if (b.tip) AddTip(b.id == IDC_URL ? g_url : g_btn[b.id - IDC_OPEN], b.tip);
    ApplyFonts();
    Layout();
}

static bool IsFieldEdit(HWND h) {
    for (auto e : g_edit) if (e == h) return true;
    return false;
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE:
        g_wnd = h;
        g_dpi = GetDpiForWindow(h);
        CreateFonts();
        CreateControls(h);
        DragAcceptFiles(h, TRUE);
        return 0;
    case WM_SIZE: if (g_list) Layout(); return 0;
    case WM_GETMINMAXINFO: ((MINMAXINFO*)l)->ptMinTrackSize = { S(900), S(700) }; return 0;
    case WM_DPICHANGED: {
        g_dpi = HIWORD(w);
        CreateFonts();
        ApplyFonts();
        RECT* r = (RECT*)l;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        UpdateCoverView();
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT cr;
        GetClientRect(h, &cr);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, cr.right, cr.bottom);
        HGDIOBJ ob = SelectObject(mem, bmp);
        Paint(mem, cr);
        BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top, mem,
               ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
        SelectObject(mem, ob);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC:  // field labels, and disabled field edits (they ask for static colours)
        SetTextColor((HDC)w, IsFieldEdit((HWND)l) ? C_OFF : C_DIM);
        SetBkColor((HDC)w, C_CARD);
        return (LRESULT)g_brCard;
    case WM_CTLCOLOREDIT:
        if ((HWND)l == g_url) {
            SetTextColor((HDC)w, C_TEXT);
            SetBkColor((HDC)w, C_FIELD);
            return (LRESULT)g_brField;
        }
        SetTextColor((HDC)w, (HWND)l == g_edit[F_ARTIST] ? C_SUB : C_TEXT);
        SetBkColor((HDC)w, C_CARD);
        return (LRESULT)g_brCard;
    case WM_TIMER:
        if (w == 1) { KillTimer(h, 1); UpdateCoverView(); }
        return 0;
    case WM_DRAWITEM: DrawButtonItem((const DRAWITEMSTRUCT*)l); return TRUE;
    case WM_LBUTTONDOWN: {
        POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
        if (PtInRect(&g_coverRect, p)) CoverLoad();
        return 0;
    }
    case WM_SETCURSOR: {
        POINT p;
        GetCursorPos(&p);
        ScreenToClient(h, &p);
        if ((HWND)w == h && PtInRect(&g_coverRect, p)) { SetCursor(LoadCursor(nullptr, IDC_HAND)); return TRUE; }
        break;
    }
    case WM_NOTIFY: {
        NMHDR* n = (NMHDR*)l;
        if (n->hwndFrom == g_list) return OnListNotify(n);
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(w), code = HIWORD(w);
        if (id >= IDC_EDIT0 && id < IDC_EDIT0 + F_COUNT) {
            if (code == EN_CHANGE) OnFieldEdited(id - IDC_EDIT0);
            else if (code == EN_SETFOCUS || code == EN_KILLFOCUS) InvalidateRect(h, &g_frame[id - IDC_EDIT0], TRUE);
            return 0;
        }
        if (id == IDC_URL) {
            if (code == EN_SETFOCUS || code == EN_KILLFOCUS) InvalidateRect(h, &g_urlFrame, FALSE);
            if (code == EN_CHANGE) OnUrlChanged();
            return 0;
        }
        switch (id) {
        case IDC_OPEN: OpenFolder(); break;
        case IDC_FMT:
            g_fmtIdx = (g_fmtIdx + 1) % 4;
            SetButtonText(IDC_FMT, kFormats[g_fmtIdx]);
            SaveSettings();
            break;
        case IDC_DOWNLOAD: StartDownload(); break;
        case IDC_PAUSE: TogglePause(); break;
        case IDC_SAVE: SaveAll(); break;
        case IDC_COVER_LOAD: CoverLoad(); break;
        case IDC_COVER_PASTE: CoverPaste(); break;
        case IDC_COVER_SQUARE: CoverSquare(); break;
        case IDC_COVER_REMOVE: CoverRemove(); break;
        case IDC_FIX: DoFix(); break;
        case IDC_NUMBER: DoNumber(); break;
        case IDC_PARSE: DoParse(); break;
        case IDC_RENAME: DoRename(); break;
        case IDC_REVERT: DoRevert(); break;
        case IDC_SETTINGS: ShowSettings(); break;
        case IDC_REMOVE: DoRemove(); break;
        case IDM_SELALL: ListView_SetItemState(g_list, -1, LVIS_SELECTED, LVIS_SELECTED); break;
        case IDM_RELOAD: if (!g_folder.empty() && ConfirmDiscard(L"reloading")) LoadFolder(g_folder); break;
        case IDM_UP: MoveSelection(-1); break;
        case IDM_DOWN: MoveSelection(1); break;
        }
        return 0;
    }
    case WM_APP_SEL:
        g_selPosted = false;
        FillFields();
        InvalidateRect(h, &g_statusRect, FALSE);
        return 0;
    case WM_APP_DLLINE: OnDlLine(w != 0); return 0;
    case WM_APP_DLDONE: OnDlDone((DWORD)w); return 0;
    case WM_APP_ARTIST: OnArtistMsg(w, l); return 0;
    case WM_APP_DLINFO: OnDlInfo((std::wstring*)l); return 0;
    case WM_APP_ART: OnArtMsg(w, l); return 0;
    case WM_APP_UPDATE: OnUpdateChecked((std::wstring*)l); return 0;
    case WM_APP_TOOLS: {
        std::wstring* s = (std::wstring*)l;
        if (w == 0) {
            SetStatus(*s);
        } else {
            g_toolsBusy = false;
            SetButtonText(IDC_DOWNLOAD, L"Download");
            if (s->empty() || w == 2) {  // w 2: the folder-build switch; if it failed, the old yt-dlp.exe still works
                SetStatus(L"yt-dlp is ready.");
                StartDownload();
            } else {
                SetStatus(*s);
                MessageBoxW(h, (*s + L"\n\nCheck your connection, or install them yourself:\n  winget install yt-dlp.yt-dlp").c_str(), L"Pretz", MB_ICONWARNING);
            }
        }
        delete s;
        return 0;
    }
    case WM_DROPFILES: {
        HDROP d = (HDROP)w;
        UINT n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0);
        std::vector<std::wstring> audio;
        std::wstring image;
        int skipped = 0;
        for (UINT i = 0; i < n; i++) {
            wchar_t p[MAX_PATH];
            DragQueryFileW(d, i, p, MAX_PATH);
            DWORD a = GetFileAttributesW(p);
            if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) CollectAudio(p, audio, skipped);
            else if (FormatOf(p) != FMT_NONE) audio.push_back(p);
            else if (IsImagePath(p) && image.empty()) image = p;
        }
        DragFinish(d);
        if (!audio.empty()) {
            std::vector<int> added = AddFiles(audio);
            if (g_folder.empty()) g_folder = DirOf(audio[0]);
            SelectTracks(added);
            RefreshAll();
            SetStatus(L"Added " + Count(added.size(), L"file") + L".");
        } else if (!image.empty()) {
            CoverFromFile(image);
        } else if (skipped) {
            SetStatus(L".webm files can't hold tags. Download with an audio format (mp3/m4a/opus) instead.");
        }
        return 0;
    }
    case WM_CLOSE:
        if (g_dlProc && MessageBoxW(h, L"Stop the download and close?\n\nThe songs already downloaded are kept.", L"Pretz",
                                    MB_OKCANCEL | MB_ICONQUESTION) != IDOK) { g_relaunch = false; return 0; }
        // Finish the songs already there now (tags, names); without the rest of the lookup.
        g_closing = true;
        if (g_dlProc) {
            DWORD code;
            g_dlStopped = g_artStop = true;
            RunHidden(L"taskkill /F /T /PID " + std::to_wstring(GetProcessId(g_dlProc)), code);
            OnDlDone(1);
        }
        if (g_dlFinishing) { g_artStop = true; FinishDownload(); }
        g_closing = false;
        if (!ConfirmDiscard(L"closing")) { g_relaunch = false; return 0; }
        DestroyWindow(h);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// Keyboard shortcuts; returns true when handled.
static bool HandleKey(MSG& msg) {
    bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    HWND f = GetFocus();
    bool inEdit = f == g_url || IsFieldEdit(f);
    if (msg.message == WM_SYSKEYDOWN && (msg.wParam == VK_UP || msg.wParam == VK_DOWN) && !inEdit) {
        SendMessageW(g_wnd, WM_COMMAND, msg.wParam == VK_UP ? IDM_UP : IDM_DOWN, 0);
        return true;
    }
    if (msg.message != WM_KEYDOWN) return false;
    if (IsDeleteWord(msg) && (msg.hwnd == g_url || IsFieldEdit(msg.hwnd))) { DeleteWord(msg.hwnd); return true; }
    if (msg.wParam == VK_RETURN && shift && !IsFieldEdit(f)) {
        if (g_dlProc || g_dlFinishing || g_expanding) SetStatus(L"Still downloading. Start the links in the box when it's done.");  // only the button stops it
        else StartDownload();
        return true;
    }
    if (msg.wParam == VK_RETURN && f == g_url) { NextUrlLine(); return true; }
    if (msg.wParam == VK_DELETE && ctrl && f == g_url) { DeleteUrlRows(); return true; }
    if (msg.wParam == VK_TAB && f == g_url) {  // a multi-line edit would type it
        SetFocus(GetNextDlgTabItem(g_wnd, f, shift));
        return true;
    }
    if (msg.wParam == VK_RETURN && IsFieldEdit(f)) {
        // Enter walks to the next (Shift: previous) file and keeps the same field, for typing track lists.
        std::vector<int> rows = SelRows();
        if (rows.size() == 1) {
            int r = rows[0] + (shift ? -1 : 1);
            if (r >= 0 && r < (int)g_rows.size()) {
                ListView_SetItemState(g_list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
                ListView_SetItemState(g_list, r, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                ListView_EnsureVisible(g_list, r, FALSE);
                g_selPosted = false;
                FillFields();
                SendMessageW(f, EM_SETSEL, 0, -1);
            }
        }
        return true;
    }
    if (msg.wParam == VK_ESCAPE && inEdit) { SetFocus(g_list); return true; }
    if (msg.wParam == VK_F5) { SendMessageW(g_wnd, WM_COMMAND, IDM_RELOAD, 0); return true; }
    if (!ctrl) return false;
    switch (msg.wParam) {
    case 'S': SaveAll(); return true;
    case 'O': OpenFolder(); return true;
    case 'K': DoFix(); return true;
    case 'N': DoNumber(); return true;
    case 'P': DoParse(); return true;
    case 'R': DoRename(); return true;
    case 'L': SetFocus(g_url); SendMessageW(g_url, EM_SETSEL, 0, -1); return true;
    case 'A':
        if (inEdit) { SendMessageW(f, EM_SETSEL, 0, -1); return true; }
        SendMessageW(g_wnd, WM_COMMAND, IDM_SELALL, 0);
        return true;
    case 'V':
        if (inEdit) return false;
        CoverPaste();
        return true;
    }
    return false;
}

#ifdef PRETZ_SELFTEST
#include "selftest.h"
#endif

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    g_inst = inst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_wic));
#ifdef PRETZ_SELFTEST
    return SelfTest();
#endif
    InitializeCriticalSection(&g_dlLock);
    DeleteFileW((SelfPath() + L".old").c_str());  // left by the last update (OnUpdateChecked)
    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES };
    InitCommonControlsEx(&icc);
    typedef int(WINAPI * PrefMode)(int);
    if (auto pm = (PrefMode)GetProcAddress(LoadLibraryW(L"uxtheme.dll"), MAKEINTRESOURCEA(135))) pm(1);  // allow dark scroll bars
    LoadSettings();
    g_brBg = CreateSolidBrush(C_BG);
    g_brField = CreateSolidBrush(C_FIELD);
    g_brCard = CreateSolidBrush(C_CARD);


    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hbrBackground = g_brBg;
    wc.lpszClassName = L"Pretz";
    RegisterClassExW(&wc);
    wc.lpfnWndProc = PromptProc;
    wc.lpszClassName = L"PretzPrompt";
    RegisterClassExW(&wc);

    g_dpi = GetDpiForSystem();
    HWND h = CreateWindowExW(WS_EX_CONTROLPARENT, L"Pretz", L"Pretz", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT,
                             CW_USEDEFAULT, S(1320), S(800), nullptr, nullptr, inst, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(h, 20, &dark, sizeof(dark));
    COLORREF cap = C_BG;
    DwmSetWindowAttribute(h, 35, &cap, sizeof(cap));
    ShowWindow(h, show);
    UpdateWindow(h);

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc > 1) {
        DWORD a = GetFileAttributesW(argv[1]);
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) LoadFolder(argv[1]);
    } else if (!g_folder.empty() && GetFileAttributesW(g_folder.c_str()) != INVALID_FILE_ATTRIBUTES) {
        LoadFolder(g_folder);
    }
    LocalFree(argv);
    SetFocus(g_list);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        if ((msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN) && HandleKey(msg)) continue;
        if (IsDialogMessageW(g_wnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (g_relaunch) {  // Check for updates put a new exe in place
        std::wstring cmd = L"\"" + SelfPath() + L"\"";
        STARTUPINFOW si = { sizeof(si) };
        PROCESS_INFORMATION pi;
        if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
    }
    return (int)msg.wParam;
}
