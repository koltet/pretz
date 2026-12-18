// Self-check (build.ps1 -test): writes synthetic MP3/FLAC/Ogg Opus/M4A files, tags them a few times
// (in place and with rewrites, with and without covers) and checks tags read back and audio bytes survive.
// Set PRETZ_TESTDIR to keep the files (for checking them with another tagger).
#include <stdio.h>

static int g_fails;
static FILE* g_log;
#define CHECK(c) do { if (!(c)) { g_fails++; fprintf(g_log, "FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static Bytes Rand(size_t n, uint32_t seed) {
    Bytes b(n);
    for (auto& c : b) { seed = seed * 1664525 + 1013904223; c = (uint8_t)(seed >> 24); }
    return b;
}
static void PutFile(const std::wstring& p, const Bytes& b) { FileH f; f.Create(p.c_str()); f.Write(b); }
static Bytes GetFile(const std::wstring& p) { Bytes b; ReadWholeFile(p, b, 1u << 30); return b; }
static Bytes Tail(const Bytes& b, size_t n) { return b.size() >= n ? Bytes(b.end() - n, b.end()) : Bytes(); }

static Cover TestCover(size_t n, uint32_t seed) {
    Cover c;
    c.data = Rand(n, seed);
    c.data[0] = 0xFF; c.data[1] = 0xD8;
    c.w = c.h = 500;
    return c;
}

static Tags SampleTags(int k) {
    Tags t;
    t.v[F_TITLE] = L"T\x00EDtle \x65E5\x672C " + std::to_wstring(k);
    t.v[F_ARTIST] = L"Art\x00EFst";
    t.v[F_ALBUM] = L"Album " + std::to_wstring(k);
    t.v[F_ALBUMARTIST] = L"Album Artist";
    t.v[F_YEAR] = L"2010";
    t.v[F_TRACK] = std::to_wstring(k + 1);
    t.v[F_DISC] = L"1";
    t.v[F_COMMENT] = L"https://youtu.be/x";
    return t;
}

static bool SameTags(const Tags& a, const Tags& b) {
    for (int f = 0; f < F_COUNT; f++)
        if (a.v[f] != b.v[f]) { fprintf(g_log, "  field %d: '%ls' vs '%ls'\n", f, a.v[f].c_str(), b.v[f].c_str()); return false; }
    return true;
}

// Writes tags (all fields) + optional cover, reads back, compares.
static void RoundTrip(const std::wstring& p, Fmt fmt, const Tags& t, CoverOp op, const Cover* c, bool expectCover) {
    std::wstring err;
    bool ok = WriteTags(p, fmt, t, (1u << F_COUNT) - 1, op, c, err);
    if (!ok) fprintf(g_log, "  write error: %ls\n", err.c_str());
    CHECK(ok);
    Tags r;
    bool has = false;
    Cover rc;
    CHECK(ReadTags(p.c_str(), fmt, r, has, &rc));
    if (!SameTags(r, t) || has != expectCover) fprintf(g_log, "  in %ls (step title %d)\n", FileName(p).c_str(), (int)t.v[F_TITLE].back());
    CHECK(SameTags(r, t));
    CHECK(has == expectCover);
    if (expectCover && c) CHECK(rc.data == c->data);
}

