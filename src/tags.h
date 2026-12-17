// Pretzel tag engine: reads and writes ID3v2.3/2.4 (MP3), FLAC, Ogg Opus/Vorbis and MP4 (M4A) tags.
// Only the fields named in a write's mask are touched; every other frame/comment/atom is kept byte for byte.
// Writes happen in place when the new tag fits the old space (padding), otherwise through a temp file
// that ReplaceFileW swaps in (keeps the original's creation time and attributes).
#pragma once
#include <windows.h>
#include <shlobj.h>
#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>
#include <memory>

typedef std::vector<uint8_t> Bytes;

enum Field { F_TITLE, F_ARTIST, F_ALBUM, F_ALBUMARTIST, F_YEAR, F_TRACK, F_DISC, F_COMMENT, F_COUNT };
static const wchar_t* const kFieldNames[F_COUNT] = { L"Title", L"Artist", L"Album", L"Album artist", L"Year",
                                                     L"Track", L"Disc", L"Comment" };
static const wchar_t* const kFieldKeys[F_COUNT] = { L"title", L"artist", L"album", L"albumartist", L"year",
                                                    L"track", L"disc", L"comment" };

struct Tags {
    std::wstring v[F_COUNT];
};

enum Fmt { FMT_NONE, FMT_MP3, FMT_FLAC, FMT_OGG, FMT_M4A };

struct Cover {
    Bytes data;
    std::string mime = "image/jpeg";
    uint32_t w = 0, h = 0;
};

enum CoverOp { COVER_KEEP, COVER_SET, COVER_REMOVE };

// ---------------------------------------------------------------------------
// Small helpers

static inline uint32_t BE16(const uint8_t* p) { return (uint32_t)p[0] << 8 | p[1]; }
static inline uint32_t BE24(const uint8_t* p) { return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2]; }
static inline uint32_t BE32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static inline uint64_t BE64(const uint8_t* p) { return (uint64_t)BE32(p) << 32 | BE32(p + 4); }
static inline uint32_t LE32(const uint8_t* p) { return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0]; }
static inline uint32_t SyncSafe(const uint8_t* p) {
    return (uint32_t)(p[0] & 127) << 21 | (uint32_t)(p[1] & 127) << 14 | (uint32_t)(p[2] & 127) << 7 | (p[3] & 127);
}
static inline void PutBE16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void PutBE32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static inline void PutBE64(uint8_t* p, uint64_t v) { PutBE32(p, (uint32_t)(v >> 32)); PutBE32(p + 4, (uint32_t)v); }
static inline void PutLE32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static inline void PutSyncSafe(uint8_t* p, uint32_t v) { p[0] = (v >> 21) & 127; p[1] = (v >> 14) & 127; p[2] = (v >> 7) & 127; p[3] = v & 127; }
static inline void AppendBE32(Bytes& b, uint32_t v) { uint8_t t[4]; PutBE32(t, v); b.insert(b.end(), t, t + 4); }
static inline void AppendLE32(Bytes& b, uint32_t v) { uint8_t t[4]; PutLE32(t, v); b.insert(b.end(), t, t + 4); }
static inline void Append(Bytes& b, const void* p, size_t n) { b.insert(b.end(), (const uint8_t*)p, (const uint8_t*)p + n); }
static inline void Append(Bytes& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }
static inline void Append(Bytes& b, const Bytes& s) { b.insert(b.end(), s.begin(), s.end()); }

static std::wstring FromUtf8(const char* s, size_t n) {
    if (!n) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s, (int)n, nullptr, 0);
    std::wstring w(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, (int)n, &w[0], len);
    return w;
}
static std::wstring FromUtf8(const std::string& s) { return FromUtf8(s.data(), s.size()); }
static std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], len, nullptr, nullptr);
    return s;
}
static std::wstring FromLatin1(const uint8_t* p, size_t n) { return std::wstring(p, p + n); }

static std::wstring Trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && iswspace(s[a])) a++;
    while (b > a && iswspace(s[b - 1])) b--;
    return s.substr(a, b - a);
}

// Leading integer of "7", "07", "7/12" (0 if none).
static int LeadingInt(const std::wstring& s, size_t* end = nullptr) {
    size_t i = 0;
    while (i < s.size() && s[i] == L' ') i++;
    int v = 0;
    size_t st = i;
    while (i < s.size() && s[i] >= L'0' && s[i] <= L'9' && i - st < 6) v = v * 10 + (s[i++] - L'0');
    if (end) *end = i;
    return i > st ? v : 0;
}
static void SplitNumTotal(const std::wstring& s, int& n, int& t) {
    size_t e;
    n = LeadingInt(s, &e);
    t = 0;
    size_t slash = s.find(L'/', e);
    if (slash != std::wstring::npos) t = LeadingInt(s.substr(slash + 1));
}

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static std::string Base64Encode(const Bytes& in) {
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        uint32_t v = in[i] << 16 | in[i + 1] << 8 | in[i + 2];
        out += kB64[v >> 18]; out += kB64[(v >> 12) & 63]; out += kB64[(v >> 6) & 63]; out += kB64[v & 63];
    }
    if (i < in.size()) {
        uint32_t v = in[i] << 16 | (i + 1 < in.size() ? in[i + 1] << 8 : 0);
        out += kB64[v >> 18]; out += kB64[(v >> 12) & 63];
        out += i + 1 < in.size() ? kB64[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}
static Bytes Base64Decode(const char* s, size_t n) {
    Bytes out;
    out.reserve(n / 4 * 3);
    uint32_t v = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
              : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (d < 0) continue;
        v = v << 6 | d;
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back((uint8_t)(v >> bits)); }
    }
    return out;
}

static std::string SniffMime(const Bytes& d) {
    if (d.size() > 8 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G') return "image/png";
    return "image/jpeg";
}

// ---------------------------------------------------------------------------
// File access

struct FileH {
    HANDLE h = INVALID_HANDLE_VALUE;
    FileH() = default;
    FileH(const FileH&) = delete;
    ~FileH() { Close(); }
    void Close() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); h = INVALID_HANDLE_VALUE; }
    bool Open(const wchar_t* path, bool write) {
        h = CreateFileW(path, write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ,
                        write ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        return h != INVALID_HANDLE_VALUE;
    }
    bool Create(const wchar_t* path) {
        h = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        return h != INVALID_HANDLE_VALUE;
    }
    int64_t Size() const {
        LARGE_INTEGER s;
        return GetFileSizeEx(h, &s) ? s.QuadPart : -1;
    }
    bool Seek(int64_t off) {
        LARGE_INTEGER l;
        l.QuadPart = off;
        return SetFilePointerEx(h, l, nullptr, FILE_BEGIN) != 0;
    }
    bool ReadAt(int64_t off, void* p, size_t n) {
        if (!Seek(off)) return false;
        uint8_t* d = (uint8_t*)p;
        while (n) {
            DWORD chunk = n > (1u << 30) ? (1u << 30) : (DWORD)n, got = 0;
            if (!ReadFile(h, d, chunk, &got, nullptr) || got != chunk) return false;
            d += got;
            n -= got;
        }
        return true;
    }
    bool Read(int64_t off, size_t n, Bytes& out) {
        out.resize(n);
        return ReadAt(off, out.data(), n);
    }
    bool Write(const void* p, size_t n) {
        const uint8_t* d = (const uint8_t*)p;
        while (n) {
            DWORD chunk = n > (1u << 30) ? (1u << 30) : (DWORD)n, put = 0;
            if (!WriteFile(h, d, chunk, &put, nullptr) || put != chunk) return false;
            d += put;
            n -= put;
        }
        return true;
    }
    bool Write(const Bytes& b) { return Write(b.data(), b.size()); }
    bool WriteAt(int64_t off, const void* p, size_t n) { return Seek(off) && Write(p, n); }
    bool WriteZeros(size_t n) {
        static const uint8_t z[4096] = {};
        while (n) {
            size_t c = n > sizeof(z) ? sizeof(z) : n;
            if (!Write(z, c)) return false;
            n -= c;
        }
        return true;
    }
    // Copies [off, off+n) of src to the current position.
    bool CopyFrom(FileH& src, int64_t off, int64_t n) {
        if (n <= 0) return true;
        if (!src.Seek(off)) return false;
        Bytes buf((size_t)(n < (1 << 20) ? n : (1 << 20)));
        while (n > 0) {
            DWORD want = (DWORD)(n < (int64_t)buf.size() ? n : (int64_t)buf.size()), got = 0;
            if (!ReadFile(src.h, buf.data(), want, &got, nullptr) || got != want) return false;
            if (!Write(buf.data(), got)) return false;
            n -= got;
        }
        return true;
    }
};