static void TestMp3(const std::wstring& dir) {
    Bytes audio;
    for (int i = 0; i < 6; i++) {
        Bytes fr = Rand(417, 10 + i);
        fr[0] = 0xFF; fr[1] = 0xFB; fr[2] = 0x90; fr[3] = 0x00;
        Append(audio, fr);
    }
    std::wstring p = dir + L"\\t.mp3";
    PutFile(p, audio);
    Cover big = TestCover(50000, 7);
    RoundTrip(p, FMT_MP3, SampleTags(1), COVER_KEEP, nullptr, false);       // no tag -> rewrite
    int64_t size1 = GetFile(p).size();
    RoundTrip(p, FMT_MP3, SampleTags(2), COVER_KEEP, nullptr, false);       // fits -> in place
    CHECK((int64_t)GetFile(p).size() == size1);
    RoundTrip(p, FMT_MP3, SampleTags(3), COVER_SET, &big, true);            // cover -> rewrite
    Tags partial = SampleTags(3);
    partial.v[F_TITLE] = L"Only title";
    std::wstring err;
    CHECK(WriteTags(p, FMT_MP3, partial, 1u << F_TITLE, COVER_KEEP, nullptr, err));
    Tags r; bool has; Cover rc;
    CHECK(ReadTags(p.c_str(), FMT_MP3, r, has, &rc) && SameTags(r, partial) && has && rc.data == big.data);
    RoundTrip(p, FMT_MP3, SampleTags(4), COVER_REMOVE, nullptr, false);     // remove -> in place (shrinks)
    Bytes now = GetFile(p);
    CHECK(Tail(now, audio.size()) == audio);
    FileH f; f.Open(p.c_str(), false);
    CHECK(Id3SizeAt(f) + audio.size() == now.size());
    // Empty value removes the frame.
    Tags e = SampleTags(4);
    e.v[F_ALBUMARTIST].clear();
    RoundTrip(p, FMT_MP3, e, COVER_KEEP, nullptr, false);
}

static void TestMp3V23(const std::wstring& dir) {
    // A hand-made v2.3 tag with UTF-16 text, TYER and an unknown frame that must survive.
    Bytes frames;
    auto frame = [&](const char* id, const Bytes& body) {
        Append(frames, id, 4); AppendBE32(frames, (uint32_t)body.size()); frames.push_back(0); frames.push_back(0); Append(frames, body);
    };
    Bytes t = { 1, 0xFF, 0xFE, 'H', 0, 'i', 0 };
    frame("TIT2", t);
    Bytes y = { 0, '1', '9', '9', '9' };
    frame("TYER", y);
    Bytes priv = { 'x', 0, 1, 2, 3 };
    frame("PRIV", priv);
    Bytes g = { 0, '(', '1', '7', ')' };
    frame("TCON", g);
    Bytes file = { 'I', 'D', '3', 3, 0, 0, 0, 0, 0, 0 };
    PutSyncSafe(&file[6], (uint32_t)frames.size() + 100);
    Append(file, frames);
    file.resize(file.size() + 100, 0);
    Bytes audio = Rand(2000, 3);
    audio[0] = 0xFF; audio[1] = 0xFB;
    Append(file, audio);
    std::wstring p = dir + L"\\v23.mp3";
    PutFile(p, file);
    Tags r; bool has;
    CHECK(ReadTags(p.c_str(), FMT_MP3, r, has, nullptr));
    CHECK(r.v[F_TITLE] == L"Hi" && r.v[F_YEAR] == L"1999");  // TCON (genre) is left alone: Pretz has no genre field
    r.v[F_ARTIST] = L"\x00C5sa";
    r.v[F_YEAR] = L"2001";
    std::wstring err;
    CHECK(WriteTags(p, FMT_MP3, r, (1u << F_ARTIST) | (1u << F_YEAR), COVER_KEEP, nullptr, err));
    Tags r2;
    CHECK(ReadTags(p.c_str(), FMT_MP3, r2, has, nullptr));
    CHECK(r2.v[F_TITLE] == L"Hi" && r2.v[F_ARTIST] == L"\x00C5sa" && r2.v[F_YEAR] == L"2001");
    Bytes now = GetFile(p);
    CHECK(now.size() == file.size());  // fitted in the padding
    CHECK(now[3] == 3);
    bool privKept = false, genreKept = false;
    for (size_t i = 0; i + 4 < now.size() - audio.size(); i++) {
        privKept = privKept || !memcmp(&now[i], "PRIV", 4);
        genreKept = genreKept || !memcmp(&now[i], "TCON", 4);
    }
    CHECK(privKept && genreKept);
    CHECK(Tail(now, audio.size()) == audio);
}

static void TestFlac(const std::wstring& dir) {
    Bytes si(34, 0);
    si[0] = 0x10; si[2] = 0x10;
    // 44100 Hz, 2 ch, 16 bit, 44100 samples
    uint64_t v = (uint64_t)44100 << 44 | (uint64_t)1 << 41 | (uint64_t)15 << 36 | 44100;
    PutBE64(&si[10], v);
    Bytes file = { 'f', 'L', 'a', 'C', 0x80, 0, 0, 34 };
    Append(file, si);
    Bytes audio = Rand(3000, 5);
    audio[0] = 0xFF; audio[1] = 0xF8;
    Append(file, audio);
    std::wstring p = dir + L"\\t.flac";
    PutFile(p, file);
    Cover big = TestCover(40000, 9);
    RoundTrip(p, FMT_FLAC, SampleTags(1), COVER_KEEP, nullptr, false);
    int64_t s1 = GetFile(p).size();
    RoundTrip(p, FMT_FLAC, SampleTags(2), COVER_KEEP, nullptr, false);
    CHECK((int64_t)GetFile(p).size() == s1);
    RoundTrip(p, FMT_FLAC, SampleTags(3), COVER_SET, &big, true);
    RoundTrip(p, FMT_FLAC, SampleTags(4), COVER_KEEP, nullptr, true);
    CHECK(Tail(GetFile(p), audio.size()) == audio);
    FileH f; f.Open(p.c_str(), false);
    FlacInfo fi;
    CHECK(ParseFlac(f, fi) && fi.audio + (int64_t)audio.size() == f.Size());
}

static Bytes TestPage(uint32_t serial, uint32_t seq, uint64_t gran, uint8_t flags, const Bytes& pkt) {
    Bytes out(27, 0);
    memcpy(&out[0], "OggS", 4);
    out[5] = flags;
    for (int i = 0; i < 8; i++) out[6 + i] = (uint8_t)(gran >> (8 * i));
    PutLE32(&out[14], serial);
    PutLE32(&out[18], seq);
    size_t n = pkt.size();
    Bytes lace;
    while (n >= 255) { lace.push_back(255); n -= 255; }
    lace.push_back((uint8_t)n);
    out[26] = (uint8_t)lace.size();
    Append(out, lace);
    Append(out, pkt);
    PutLE32(&out[22], OggCrc(out.data(), out.size()));
    return out;
}

static void CheckOggPages(const Bytes& b, uint32_t serial, std::vector<Bytes>& audioPkts) {
    size_t p = 0;
    uint32_t expect = 0;

    while (p + 27 <= b.size()) {
        CHECK(!memcmp(&b[p], "OggS", 4));
        uint8_t segs = b[p + 26];
        size_t bl = 0;
        for (int i = 0; i < segs; i++) bl += b[p + 27 + i];
        size_t pl = 27 + segs + bl;
        Bytes pg(b.begin() + p, b.begin() + p + pl);
        uint32_t crc = LE32(&pg[22]);
        PutLE32(&pg[22], 0);
        CHECK(OggCrc(pg.data(), pg.size()) == crc);
        CHECK(LE32(&pg[14]) == serial);
        CHECK(LE32(&pg[18]) == expect);
        expect++;
        uint64_t gran = 0;
        for (int i = 0; i < 8; i++) gran |= (uint64_t)pg[6 + i] << (8 * i);
        if (gran && gran != ~0ull) audioPkts.push_back(Bytes(pg.begin() + 27 + segs, pg.end()));
        p += pl;

    }
    CHECK(p == b.size());
}