static std::wstring LastErrorText(DWORD e = GetLastError()) {
    if (e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION || e == ERROR_USER_MAPPED_FILE)
        return L"the file is open in another program";
    if (e == ERROR_ACCESS_DENIED) return L"access denied (read-only or in use)";
    wchar_t buf[256] = {};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, buf, 255, nullptr);
    std::wstring s = Trim(buf);
    return s.empty() ? L"error " + std::to_wstring(e) : s;
}

// The temp file lives beside the original (same volume), then ReplaceFileW swaps it in.
static std::wstring TempPathFor(const std::wstring& path) { return path + L".pretzel-tmp"; }
static bool CommitTemp(const std::wstring& path, const std::wstring& tmp, std::wstring& err) {
    if (ReplaceFileW(path.c_str(), tmp.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr)) return true;
    err = L"couldn't replace the file: " + LastErrorText();
    DeleteFileW(tmp.c_str());
    return false;
}

// ---------------------------------------------------------------------------
// Vorbis comments (FLAC and Ogg)

struct VComments {
    std::string vendor = "Pretzel";
    std::vector<std::string> items;  // "KEY=value", UTF-8
};

static bool ParseVComments(const uint8_t* p, size_t n, VComments& vc) {
    if (n < 8) return false;
    uint32_t vl = LE32(p);
    if (vl > n - 8) return false;
    vc.vendor.assign((const char*)p + 4, vl);
    size_t i = 4 + vl;
    uint32_t count = LE32(p + i);
    i += 4;
    vc.items.clear();
    for (uint32_t k = 0; k < count && i + 4 <= n; k++) {
        uint32_t l = LE32(p + i);
        i += 4;
        if (l > n - i) return false;
        vc.items.emplace_back((const char*)p + i, l);
        i += l;
    }
    return true;
}
static Bytes BuildVComments(const VComments& vc) {
    Bytes b;
    AppendLE32(b, (uint32_t)vc.vendor.size());
    Append(b, vc.vendor);
    AppendLE32(b, (uint32_t)vc.items.size());
    for (auto& s : vc.items) { AppendLE32(b, (uint32_t)s.size()); Append(b, s); }
    return b;
}
static bool VKeyIs(const std::string& item, const char* key) {
    size_t n = strlen(key);
    return item.size() > n && item[n] == '=' && _strnicmp(item.c_str(), key, n) == 0;
}
static const char* const kVKeys[F_COUNT][3] = {
    { "TITLE" }, { "ARTIST" }, { "ALBUM" }, { "ALBUMARTIST", "ALBUM ARTIST" }, { "DATE", "YEAR" },
    { "TRACKNUMBER" }, { "DISCNUMBER" }, { "COMMENT", "DESCRIPTION" },
};
static void VCommentsToTags(const VComments& vc, Tags& t) {
    for (int f = 0; f < F_COUNT; f++) {
        for (int k = 0; k < 3 && kVKeys[f][k] && t.v[f].empty(); k++) {
            for (auto& it : vc.items) {
                if (!VKeyIs(it, kVKeys[f][k])) continue;
                std::wstring val = FromUtf8(it.substr(strlen(kVKeys[f][k]) + 1));
                if (!t.v[f].empty()) t.v[f] += L"; ";
                t.v[f] += val;
            }
        }
    }
}
static bool IsPictureComment(const std::string& it) {
    return VKeyIs(it, "METADATA_BLOCK_PICTURE") || VKeyIs(it, "COVERART") || VKeyIs(it, "COVERARTMIME");
}
static void ApplyVComments(VComments& vc, const Tags& t, unsigned mask) {
    std::vector<std::string> keep;
    for (auto& it : vc.items) {
        bool drop = false;
        for (int f = 0; f < F_COUNT && !drop; f++)
            if (mask & (1u << f))
                for (int k = 0; k < 3 && kVKeys[f][k]; k++) drop = drop || VKeyIs(it, kVKeys[f][k]);
        if (!drop) keep.push_back(it);
    }
    for (int f = 0; f < F_COUNT; f++)
        if ((mask & (1u << f)) && !t.v[f].empty()) keep.push_back(std::string(kVKeys[f][0]) + "=" + ToUtf8(t.v[f]));
    vc.items.swap(keep);
}

// FLAC PICTURE block body (also base64'd into Ogg METADATA_BLOCK_PICTURE).
static Bytes BuildPictureBody(const Cover& c) {
    Bytes b;
    AppendBE32(b, 3);  // front cover
    AppendBE32(b, (uint32_t)c.mime.size());
    Append(b, c.mime);
    AppendBE32(b, 0);  // description
    AppendBE32(b, c.w);
    AppendBE32(b, c.h);
    AppendBE32(b, 24);
    AppendBE32(b, 0);
    AppendBE32(b, (uint32_t)c.data.size());
    Append(b, c.data);
    return b;
}
static bool ParsePictureBody(const uint8_t* p, size_t n, Cover& c, uint32_t* type = nullptr) {
    if (n < 32) return false;
    if (type) *type = BE32(p);
    size_t i = 4;
    uint32_t ml = BE32(p + i); i += 4;
    if (ml > n - i) return false;
    c.mime.assign((const char*)p + i, ml); i += ml;
    if (i + 4 > n) return false;
    uint32_t dl = BE32(p + i); i += 4;
    if (dl > n - i || i + dl + 20 > n) return false;
    i += dl;
    c.w = BE32(p + i); c.h = BE32(p + i + 4);
    i += 16;
    uint32_t len = BE32(p + i); i += 4;
    if (len > n - i) return false;
    c.data.assign(p + i, p + i + len);
    if (c.mime.empty() || c.mime == "image/jpg") c.mime = SniffMime(c.data);
    return true;
}

// ---------------------------------------------------------------------------
// ID3v2

struct Id3Frame {
    char id[5];
    size_t off, len;          // whole frame (header + body) within Id3Tag::area
    size_t bodyOff, bodyLen;
    uint8_t fmt;              // second flag byte
};
struct Id3Tag {
    int ver = 0;
    uint32_t total = 0;       // header + body (+ footer): bytes before the audio
    Bytes area;               // tag body after the header (de-unsynchronised for v2.3 tag-level unsync)
    std::vector<Id3Frame> frames;
};

static void Deunsync(Bytes& b) {
    size_t o = 0;
    for (size_t i = 0; i < b.size(); i++) {
        b[o++] = b[i];
        if (b[i] == 0xFF && i + 1 < b.size() && b[i + 1] == 0) i++;
    }
    b.resize(o);
}

static uint32_t Id3SizeAt(FileH& f) {
    uint8_t h[10];
    if (!f.ReadAt(0, h, 10) || memcmp(h, "ID3", 3) || h[3] < 2 || h[3] > 4) return 0;
    return 10 + SyncSafe(h + 6) + ((h[3] == 4 && (h[5] & 0x10)) ? 10 : 0);
}

static bool ParseId3(FileH& f, Id3Tag& t) {
    uint8_t h[10];
    if (!f.ReadAt(0, h, 10) || memcmp(h, "ID3", 3) || h[3] < 2 || h[3] > 4) return false;
    t.ver = h[3];
    uint32_t sz = SyncSafe(h + 6);
    t.total = 10 + sz + ((t.ver == 4 && (h[5] & 0x10)) ? 10 : 0);
    int64_t fs = f.Size();
    if (10 + (int64_t)sz > fs) sz = (uint32_t)(fs > 10 ? fs - 10 : 0);
    if (!f.Read(10, sz, t.area)) return false;
    if (t.ver == 2) return true;  // v2.2 is read-only; a write replaces it with v2.4
    if ((h[5] & 0x80) && t.ver == 3) Deunsync(t.area);
    size_t p = 0;
    if (h[5] & 0x40) {
        if (t.area.size() < 4) return true;
        p = t.ver == 3 ? BE32(&t.area[0]) + 4 : SyncSafe(&t.area[0]);
    }
    while (p + 10 <= t.area.size()) {
        const uint8_t* q = &t.area[p];
        bool ok = true;
        for (int i = 0; i < 4; i++) ok = ok && ((q[i] >= 'A' && q[i] <= 'Z') || (q[i] >= '0' && q[i] <= '9'));
        if (!ok) break;
        uint32_t len = t.ver == 4 ? SyncSafe(q + 4) : BE32(q + 4);
        // iTunes once wrote v2.4 sizes as plain integers; fall back if the syncsafe reading doesn't land on a frame.
        if (t.ver == 4 && len >= 0x80) {
            uint32_t plain = BE32(q + 4);
            auto frameAt = [&](size_t e) {
                if (e == t.area.size()) return true;
                if (e + 4 > t.area.size()) return false;
                if (t.area[e] == 0) return true;
                for (int i = 0; i < 4; i++) {
                    uint8_t c = t.area[e + i];
                    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
                }
                return true;
            };
            if (!frameAt(p + 10 + len) && p + 10 + plain <= t.area.size() && frameAt(p + 10 + plain)) len = plain;
        }
        if (p + 10 + len > t.area.size()) break;
        Id3Frame fr;
        memcpy(fr.id, q, 4);
        fr.id[4] = 0;
        fr.off = p;
        fr.len = 10 + len;
        fr.bodyOff = p + 10;
        fr.bodyLen = len;
        fr.fmt = q[9];
        t.frames.push_back(fr);
        p += 10 + len;
    }
    return true;
}

static bool Id3FrameBody(const Id3Tag& t, const Id3Frame& fr, Bytes& out) {
    const uint8_t* b = &t.area[fr.bodyOff];
    size_t n = fr.bodyLen;
    if (t.ver == 4) {
        if (fr.fmt & 0x0C) return false;  // compressed / encrypted
        if (fr.fmt & 0x40) { if (n < 1) return false; b++; n--; }
        if (fr.fmt & 0x01) { if (n < 4) return false; b += 4; n -= 4; }
        out.assign(b, b + n);
        if (fr.fmt & 0x02) Deunsync(out);
    } else {
        if (fr.fmt & 0xC0) return false;
        if (fr.fmt & 0x20) { if (n < 1) return false; b++; n--; }
        out.assign(b, b + n);
    }
    return true;
}

// Decodes one string of an ID3 text encoding; returns bytes consumed (incl. terminator) via *used.
static std::wstring Id3String(int enc, const uint8_t* p, size_t n, size_t* used) {
    if (enc == 1 || enc == 2) {
        size_t e = 0;
        while (e + 1 < n && (p[e] || p[e + 1])) e += 2;
        if (used) *used = e + 1 < n ? e + 2 : n;
        size_t i = 0;
        bool be = enc == 2;
        if (enc == 1 && e >= 2) {
            if (p[0] == 0xFE && p[1] == 0xFF) { be = true; i = 2; }
            else if (p[0] == 0xFF && p[1] == 0xFE) { i = 2; }
        }
        std::wstring w;
        w.reserve((e - i) / 2);
        for (; i + 1 < e + 1 && i + 1 <= e; i += 2) w += (wchar_t)(be ? (p[i] << 8 | p[i + 1]) : (p[i + 1] << 8 | p[i]));
        return w;
    }
    size_t e = 0;
    while (e < n && p[e]) e++;
    if (used) *used = e < n ? e + 1 : n;
    return enc == 3 ? FromUtf8((const char*)p, e) : FromLatin1(p, e);
}

// Text frames may hold several NUL-separated values; they're shown joined with "; ".
static std::wstring Id3Text(const Bytes& b) {
    if (b.empty()) return {};
    int enc = b[0];
    std::wstring out;
    size_t i = 1;
    while (i < b.size()) {
        size_t used = 0;
        std::wstring s = Id3String(enc, &b[i], b.size() - i, &used);
        if (!used) break;
        i += used;
        if (s.empty()) continue;
        if (!out.empty()) out += L"; ";
        out += s;
    }
    return out;
}

// COMM: enc, lang[3], description, text.
static bool Id3Comment(const Bytes& b, std::wstring& desc, std::wstring& text) {
    if (b.size() < 4) return false;
    int enc = b[0];
    size_t used = 0;
    desc = Id3String(enc, &b[4], b.size() - 4, &used);
    size_t i = 4 + used;
    text = i < b.size() ? Id3String(enc, &b[i], b.size() - i, &used) : L"";
    return true;
}

// APIC: enc, mime\0, type, description, data.
static bool Id3Picture(const Bytes& b, Cover& c, int* type) {
    if (b.size() < 4) return false;
    int enc = b[0];
    size_t i = 1;
    while (i < b.size() && b[i]) i++;
    c.mime.assign((const char*)&b[1], i - 1);
    i++;
    if (i >= b.size()) return false;
    if (type) *type = b[i];
    i++;
    size_t used = 0;
    if (i < b.size()) Id3String(enc, &b[i], b.size() - i, &used);
    i += used;
    if (i > b.size()) return false;
    c.data.assign(b.begin() + i, b.end());
    if (c.mime.empty() || c.mime == "image/jpg" || c.mime.find('/') == std::string::npos) c.mime = SniffMime(c.data);
    return true;
}

static const char* const kId3Ids[F_COUNT] = { "TIT2", "TPE1", "TALB", "TPE2", "TDRC", "TRCK", "TPOS", "COMM" };

static void ReadId3(const Id3Tag& t, Tags& tags, bool& hasCover, Cover* coverOut) {
    if (t.ver == 2) {
        // v2.2: 3-char ids, 6-byte headers. Read the basics only.
        static const char* const ids22[F_COUNT] = { "TT2", "TP1", "TAL", "TP2", "TYE", "TRK", "TPA", "" };
        size_t p = 0;
        while (p + 6 <= t.area.size() && t.area[p]) {
            uint32_t len = BE24(&t.area[p + 3]);
            if (p + 6 + len > t.area.size()) break;
            Bytes body(t.area.begin() + p + 6, t.area.begin() + p + 6 + len);
            for (int f = 0; f < F_COUNT; f++)
                if (*ids22[f] && !memcmp(&t.area[p], ids22[f], 3) && tags.v[f].empty()) tags.v[f] = Id3Text(body);
            if (!memcmp(&t.area[p], "PIC", 3)) hasCover = true;
            p += 6 + len;
        }
        return;
    }
    std::wstring tyer, commAny;
    bool haveComm = false, coverFront = false;
    for (auto& fr : t.frames) {
        Bytes b;
        if (!memcmp(fr.id, "APIC", 4)) {
            hasCover = true;
            if (coverOut && !coverFront && Id3FrameBody(t, fr, b)) {
                Cover c;
                int type = 0;
                if (Id3Picture(b, c, &type) && (coverOut->data.empty() || type == 3)) {
                    *coverOut = std::move(c);
                    coverFront = type == 3;
                }
            }
            continue;
        }
        if (fr.id[0] != 'T' && memcmp(fr.id, "COMM", 4)) continue;
        if (!Id3FrameBody(t, fr, b)) continue;
        if (!memcmp(fr.id, "COMM", 4)) {
            std::wstring d, x;
            if (Id3Comment(b, d, x)) {
                if (d.empty() && !haveComm) { tags.v[F_COMMENT] = x; haveComm = true; }
                else if (commAny.empty() && d != L"iTunNORM" && d.compare(0, 5, L"iTun") != 0) commAny = x;
            }
            continue;
        }
        if (!memcmp(fr.id, "TYER", 4)) { tyer = Id3Text(b); continue; }
        for (int f = 0; f < F_COMMENT; f++)
            if (!memcmp(fr.id, kId3Ids[f], 4) && tags.v[f].empty()) tags.v[f] = Id3Text(b);
    }
    if (tags.v[F_YEAR].empty()) tags.v[F_YEAR] = tyer;
    if (!haveComm) tags.v[F_COMMENT] = commAny;
}