static void TestOgg(const std::wstring& dir) {
    uint32_t serial = 0x1234abcd;
    Bytes head = { 'O', 'p', 'u', 's', 'H', 'e', 'a', 'd', 1, 2, 0x38, 1, 0x80, 0xBB, 0, 0, 0, 0, 0 };
    Bytes tags = { 'O', 'p', 'u', 's', 'T', 'a', 'g', 's' };
    VComments vc;
    vc.vendor = "test";
    vc.items.push_back("ENCODER=x");
    Append(tags, BuildVComments(vc));
    Bytes file = TestPage(serial, 0, 0, 2, head);
    Append(file, TestPage(serial, 1, 0, 0, tags));
    std::vector<Bytes> audio;
    for (int i = 0; i < 3; i++) {
        audio.push_back(Rand(300 + i * 50, 20 + i));
        Append(file, TestPage(serial, 2 + i, 960 * (i + 1), i == 2 ? 4 : 0, audio.back()));
    }
    std::wstring p = dir + L"\\t.opus";
    PutFile(p, file);
    Cover big = TestCover(120000, 11);  // spans several pages once base64'd
    RoundTrip(p, FMT_OGG, SampleTags(1), COVER_KEEP, nullptr, false);
    RoundTrip(p, FMT_OGG, SampleTags(2), COVER_SET, &big, true);
    RoundTrip(p, FMT_OGG, SampleTags(3), COVER_KEEP, nullptr, true);
    std::vector<Bytes> got;
    CheckOggPages(GetFile(p), serial, got);
    CHECK(got == audio);
    Tags r; bool has;
    ReadTags(p.c_str(), FMT_OGG, r, has, nullptr);
    FileH f; f.Open(p.c_str(), false);
    OggHeaders oh;
    CHECK(ParseOggHeaders(f, oh));
    VComments v2;
    CHECK(OggCommentsOf(oh, v2) && v2.vendor == "test");
    bool enc = false;
    for (auto& it : v2.items) enc = enc || it == "ENCODER=x";
    CHECK(enc);
    f.Close();
    RoundTrip(p, FMT_OGG, SampleTags(4), COVER_REMOVE, nullptr, false);
    got.clear();
    CheckOggPages(GetFile(p), serial, got);
    CHECK(got == audio);
}

static Bytes Box(const char* t, const Bytes& body) {
    Bytes b;
    AppendBE32(b, (uint32_t)body.size() + 8);
    Append(b, t, 4);
    Append(b, body);
    return b;
}

// moovFirst: ftyp moov mdat; else ftyp mdat moov. Chunk offsets point at two markers inside mdat.
static void TestMp4(const std::wstring& dir, bool moovFirst) {
    Bytes ftyp = Box("ftyp", Bytes({ 'M', '4', 'A', ' ', 0, 0, 0, 0, 'M', '4', 'A', ' ', 'i', 's', 'o', 'm' }));
    Bytes c1 = Rand(500, 31), c2 = Rand(700, 32);
    Bytes mdatBody = c1;
    Append(mdatBody, c2);
    Bytes mdat = Box("mdat", mdatBody);
    auto build = [&](uint32_t off1) {
        Bytes mvhd(100, 0);
        PutBE32(&mvhd[12], 1000); PutBE32(&mvhd[16], 1000); PutBE32(&mvhd[20], 0x10000); mvhd[24] = 1; PutBE32(&mvhd[96], 2);
        Bytes mdhd(24, 0);
        PutBE32(&mdhd[12], 44100); PutBE32(&mdhd[16], 44100);
        Bytes hdlr(25, 0);
        memcpy(&hdlr[8], "soun", 4);
        Bytes stco(16, 0);
        PutBE32(&stco[4], 2); PutBE32(&stco[8], off1); PutBE32(&stco[12], off1 + (uint32_t)c1.size());
        Bytes stbl = Box("stco", stco);
        Bytes minf = Box("stbl", stbl);
        Bytes mdia = Box("mdhd", mdhd);
        Append(mdia, Box("hdlr", hdlr));
        Append(mdia, Box("minf", minf));
        Bytes trak = Box("mdia", mdia);
        Bytes moovBody = Box("mvhd", mvhd);
        Append(moovBody, Box("trak", trak));
        return Box("moov", moovBody);
    };
    Bytes file = ftyp;
    if (moovFirst) {
        Bytes moov = build(0);
        uint32_t off = (uint32_t)(ftyp.size() + moov.size() + 8);
        Append(file, build(off));
        Append(file, mdat);
    } else {
        Append(file, mdat);
        Append(file, build((uint32_t)ftyp.size() + 8));
    }
    std::wstring p = dir + (moovFirst ? L"\\front.m4a" : L"\\back.m4a");
    PutFile(p, file);
    Cover big = TestCover(30000, 13);
    auto checkChunks = [&]() {
        FileH f;
        f.Open(p.c_str(), false);
        std::vector<Atom> top;
        CHECK(TopAtoms(f, top));
        const Atom* m = FindAtom(top, FCC('m', 'o', 'o', 'v'));
        CHECK(m != nullptr);
        if (!m) return;
        Bytes moov;
        f.Read(m->off, (size_t)m->size, moov);
        // find stco by scanning (it's unique in the test file)
        for (size_t i = 4; i + 12 < moov.size(); i++) {
            if (memcmp(&moov[i], "stco", 4)) continue;
            uint32_t o1 = BE32(&moov[i + 12]), o2 = BE32(&moov[i + 16]);
            Bytes a, b;
            CHECK(f.Read(o1, c1.size(), a) && a == c1);
            CHECK(f.Read(o2, c2.size(), b) && b == c2);
            return;
        }
        CHECK(!"stco not found");
    };
    Tags t1 = SampleTags(1);
    t1.v[F_TRACK] = L"3/12";
    RoundTrip(p, FMT_M4A, t1, COVER_KEEP, nullptr, false);
    checkChunks();
    RoundTrip(p, FMT_M4A, SampleTags(2), COVER_KEEP, nullptr, false);  // in place via free atom
    checkChunks();
    RoundTrip(p, FMT_M4A, SampleTags(3), COVER_SET, &big, true);
    checkChunks();
    RoundTrip(p, FMT_M4A, SampleTags(4), COVER_REMOVE, nullptr, false);
    checkChunks();
}

static void TestHelpers() {
    CHECK(CleanTitle(L"Song Name (Official Music Video)") == L"Song Name");
    CHECK(CleanTitle(L"Song Name [Lyrics] (HD)") == L"Song Name");
    CHECK(CleanTitle(L"Song (feat. X) (Official Audio)") == L"Song (feat. X)");
    CHECK(CleanTitle(L"Song (Remix)") == L"Song (Remix)");
    // the same recording under the labels a release adds; other versions stay apart
    CHECK(SameSongTitle(L"Waiting For You (Bonus Track)") == L"Waiting For You");
    CHECK(SameSongTitle(L"Song - Remastered 2011") == L"Song");
    CHECK(SameSongTitle(L"Song [2015 Remaster] (feat. X)") == L"Song (feat. X)");
    CHECK(SameSongTitle(L"Logan Hotel (Live)") == L"Logan Hotel (Live)");
    CHECK(SameSongTitle(L"Sportstar (Porches Remix)") == L"Sportstar (Porches Remix)");
    CHECK(CleanArtist(L"Weezer - Topic") == L"Weezer");
    CHECK(CleanArtist(L"TaylorSwiftVEVO") == L"TaylorSwift");
    CHECK(SongFileName(L"Race", L"Alex G") == L"Race - Alex G");
    CHECK(SongFileName(L"Race", L"") == L"Race");
    CHECK(StripDlMark(L"01 - Song [x] [pz-dQw4w9WgXcQ]") == L"01 - Song [x]");
    CHECK(StripDlMark(L"Song [Live]") == L"Song [Live]");
    CHECK((SplitLinks(L" a \r\n\r\nb\r\na\nyt\"search:x y\r\n") == std::vector<std::wstring>{ L"a", L"b", L"ytsearch:x y" }));
    CHECK(SplitLinks(L" \r\n").empty());
    CHECK((SplitLinks(L"https://youtu.be/ahttps://youtu.be/b http://c") == std::vector<std::wstring>{ L"https://youtu.be/a", L"https://youtu.be/b", L"http://c" }));
    CHECK(SplitLinks(L"https://web.archive.org/web/2020/https://x.com/?u=https://y").size() == 1);
    CHECK(StripDlMark(L"Song [pz-abc].temp") == L"Song [pz-abc].temp");
    CHECK(TitleFeats(L"Song (feat. B & C) [Live]") == L"B, C" && TitleFeats(L"Song (Live)").empty());
    CHECK(ArtistOfLink(L"https://music.youtube.com/channel/UCXQtyZ6gWbOYR5B8Sc2sr3g?si=x") == L"UCXQtyZ6gWbOYR5B8Sc2sr3g");
    CHECK(ArtistOfLink(L"music.youtube.com/@deftones/") == L"@deftones");
    CHECK(ArtistOfLink(L"https://www.youtube.com/channel/UCXQtyZ6gWbOYR5B8Sc2sr3g").empty());
    CHECK(ArtistOfLink(L"https://music.youtube.com/watch?v=UtUy3_0sj0o").empty());
    CHECK(ArtistOfLink(L"https://music.youtube.com/browse/MPREb_SatGUhK66Pb").empty());
    CHECK(SongFileName(L"Song (feat. B & C)", L"A") == L"Song - A ft. B, C");
    CHECK(SongFileName(L"Song [ft. B] (Remix)", L"A - Topic") == L"Song (Remix) - A ft. B");
    CHECK(SongFileName(L"Song", L"A feat. B") == L"Song - A ft. B");
    CHECK(SongFileName(L"Song (feat. B)", L"A, B, C") == L"Song - A ft. B, C");
    CHECK(SongFileName(L"Song", L"Simon & Garfunkel") == L"Song - Simon & Garfunkel");
    std::wstring l, r;
    CHECK(SplitArtistTitle(L"Alex G - Race", l, r) && l == L"Alex G" && r == L"Race");
    CHECK(!SplitArtistTitle(L"Song - Live at Reading", l, r));
    std::wstring s = L"07 - Crab";
    CHECK(StripTrackPrefix(s) == 7 && s == L"Crab");
    Track t;
    t.path = L"C:\\Music\\Alex G\\Race\\07 - Crab.mp3";
    CHECK(ParseName(L"%track% - %title%", t) && t.cur.v[F_TRACK] == L"7" && t.cur.v[F_TITLE] == L"Crab");
    CHECK(ParseName(L"%artist%\\%album%\\%track% - %title%", t) && t.cur.v[F_ARTIST] == L"Alex G" && t.cur.v[F_ALBUM] == L"Race");
    CHECK(!ParseName(L"%track%. %title%", t));
    t.cur.v[F_TITLE] = L"Time/Space?";
    CHECK(BuildName(L"%track% - %title%", t) == L"07 - Time\x29F8Space\xFF1F");
    Info in;
    const char* js = "{\"title\":\"A \\u00e9 \\ud83c\\udf35\",\"formats\":[{\"title\":\"no\"}],\"playlist_index\":3,\"x\":null}";
    const char* p = js;
    CHECK(JVal(p, js + strlen(js), 0, &in, nullptr));
    CHECK(IGet(in, "title") == L"A \x00E9 \xD83C\xDF35" && IGet(in, "playlist_index") == L"3" && in.size() == 2);
    CHECK(MbNorm(L"Don\x2019t Stop Me Now") == MbNorm(L"dont stop me now") && MbNorm(L"Beyonc\x00E9") == L"beyonce" &&
          MbNorm(L"Simon & Garfunkel") == MbNorm(L"Simon and Garfunkel"));
    CHECK(MbTitle(L"Get Lucky (feat. Pharrell Williams)") == L"Get Lucky");
    {
        JNode n;
        const char* g = "{\"runs\":[{\"text\":\"Alex G\",\"n\":11},{\"text\":\"Race\",\"n\":14}]}";
        const char* q = g;
        CHECK(JParse(q, g + strlen(g), n, 0) && JText(JGet(&JItems(JGet(&n, "runs"))[1], "text")) == "Race");
    }
    Bytes raw = Rand(1000, 1);
    CHECK(Base64Decode(Base64Encode(raw).c_str(), Base64Encode(raw).size()) == raw);
}