static void AppendId3Frame(Bytes& out, int ver, const char* id, const Bytes& body) {
    uint8_t h[10] = { (uint8_t)id[0], (uint8_t)id[1], (uint8_t)id[2], (uint8_t)id[3] };
    if (ver == 4) PutSyncSafe(h + 4, (uint32_t)body.size());
    else PutBE32(h + 4, (uint32_t)body.size());
    Append(out, h, 10);
    Append(out, body);
}
static void AppendId3Encoded(Bytes& b, int ver, const std::wstring& s, bool terminate) {
    if (ver == 4) {
        Append(b, ToUtf8(s));
        if (terminate) b.push_back(0);
    } else {
        b.push_back(0xFF); b.push_back(0xFE);
        for (wchar_t c : s) { b.push_back((uint8_t)c); b.push_back((uint8_t)(c >> 8)); }
        if (terminate) { b.push_back(0); b.push_back(0); }
    }
}

static bool WriteMp3(const std::wstring& path, const Tags& tags, unsigned mask, CoverOp coverOp, const Cover* cover,
                     std::wstring& err) {
    FileH f;
    if (!f.Open(path.c_str(), true)) { err = LastErrorText(); return false; }
    Id3Tag t;
    bool has = ParseId3(f, t);
    int ver = has && t.ver >= 3 ? t.ver : 4;
    Bytes body;
    if (has && t.ver >= 3) {
        for (auto& fr : t.frames) {
            bool drop = false;
            for (int f2 = 0; f2 < F_COMMENT && !drop; f2++)
                drop = (mask & (1u << f2)) && !memcmp(fr.id, kId3Ids[f2], 4);
            if ((mask & (1u << F_YEAR)) &&
                (!memcmp(fr.id, "TYER", 4) || !memcmp(fr.id, "TDAT", 4) || !memcmp(fr.id, "TIME", 4) || !memcmp(fr.id, "TRDA", 4)))
                drop = true;
            if ((mask & (1u << F_COMMENT)) && !memcmp(fr.id, "COMM", 4)) {
                Bytes b;
                std::wstring d, x;
                drop = Id3FrameBody(t, fr, b) && Id3Comment(b, d, x) && d.empty();
            }
            if (coverOp != COVER_KEEP && !memcmp(fr.id, "APIC", 4)) drop = true;
            if (!drop) Append(body, &t.area[fr.off], fr.len);
        }
    }
    for (int fl = 0; fl < F_COUNT; fl++) {
        if (!(mask & (1u << fl)) || tags.v[fl].empty()) continue;
        Bytes b;
        b.push_back(ver == 4 ? 3 : 1);
        if (fl == F_COMMENT) {
            Append(b, "eng", 3);
            AppendId3Encoded(b, ver, L"", true);
            AppendId3Encoded(b, ver, tags.v[fl], false);
            AppendId3Frame(body, ver, "COMM", b);
        } else if (fl == F_YEAR && ver == 3) {
            AppendId3Encoded(b, ver, tags.v[fl].substr(0, 4), false);
            AppendId3Frame(body, ver, "TYER", b);
        } else {
            AppendId3Encoded(b, ver, tags.v[fl], false);
            AppendId3Frame(body, ver, kId3Ids[fl], b);
        }
    }
    if (coverOp == COVER_SET && cover && !cover->data.empty()) {
        Bytes b;
        b.push_back(0);
        Append(b, cover->mime);
        b.push_back(0);
        b.push_back(3);  // front cover
        b.push_back(0);  // empty description
        Append(b, cover->data);
        AppendId3Frame(body, ver, "APIC", b);
    }

    uint8_t hdr[10] = { 'I', 'D', '3', (uint8_t)ver, 0, 0 };
    uint32_t oldTotal = has ? t.total : 0;
    if (has && body.size() + 10 <= oldTotal) {
        // Fits: rewrite the tag region only; the rest is padding.
        PutSyncSafe(hdr + 6, oldTotal - 10);
        size_t pad = oldTotal - 10 - body.size();
        if (!f.WriteAt(0, hdr, 10) || !f.Write(body) || !f.WriteZeros(pad)) { err = LastErrorText(); return false; }
        return true;
    }
    const size_t pad = 2048;
    PutSyncSafe(hdr + 6, (uint32_t)(body.size() + pad));
    std::wstring tmp = TempPathFor(path);
    {
        FileH o;
        if (!o.Create(tmp.c_str())) { err = L"couldn't create a temp file: " + LastErrorText(); return false; }
        int64_t size = f.Size();
        if (!o.Write(hdr, 10) || !o.Write(body) || !o.WriteZeros(pad) || !o.CopyFrom(f, oldTotal, size - oldTotal)) {
            err = L"write failed: " + LastErrorText();
            o.Close();
            DeleteFileW(tmp.c_str());
            return false;
        }
    }
    f.Close();
    return CommitTemp(path, tmp, err);
}

// ---------------------------------------------------------------------------
// FLAC

struct FlacBlock {
    uint8_t type;
    int64_t off;   // body offset in the file
    uint32_t len;
};
struct FlacInfo {
    int64_t start = 0;        // offset of "fLaC" (after any stray ID3v2 tag)
    int64_t audio = 0;        // first frame
    std::vector<FlacBlock> blocks;
};

static bool ParseFlac(FileH& f, FlacInfo& fi) {
    fi.start = Id3SizeAt(f);
    uint8_t m[4];
    if (!f.ReadAt(fi.start, m, 4) || memcmp(m, "fLaC", 4)) return false;
    int64_t p = fi.start + 4, size = f.Size();
    for (int i = 0; i < 4096; i++) {
        uint8_t h[4];
        if (!f.ReadAt(p, h, 4)) return false;
        FlacBlock b = { (uint8_t)(h[0] & 0x7F), p + 4, BE24(h + 1) };
        if (b.off + b.len > size) return false;
        fi.blocks.push_back(b);
        p = b.off + b.len;
        if (h[0] & 0x80) break;
    }
    fi.audio = p;
    return !fi.blocks.empty() && fi.blocks[0].type == 0;
}

static bool ReadFlacTags(FileH& f, Tags& tags, bool& hasCover, Cover* coverOut) {
    FlacInfo fi;
    if (!ParseFlac(f, fi)) return false;
    bool front = false;
    for (auto& b : fi.blocks) {
        if (b.type == 4) {
            Bytes d;
            VComments vc;
            if (f.Read(b.off, b.len, d) && ParseVComments(d.data(), d.size(), vc)) VCommentsToTags(vc, tags);
        } else if (b.type == 6) {
            hasCover = true;
            if (coverOut && !front) {
                Bytes d;
                Cover c;
                uint32_t type = 0;
                if (f.Read(b.off, b.len, d) && ParsePictureBody(d.data(), d.size(), c, &type) &&
                    (coverOut->data.empty() || type == 3)) {
                    *coverOut = std::move(c);
                    front = type == 3;
                }
            }
        }
    }
    return true;
}

static bool WriteFlac(const std::wstring& path, const Tags& tags, unsigned mask, CoverOp coverOp, const Cover* cover,
                      std::wstring& err) {
    FileH f;
    if (!f.Open(path.c_str(), true)) { err = LastErrorText(); return false; }
    FlacInfo fi;
    if (!ParseFlac(f, fi)) { err = L"not a valid FLAC file"; return false; }
    struct Out { uint8_t type; Bytes body; };
    std::vector<Out> out;
    bool haveVc = false;
    auto pushVc = [&](const Bytes* old) {
        VComments vc;
        if (old) ParseVComments(old->data(), old->size(), vc);
        else vc.vendor = "Pretzel";
        ApplyVComments(vc, tags, mask);
        out.push_back({ 4, BuildVComments(vc) });
        if (coverOp == COVER_SET && cover && !cover->data.empty()) out.push_back({ 6, BuildPictureBody(*cover) });
        haveVc = true;
    };
    for (auto& b : fi.blocks) {
        if (b.type == 1) continue;                               // padding: rebuilt below
        if (b.type == 6 && coverOp != COVER_KEEP) continue;
        Bytes d;
        if (!f.Read(b.off, b.len, d)) { err = L"read failed"; return false; }
        if (b.type == 4) {
            if (!haveVc) pushVc(&d);
            continue;
        }
        out.push_back({ b.type, std::move(d) });
        if (b.type == 0 && !haveVc) {
            // A file without comments gets them right after STREAMINFO.
            bool later = false;
            for (auto& x : fi.blocks) later = later || x.type == 4;
            if (!later) pushVc(nullptr);
        }
    }
    size_t need = 0;
    for (auto& o : out) need += 4 + o.body.size();
    int64_t oldLen = fi.audio - (fi.start + 4);
    auto emit = [&](FileH& w, size_t padding, bool padBlock) {
        Bytes meta;
        for (size_t i = 0; i < out.size(); i++) {
            uint8_t h[4] = { out[i].type };
            if (i + 1 == out.size() && !padBlock) h[0] |= 0x80;
            h[1] = (uint8_t)(out[i].body.size() >> 16); h[2] = (uint8_t)(out[i].body.size() >> 8); h[3] = (uint8_t)out[i].body.size();
            Append(meta, h, 4);
            Append(meta, out[i].body);
        }
        if (padBlock) {
            uint8_t h[4] = { 0x81, (uint8_t)(padding >> 16), (uint8_t)(padding >> 8), (uint8_t)padding };
            Append(meta, h, 4);
            meta.resize(meta.size() + padding, 0);
        }
        return w.Write(meta);
    };
    for (auto& o : out)
        if (o.body.size() >= (1u << 24)) { err = L"a metadata block is over 16 MB (cover too large)"; return false; }
    if ((int64_t)need == oldLen || (int64_t)need + 4 <= oldLen) {
        bool padBlock = (int64_t)need != oldLen;
        if (!f.Seek(fi.start + 4) || !emit(f, padBlock ? (size_t)(oldLen - need - 4) : 0, padBlock)) {
            err = L"write failed: " + LastErrorText();
            return false;
        }
        return true;
    }
    std::wstring tmp = TempPathFor(path);
    {
        FileH o;
        if (!o.Create(tmp.c_str())) { err = L"couldn't create a temp file: " + LastErrorText(); return false; }
        if (!o.CopyFrom(f, 0, fi.start + 4) || !emit(o, 4096, true) || !o.CopyFrom(f, fi.audio, f.Size() - fi.audio)) {
            err = L"write failed: " + LastErrorText();
            o.Close();
            DeleteFileW(tmp.c_str());
            return false;
        }
    }
    f.Close();
    return CommitTemp(path, tmp, err);
}

// ---------------------------------------------------------------------------
// Ogg (Opus / Vorbis)

static uint32_t OggCrc(const uint8_t* p, size_t n, uint32_t crc = 0) {
    static uint32_t table[256];
    static bool init = false;
    if (!init) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t r = i << 24;
            for (int k = 0; k < 8; k++) r = r & 0x80000000u ? (r << 1) ^ 0x04C11DB7u : r << 1;
            table[i] = r;
        }
        init = true;
    }
    for (size_t i = 0; i < n; i++) crc = (crc << 8) ^ table[((crc >> 24) ^ p[i]) & 0xFF];
    return crc;
}

struct OggHeaders {
    uint32_t serial = 0;
    bool opus = false;
    std::vector<Bytes> packets;  // id, comment[, setup]
    int64_t page0End = 0;        // end of the first page (kept as is)
    int64_t end = 0;             // end of the last header page
    uint32_t pages = 0;          // header pages after page 0
    bool clean = true;           // headers end exactly on a page boundary, no other streams interleaved
};

// Reads the page header at off: returns header length and body length.
static bool OggPageAt(FileH& f, int64_t off, uint8_t* hdr /*282*/, uint32_t& hlen, uint32_t& blen) {
    if (!f.ReadAt(off, hdr, 27) || memcmp(hdr, "OggS", 4)) return false;
    uint8_t segs = hdr[26];
    if (!f.ReadAt(off + 27, hdr + 27, segs)) return false;
    hlen = 27 + segs;
    blen = 0;
    for (int i = 0; i < segs; i++) blen += hdr[27 + i];
    return true;
}

static bool ParseOggHeaders(FileH& f, OggHeaders& oh) {
    uint8_t hdr[282];
    uint32_t hlen, blen;
    if (!OggPageAt(f, 0, hdr, hlen, blen) || !(hdr[5] & 2)) return false;
    oh.serial = LE32(hdr + 14);
    Bytes body;
    if (!f.Read(hlen, blen, body)) return false;
    if (body.size() >= 8 && !memcmp(body.data(), "OpusHead", 8)) oh.opus = true;
    else if (!(body.size() >= 7 && body[0] == 1 && !memcmp(&body[1], "vorbis", 6))) return false;
    oh.packets.push_back(body);
    oh.page0End = hlen + blen;
    size_t want = oh.opus ? 2 : 3;
    int64_t p = oh.page0End, size = f.Size();
    Bytes cur;
    while ((int64_t)p < size && oh.packets.size() < want) {
        if (!OggPageAt(f, p, hdr, hlen, blen)) return false;
        if (LE32(hdr + 14) != oh.serial) { oh.clean = false; p += hlen + blen; continue; }
        if (!f.Read(p + hlen, blen, body)) return false;
        oh.pages++;
        size_t pos = 0;
        uint8_t segs = hdr[26];
        for (int i = 0; i < segs; i++) {
            uint8_t l = hdr[27 + i];
            if (oh.packets.size() >= want) { oh.clean = false; break; }  // audio shares the last header page
            cur.insert(cur.end(), body.begin() + pos, body.begin() + pos + l);
            pos += l;
            if (l < 255) { oh.packets.push_back(std::move(cur)); cur.clear(); }
        }
        p += hlen + blen;
        if (cur.size() > (64u << 20)) return false;
    }
    oh.end = p;
    return oh.packets.size() == want;
}

static bool OggCommentsOf(const OggHeaders& oh, VComments& vc) {
    const Bytes& c = oh.packets[1];
    if (oh.opus) return c.size() >= 8 && !memcmp(c.data(), "OpusTags", 8) && ParseVComments(c.data() + 8, c.size() - 8, vc);
    return c.size() >= 7 && c[0] == 3 && !memcmp(&c[1], "vorbis", 6) && ParseVComments(c.data() + 7, c.size() - 7, vc);
}

static bool ReadOggTags(FileH& f, Tags& tags, bool& hasCover, Cover* coverOut) {
    OggHeaders oh;
    if (!ParseOggHeaders(f, oh)) return false;
    VComments vc;
    if (!OggCommentsOf(oh, vc)) return true;
    VCommentsToTags(vc, tags);
    for (auto& it : vc.items) {
        if (!VKeyIs(it, "METADATA_BLOCK_PICTURE")) continue;
        hasCover = true;
        if (coverOut && coverOut->data.empty()) {
            Bytes d = Base64Decode(it.c_str() + 23, it.size() - 23);
            ParsePictureBody(d.data(), d.size(), *coverOut);
        }
    }
    return true;
}