// Re-tags copies of real files listed (one per line) in PRETZ_TESTFILES and checks the audio after the tag is unchanged.
static void TestRealFiles(const std::wstring& dir) {
    wchar_t list[4096];
    if (!GetEnvironmentVariableW(L"PRETZ_TESTFILES", list, 4096)) return;
    std::wstring all = list;
    size_t s = 0;
    int k = 0;
    while (s < all.size()) {
        size_t e = all.find(L'|', s);
        if (e == std::wstring::npos) e = all.size();
        std::wstring src = all.substr(s, e - s);
        s = e + 1;
        if (src.empty()) continue;
        std::wstring p = dir + L"\\real" + std::to_wstring(k++) + ExtOf(src);
        CopyFileW(src.c_str(), p.c_str(), FALSE);
        Fmt fmt = FormatOf(p.c_str());
        Tags before; bool has; Cover cov;
        CHECK(ReadTags(p.c_str(), fmt, before, has, &cov));
        fprintf(g_log, "  real %ls: title='%ls' artist='%ls' cover=%d (%u bytes)\n", FileName(src).c_str(),
                before.v[F_TITLE].c_str(), before.v[F_ARTIST].c_str(), has, (unsigned)cov.data.size());
        Tags t = before;
        t.v[F_ALBUMARTIST] = L"Pretz Test \x00E9";
        t.v[F_TITLE] += L" (edited)";
        std::wstring err;
        CHECK(WriteTags(p, fmt, t, (1u << F_ALBUMARTIST) | (1u << F_TITLE), COVER_KEEP, nullptr, err));
        Tags after; Cover cov2;
        CHECK(ReadTags(p.c_str(), fmt, after, has, &cov2));
        CHECK(SameTags(after, t));
        CHECK(cov2.data == cov.data);
        if (fmt == FMT_MP3) {
            Bytes a = GetFile(src), b = GetFile(p);
            FileH fa, fb; fa.Open(src.c_str(), false); fb.Open(p.c_str(), false);
            uint32_t ta = Id3SizeAt(fa), tb = Id3SizeAt(fb);
            CHECK(a.size() - ta == b.size() - tb && !memcmp(&a[ta], &b[tb], a.size() - ta));
        }
    }
}