// Lays packets out on pages (granule 0 where a packet ends, -1 where none does).
static Bytes OggPages(const std::vector<const Bytes*>& packets, uint32_t serial, uint32_t seq0, uint32_t& pages) {
    std::vector<uint8_t> lacing;
    Bytes data;
    for (auto* p : packets) {
        size_t n = p->size();
        while (n >= 255) { lacing.push_back(255); n -= 255; }
        lacing.push_back((uint8_t)n);
        Append(data, *p);
    }
    Bytes out;
    size_t li = 0, di = 0;
    pages = 0;
    bool continued = false;
    while (li < lacing.size()) {
        size_t segs = lacing.size() - li < 255 ? lacing.size() - li : 255;
        size_t blen = 0;
        bool ends = false;
        for (size_t i = 0; i < segs; i++) { blen += lacing[li + i]; if (lacing[li + i] < 255) ends = true; }
        uint8_t h[27] = { 'O', 'g', 'g', 'S', 0, (uint8_t)(continued ? 1 : 0) };
        PutBE64(h + 6, 0);
        if (!ends) memset(h + 6, 0xFF, 8);
        PutLE32(h + 14, serial);
        PutLE32(h + 18, seq0 + pages);
        h[26] = (uint8_t)segs;
        size_t start = out.size();
        Append(out, h, 27);
        Append(out, &lacing[li], segs);
        Append(out, &data[di], blen);
        uint32_t crc = OggCrc(&out[start], out.size() - start);
        PutLE32(&out[start + 22], crc);
        continued = lacing[li + segs - 1] == 255;
        li += segs;
        di += blen;
        pages++;
    }
    return out;
}

static bool WriteOgg(const std::wstring& path, const Tags& tags, unsigned mask, CoverOp coverOp, const Cover* cover,
                     std::wstring& err) {
    FileH f;
    if (!f.Open(path.c_str(), true)) { err = LastErrorText(); return false; }
    OggHeaders oh;
    if (!ParseOggHeaders(f, oh)) { err = L"not an Ogg Opus/Vorbis file"; return false; }
    if (!oh.clean) { err = L"unusual Ogg layout (multiplexed streams); not touched"; return false; }
    VComments vc;
    OggCommentsOf(oh, vc);
    ApplyVComments(vc, tags, mask);
    if (coverOp != COVER_KEEP) {
        std::vector<std::string> keep;
        for (auto& it : vc.items) if (!IsPictureComment(it)) keep.push_back(it);
        vc.items.swap(keep);
        if (coverOp == COVER_SET && cover && !cover->data.empty())
            vc.items.push_back("METADATA_BLOCK_PICTURE=" + Base64Encode(BuildPictureBody(*cover)));
    }
    Bytes comment;
    if (oh.opus) Append(comment, "OpusTags", 8);
    else Append(comment, "\x03vorbis", 7);
    Append(comment, BuildVComments(vc));
    if (!oh.opus) comment.push_back(1);  // framing bit
    std::vector<const Bytes*> pk = { &comment };
    for (size_t i = 2; i < oh.packets.size(); i++) pk.push_back(&oh.packets[i]);
    uint32_t newPages = 0;
    Bytes headerPages = OggPages(pk, oh.serial, 1, newPages);
    int32_t delta = (int32_t)newPages - (int32_t)oh.pages;

    int64_t size = f.Size();
    Bytes rest;
    if (!f.Read(oh.end, (size_t)(size - oh.end), rest)) { err = L"read failed"; return false; }
    if (delta) {
        // Renumber the following pages of this stream and fix their CRCs.
        size_t p = 0;
        while (p + 27 <= rest.size() && !memcmp(&rest[p], "OggS", 4)) {
            uint8_t segs = rest[p + 26];
            if (p + 27 + segs > rest.size()) break;
            size_t blen = 0;
            for (int i = 0; i < segs; i++) blen += rest[p + 27 + i];
            size_t plen = 27 + segs + blen;
            if (p + plen > rest.size()) break;
            if (LE32(&rest[p + 14]) == oh.serial) {
                PutLE32(&rest[p + 18], LE32(&rest[p + 18]) + delta);
                PutLE32(&rest[p + 22], 0);
                PutLE32(&rest[p + 22], OggCrc(&rest[p], plen));
            }
            p += plen;
        }
    }
    std::wstring tmp = TempPathFor(path);
    {
        FileH o;
        if (!o.Create(tmp.c_str())) { err = L"couldn't create a temp file: " + LastErrorText(); return false; }
        if (!o.CopyFrom(f, 0, oh.page0End) || !o.Write(headerPages) || !o.Write(rest)) {
            err = L"write failed: " + LastErrorText();
            o.Close();
            DeleteFileW(tmp.c_str());
            return false;
        }
    }
    f.Close();
    return CommitTemp(path, tmp, err);
}

// ---------------------------------------------------------------------------
// MP4 / M4A

#define FCC(a, b, c, d) ((uint32_t)(uint8_t)(a) << 24 | (uint32_t)(uint8_t)(b) << 16 | (uint32_t)(uint8_t)(c) << 8 | (uint8_t)(d))

struct Atom {
    uint32_t type;
    int64_t off;     // header start
    int64_t size;    // whole atom
    uint32_t hdr;    // header length (8 or 16)
};

static bool ParseAtoms(const uint8_t* p, size_t n, std::vector<Atom>& out) {
    size_t i = 0;
    while (i + 8 <= n) {
        Atom a;
        a.off = i;
        a.size = BE32(p + i);
        a.type = BE32(p + i + 4);
        a.hdr = 8;
        if (a.size == 1) {
            if (i + 16 > n) return false;
            a.size = (int64_t)BE64(p + i + 8);
            a.hdr = 16;
        } else if (a.size == 0) {
            a.size = n - i;
        }
        if (a.size < a.hdr || (uint64_t)a.size > n - i) return false;
        out.push_back(a);
        i += (size_t)a.size;
    }
    return true;
}

static bool TopAtoms(FileH& f, std::vector<Atom>& out) {
    int64_t p = 0, size = f.Size();
    while (p + 8 <= size) {
        uint8_t h[16];
        if (!f.ReadAt(p, h, 8)) return false;
        Atom a = { BE32(h + 4), p, BE32(h), 8 };
        if (a.size == 1) {
            if (!f.ReadAt(p + 8, h + 8, 8)) return false;
            a.size = (int64_t)BE64(h + 8);
            a.hdr = 16;
        } else if (a.size == 0) {
            a.size = size - p;
        }
        if (a.size < a.hdr || p + a.size > size) return false;
        out.push_back(a);
        p += a.size;
    }
    return !out.empty();
}

static const Atom* FindAtom(const std::vector<Atom>& v, uint32_t type) {
    for (auto& a : v) if (a.type == type) return &a;
    return nullptr;
}

// Locates moov/udta/meta/ilst inside a moov buffer; offsets are within the buffer.
struct IlstLoc { bool found = false; size_t off = 0, size = 0, hdr = 8; };
static IlstLoc FindIlst(const Bytes& moov, const Atom& moovAtom) {
    IlstLoc r;
    std::vector<Atom> kids, ukids, mkids;
    size_t mb = moovAtom.hdr;
    if (!ParseAtoms(&moov[mb], moov.size() - mb, kids)) return r;
    const Atom* udta = FindAtom(kids, FCC('u', 'd', 't', 'a'));
    if (!udta) return r;
    size_t ub = mb + (size_t)udta->off + udta->hdr;
    if (!ParseAtoms(&moov[ub], (size_t)udta->size - udta->hdr, ukids)) return r;
    const Atom* meta = FindAtom(ukids, FCC('m', 'e', 't', 'a'));
    if (!meta || meta->size < meta->hdr + 4) return r;
    size_t metab = ub + (size_t)meta->off + meta->hdr + 4;
    if (!ParseAtoms(&moov[metab], (size_t)meta->size - meta->hdr - 4, mkids)) return r;
    const Atom* ilst = FindAtom(mkids, FCC('i', 'l', 's', 't'));
    if (!ilst) return r;
    r.found = true;
    r.off = metab + (size_t)ilst->off;
    r.size = (size_t)ilst->size;
    r.hdr = ilst->hdr;
    return r;
}

static const uint32_t kMp4Keys[F_COUNT] = {
    FCC(0xA9, 'n', 'a', 'm'), FCC(0xA9, 'A', 'R', 'T'), FCC(0xA9, 'a', 'l', 'b'), FCC('a', 'A', 'R', 'T'),
    FCC(0xA9, 'd', 'a', 'y'), FCC('t', 'r', 'k', 'n'), FCC('d', 'i', 's', 'k'),
    FCC(0xA9, 'c', 'm', 't'),
};

// First 'data' child of an ilst item: type code and payload.
static bool Mp4ItemData(const uint8_t* item, size_t n, uint32_t hdr, uint32_t& type, const uint8_t*& data, size_t& len) {
    std::vector<Atom> kids;
    if (!ParseAtoms(item + hdr, n - hdr, kids)) return false;
    for (auto& k : kids) {
        if (k.type != FCC('d', 'a', 't', 'a') || k.size < k.hdr + 8) continue;
        const uint8_t* d = item + hdr + k.off + k.hdr;
        type = BE32(d) & 0xFFFFFF;
        data = d + 8;
        len = (size_t)k.size - k.hdr - 8;
        return true;
    }
    return false;
}

static bool ReadMp4Tags(FileH& f, Tags& tags, bool& hasCover, Cover* coverOut) {
    std::vector<Atom> top;
    if (!TopAtoms(f, top)) return false;
    const Atom* moovA = FindAtom(top, FCC('m', 'o', 'o', 'v'));
    if (!moovA || moovA->size > (256 << 20)) return false;
    Bytes moov;
    if (!f.Read(moovA->off, (size_t)moovA->size, moov)) return false;
    Atom ma = *moovA;
    ma.off = 0;
    IlstLoc il = FindIlst(moov, ma);
    if (!il.found) return true;
    std::vector<Atom> items;
    if (!ParseAtoms(&moov[il.off + il.hdr], il.size - il.hdr, items)) return true;
    for (auto& it : items) {
        const uint8_t* ip = &moov[il.off + il.hdr + (size_t)it.off];
        uint32_t type;
        const uint8_t* d;
        size_t len;
        if (!Mp4ItemData(ip, (size_t)it.size, it.hdr, type, d, len)) continue;
        if (it.type == FCC('c', 'o', 'v', 'r')) {
            hasCover = true;
            if (coverOut && coverOut->data.empty()) {
                coverOut->data.assign(d, d + len);
                coverOut->mime = type == 14 ? "image/png" : type == 13 ? "image/jpeg" : SniffMime(coverOut->data);
            }
            continue;
        }
        for (int fl = 0; fl < F_COUNT; fl++) {
            if (it.type != kMp4Keys[fl]) continue;
            if (fl == F_TRACK || fl == F_DISC) {
                if (len >= 6) {
                    uint32_t n = BE16(d + 2), t = BE16(d + 4);
                    tags.v[fl] = n ? std::to_wstring(n) + (t ? L"/" + std::to_wstring(t) : L"") : L"";
                }
            } else {
                tags.v[fl] = FromUtf8((const char*)d, len);
            }
        }
    }
    return true;
}

static Bytes Mp4Box(uint32_t type, const Bytes& body) {
    Bytes b;
    AppendBE32(b, (uint32_t)(body.size() + 8));
    AppendBE32(b, type);
    Append(b, body);
    return b;
}
static Bytes Mp4DataItem(uint32_t key, uint32_t typeCode, const Bytes& payload) {
    Bytes d;
    AppendBE32(d, typeCode);
    AppendBE32(d, 0);
    Append(d, payload);
    return Mp4Box(key, Mp4Box(FCC('d', 'a', 't', 'a'), d));
}

// Shifts chunk offsets (stco/co64) that point at or past `from` by `shift`, inside a moov buffer.
static void Mp4ShiftOffsets(uint8_t* p, size_t n, int64_t from, int64_t shift) {
    std::vector<Atom> kids;
    if (!ParseAtoms(p, n, kids)) return;
    for (auto& k : kids) {
        uint8_t* b = p + k.off + k.hdr;
        size_t bl = (size_t)k.size - k.hdr;
        switch (k.type) {
        case FCC('t', 'r', 'a', 'k'): case FCC('m', 'd', 'i', 'a'): case FCC('m', 'i', 'n', 'f'): case FCC('s', 't', 'b', 'l'):
            Mp4ShiftOffsets(b, bl, from, shift);
            break;
        case FCC('s', 't', 'c', 'o'): {
            if (bl < 8) break;
            uint32_t cnt = BE32(b + 4);
            for (uint32_t i = 0; i < cnt && 8 + i * 4 + 4 <= bl; i++) {
                uint8_t* e = b + 8 + i * 4;
                if ((int64_t)BE32(e) >= from) PutBE32(e, (uint32_t)(BE32(e) + shift));
            }
            break;
        }
        case FCC('c', 'o', '6', '4'): {
            if (bl < 8) break;
            uint32_t cnt = BE32(b + 4);
            for (uint32_t i = 0; i < cnt && 8 + i * 8 + 8 <= bl; i++) {
                uint8_t* e = b + 8 + i * 8;
                if ((int64_t)BE64(e) >= from) PutBE64(e, BE64(e) + shift);
            }
            break;
        }
        }
    }
}