// Ctrl+Backspace on a real (hidden) edit control: text, selection -> what is left
static void TestDeleteWord() {
    HWND e = CreateWindowExW(0, L"EDIT", L"", ES_MULTILINE | ES_AUTOHSCROLL, 0, 0, 300, 60, nullptr, nullptr, g_inst, nullptr);
    CHECK(e);
    struct { const wchar_t* text; int a, b; const wchar_t* left; } c[] = {
        { L"daft punk", 9, 9, L"daft " }, { L"daft punk  ", 11, 11, L"daft " }, { L"daft punk", 7, 7, L"daft nk" },
        { L"daft", 0, 0, L"daft" }, { L"", 0, 0, L"" }, { L"don't", 5, 5, L"" }, { L"x a.b-c", 7, 7, L"x " }, { L"a (x)", 5, 5, L"a " },
        { L"sigur r\x00F3s", 9, 9, L"sigur " }, { L"daft punk", 1, 7, L"dnk" },
        { L"one\r\nhttps://a.b/c?d=e", 22, 22, L"one\r\n" }, { L"one\r\ntwo", 5, 5, L"onetwo" }, { L"one\r\n  ", 7, 7, L"one\r\n" },
    };
    for (auto& t : c) {
        SetWindowTextW(e, t.text);
        SendMessageW(e, EM_SETSEL, t.a, t.b);
        DeleteWord(e);
        wchar_t got[64] = {};
        GetWindowTextW(e, got, 64);
        CHECK(!wcscmp(got, t.left));
    }
    DestroyWindow(e);
}

static int SelfTest() {
    wchar_t keep[MAX_PATH] = {};
    std::wstring dir;
    if (GetEnvironmentVariableW(L"PRETZ_TESTDIR", keep, MAX_PATH)) dir = keep;
    else dir = InfoDir() + L"\\selftest";
    CreateDirectoryW(dir.c_str(), nullptr);
    g_log = _wfopen((dir + L"\\log.txt").c_str(), L"w");
    if (!g_log) g_log = stderr;
    TestHelpers();
    TestDeleteWord();
    TestMp3(dir);
    TestMp3V23(dir);
    TestFlac(dir);
    TestOgg(dir);
    TestMp4(dir, true);
    TestMp4(dir, false);
    TestRealFiles(dir);
    fprintf(g_log, "%d failure(s)\n", g_fails);
    fclose(g_log);
    return g_fails;
}