static bool WriteMp4(const std::wstring& path, const Tags& tags, unsigned mask, CoverOp coverOp, const Cover* cover,
                     std::wstring& err) {
    FileH f;
    if (!f.Open(path.c_str(), true)) { err = LastErrorText(); return false; }
    std::vector<Atom> top;
    if (!TopAtoms(f, top)) { err = L"not a valid MP4 file"; return false; }
    if (FindAtom(top, FCC('m', 'o', 'o', 'f'))) { err = L"fragmented MP4 isn't supported"; return false; }
    size_t mi = 0;
    while (mi < top.size() && top[mi].type != FCC('m', 'o', 'o', 'v')) mi++;
    if (mi == top.size()) { err = L"no moov atom"; return false; }
    Atom moovA = top[mi];
    if (moovA.size > (256 << 20)) { err = L"moov atom too large"; return false; }
    Bytes moov;
    if (!f.Read(moovA.off, (size_t)moovA.size, moov)) { err = L"read failed"; return false; }
    Atom ma = moovA;
    ma.off = 0;

    // New ilst body: unmanaged items kept, managed ones replaced.
    IlstLoc il = FindIlst(moov, ma);
    Bytes ilst;
    if (il.found) {
        std::vector<Atom> items;
        ParseAtoms(&moov[il.off + il.hdr], il.size - il.hdr, items);
        for (auto& it : items) {
            bool drop = false;
            for (int fl = 0; fl < F_COUNT && !drop; fl++) drop = (mask & (1u << fl)) && it.type == kMp4Keys[fl];
            if (coverOp != COVER_KEEP && it.type == FCC('c', 'o', 'v', 'r')) drop = true;
            if (!drop) Append(ilst, &moov[il.off + il.hdr + (size_t)it.off], (size_t)it.size);
        }
    }
    for (int fl = 0; fl < F_COUNT; fl++) {
        if (!(mask & (1u << fl)) || tags.v[fl].empty()) continue;
        if (fl == F_TRACK || fl == F_DISC) {
            int n, t;
            SplitNumTotal(tags.v[fl], n, t);
            if (!n) continue;
            Bytes p(fl == F_TRACK ? 8 : 6, 0);
            PutBE16(&p[2], n);
            PutBE16(&p[4], t);
            Append(ilst, Mp4DataItem(kMp4Keys[fl], 0, p));
        } else {
            std::string s = ToUtf8(tags.v[fl]);
            Append(ilst, Mp4DataItem(kMp4Keys[fl], 1, Bytes(s.begin(), s.end())));
        }
    }
    if (coverOp == COVER_SET && cover && !cover->data.empty())
        Append(ilst, Mp4DataItem(FCC('c', 'o', 'v', 'r'), cover->mime == "image/png" ? 14 : 13, cover->data));

    // Rebuild moov -> udta -> meta with the new ilst; everything else is copied as is.
    static const uint8_t hdlr[] = { 0, 0, 0, 0, 0, 0, 0, 0, 'm', 'd', 'i', 'r', 'a', 'p', 'p', 'l', 0, 0, 0, 0, 0, 0, 0, 0, 0 };
    auto newMeta = [&](const uint8_t* old, size_t oldLen /*children, after version/flags*/) {
        Bytes body(4, 0);
        bool haveHdlr = false;
        if (old) {
            std::vector<Atom> kids;
            ParseAtoms(old, oldLen, kids);
            for (auto& k : kids) {
                if (k.type == FCC('i', 'l', 's', 't')) continue;
                if (k.type == FCC('h', 'd', 'l', 'r')) haveHdlr = true;
                Append(body, old + k.off, (size_t)k.size);
            }
        }
        if (!haveHdlr) {
            Bytes hb = Mp4Box(FCC('h', 'd', 'l', 'r'), Bytes(hdlr, hdlr + sizeof(hdlr)));
            body.insert(body.begin() + 4, hb.begin(), hb.end());
        }
        Append(body, Mp4Box(FCC('i', 'l', 's', 't'), ilst));
        return Mp4Box(FCC('m', 'e', 't', 'a'), body);
    };
    std::vector<Atom> kids;
    if (!ParseAtoms(&moov[moovA.hdr], moov.size() - moovA.hdr, kids)) { err = L"damaged moov atom"; return false; }
    Bytes nm;
    bool haveUdta = false;
    for (auto& k : kids) {
        const uint8_t* kp = &moov[moovA.hdr + (size_t)k.off];
        if (k.type != FCC('u', 'd', 't', 'a') || haveUdta) { Append(nm, kp, (size_t)k.size); continue; }
        haveUdta = true;
        std::vector<Atom> uk;
        ParseAtoms(kp + k.hdr, (size_t)k.size - k.hdr, uk);
        Bytes ub;
        bool haveMeta = false;
        for (auto& u : uk) {
            const uint8_t* up = kp + k.hdr + u.off;
            if (u.type == FCC('m', 'e', 't', 'a') && !haveMeta && u.size >= u.hdr + 4) {
                haveMeta = true;
                Append(ub, newMeta(up + u.hdr + 4, (size_t)u.size - u.hdr - 4));
            } else {
                Append(ub, up, (size_t)u.size);
            }
        }
        if (!haveMeta) Append(ub, newMeta(nullptr, 0));
        Append(nm, Mp4Box(FCC('u', 'd', 't', 'a'), ub));
    }
    if (!haveUdta) Append(nm, Mp4Box(FCC('u', 'd', 't', 'a'), newMeta(nullptr, 0)));
    Bytes newMoov = Mp4Box(FCC('m', 'o', 'o', 'v'), nm);

    // In place when a free/skip atom right after moov can absorb the size change.
    int64_t avail = moovA.size;
    bool freeAfter = mi + 1 < top.size() && (top[mi + 1].type == FCC('f', 'r', 'e', 'e') || top[mi + 1].type == FCC('s', 'k', 'i', 'p'));
    if (freeAfter) avail += top[mi + 1].size;
    int64_t slack = avail - (int64_t)newMoov.size();
    if (slack == 0 || slack >= 8) {
        if (slack >= 8) {
            Bytes fr(8, 0);
            PutBE32(&fr[0], (uint32_t)slack);
            PutBE32(&fr[4], FCC('f', 'r', 'e', 'e'));
            Append(newMoov, fr);
            newMoov.resize((size_t)avail, 0);
        }
        if (!f.WriteAt(moovA.off, newMoov.data(), newMoov.size())) { err = L"write failed: " + LastErrorText(); return false; }
        return true;
    }
    // Rewrite: moov + 4 KB free; chunk offsets past the old moov move by the difference.
    const uint32_t pad = 4096;
    int64_t oldEnd = moovA.off + avail;
    int64_t shift = (int64_t)newMoov.size() + pad - avail;
    Mp4ShiftOffsets(&newMoov[8], newMoov.size() - 8, oldEnd, shift);
    Bytes fr(pad, 0);
    PutBE32(&fr[0], pad);
    PutBE32(&fr[4], FCC('f', 'r', 'e', 'e'));
    std::wstring tmp = TempPathFor(path);
    {
        FileH o;
        if (!o.Create(tmp.c_str())) { err = L"couldn't create a temp file: " + LastErrorText(); return false; }
        if (!o.CopyFrom(f, 0, moovA.off) || !o.Write(newMoov) || !o.Write(fr) || !o.CopyFrom(f, oldEnd, f.Size() - oldEnd)) {
            err = L"write failed: " + LastErrorText();
            o.Close();
            DeleteFileW(tmp.c_str());
            return false;
        }
    }
    f.Close();
    return CommitTemp(path, tmp, err);
}

// ---------------------------------------------------------------------------
// Front door

static Fmt FormatOf(const wchar_t* path) {
    const wchar_t* dot = wcsrchr(path, L'.');
    if (!dot) return FMT_NONE;
    const wchar_t* e = dot + 1;
    if (!_wcsicmp(e, L"mp3")) return FMT_MP3;
    if (!_wcsicmp(e, L"flac")) return FMT_FLAC;
    if (!_wcsicmp(e, L"opus") || !_wcsicmp(e, L"ogg") || !_wcsicmp(e, L"oga")) return FMT_OGG;
    if (!_wcsicmp(e, L"m4a") || !_wcsicmp(e, L"mp4") || !_wcsicmp(e, L"m4b")) return FMT_M4A;
    return FMT_NONE;
}

// coverOut (optional) receives the front cover (or the first picture).
static bool ReadTags(const wchar_t* path, Fmt fmt, Tags& tags, bool& hasCover, Cover* coverOut, std::wstring* err = nullptr) {
    tags = Tags();
    hasCover = false;
    FileH f;
    if (!f.Open(path, false)) { if (err) *err = LastErrorText(); return false; }
    bool ok = false;
    switch (fmt) {
    case FMT_MP3: {
        Id3Tag t;
        ok = true;
        if (ParseId3(f, t)) ReadId3(t, tags, hasCover, coverOut);
        break;
    }
    case FMT_FLAC: ok = ReadFlacTags(f, tags, hasCover, coverOut); break;
    case FMT_OGG: ok = ReadOggTags(f, tags, hasCover, coverOut); break;
    case FMT_M4A: ok = ReadMp4Tags(f, tags, hasCover, coverOut); break;
    default: break;
    }
    if (!ok && err) *err = L"couldn't read the tags (damaged or unsupported file)";
    return ok;
}

static bool WriteTags(const std::wstring& path, Fmt fmt, const Tags& tags, unsigned mask, CoverOp coverOp,
                      const Cover* cover, std::wstring& err) {
    if (!mask && coverOp == COVER_KEEP) return true;
    switch (fmt) {
    case FMT_MP3: return WriteMp3(path, tags, mask, coverOp, cover, err);
    case FMT_FLAC: return WriteFlac(path, tags, mask, coverOp, cover, err);
    case FMT_OGG: return WriteOgg(path, tags, mask, coverOp, cover, err);
    case FMT_M4A: return WriteMp4(path, tags, mask, coverOp, cover, err);
    default: err = L"unsupported format"; return false;
    }
}
