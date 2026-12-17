/* HTTP/2 client framing (RFC 9113) and HPACK (RFC 7541): see h2.h. */
#include "h2.h"

#include <string.h>

/* ---- Constants ---- */

#define PREFACE "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n"
#define FRAME_MAX 16384u          /* our SETTINGS_MAX_FRAME_SIZE (the default) */
#define WINDOW_MAX 0x7fffffffu    /* the largest flow-control window */
#define DEFAULT_WINDOW 65535u
#define HPACK_TABLE 4096u         /* our SETTINGS_HEADER_TABLE_SIZE (the default) */
#define HPACK_ENTRIES (HPACK_TABLE / 32)

enum {
    F_DATA = 0x0,
    F_HEADERS = 0x1,
    F_PRIORITY = 0x2,
    F_RST_STREAM = 0x3,
    F_SETTINGS = 0x4,
    F_PUSH_PROMISE = 0x5,
    F_PING = 0x6,
    F_GOAWAY = 0x7,
    F_WINDOW_UPDATE = 0x8,
    F_CONTINUATION = 0x9
};

enum { FL_END_STREAM = 0x1, FL_ACK = 0x1, FL_END_HEADERS = 0x4, FL_PADDED = 0x8, FL_PRIORITY = 0x20 };

enum {
    E_NO_ERROR = 0x0,
    E_PROTOCOL = 0x1,
    E_INTERNAL = 0x2,
    E_FLOW_CONTROL = 0x3,
    E_FRAME_SIZE = 0x6,
    E_REFUSED_STREAM = 0x7,
    E_CANCEL = 0x8,
    E_COMPRESSION = 0x9,
    E_ENHANCE_YOUR_CALM = 0xb
};

/* ---- HPACK static table (RFC 7541 appendix A) ---- */

static const char *const hp_static[62][2] = {
    {"", ""},
    {":authority", ""},
    {":method", "GET"},
    {":method", "POST"},
    {":path", "/"},
    {":path", "/index.html"},
    {":scheme", "http"},
    {":scheme", "https"},
    {":status", "200"},
    {":status", "204"},
    {":status", "206"},
    {":status", "304"},
    {":status", "400"},
    {":status", "404"},
    {":status", "500"},
    {"accept-charset", ""},
    {"accept-encoding", "gzip, deflate"},
    {"accept-language", ""},
    {"accept-ranges", ""},
    {"accept", ""},
    {"access-control-allow-origin", ""},
    {"age", ""},
    {"allow", ""},
    {"authorization", ""},
    {"cache-control", ""},
    {"content-disposition", ""},
    {"content-encoding", ""},
    {"content-language", ""},
    {"content-length", ""},
    {"content-location", ""},
    {"content-range", ""},
    {"content-type", ""},
    {"cookie", ""},
    {"date", ""},
    {"etag", ""},
    {"expect", ""},
    {"expires", ""},
    {"from", ""},
    {"host", ""},
    {"if-match", ""},
    {"if-modified-since", ""},
    {"if-none-match", ""},
    {"if-range", ""},
    {"if-unmodified-since", ""},
    {"last-modified", ""},
    {"link", ""},
    {"location", ""},
    {"max-forwards", ""},
    {"proxy-authenticate", ""},
    {"proxy-authorization", ""},
    {"range", ""},
    {"referer", ""},
    {"refresh", ""},
    {"retry-after", ""},
    {"server", ""},
    {"set-cookie", ""},
    {"strict-transport-security", ""},
    {"transfer-encoding", ""},
    {"user-agent", ""},
    {"vary", ""},
    {"via", ""},
    {"www-authenticate", ""},
};

/* ---- HPACK Huffman code (RFC 7541 appendix B): code and length of each
 * symbol, 256 being EOS. The code is canonical: within a length, codes
 * are consecutive in symbol order, which the decoder relies on (and
 * tests/net/test_h2.c checks). */

static const uint32_t hp_code[257] = {
    0x1ff8,    0x7fffd8,  0xfffffe2, 0xfffffe3, 0xfffffe4, 0xfffffe5, 0xfffffe6, 0xfffffe7, 0xfffffe8, 0xffffea,
    0x3ffffffc, 0xfffffe9, 0xfffffea, 0x3ffffffd, 0xfffffeb, 0xfffffec, 0xfffffed, 0xfffffee, 0xfffffef, 0xffffff0,
    0xffffff1, 0xffffff2, 0x3ffffffe, 0xffffff3, 0xffffff4, 0xffffff5, 0xffffff6, 0xffffff7, 0xffffff8, 0xffffff9,
    0xffffffa, 0xffffffb, 0x14,      0x3f8,     0x3f9,     0xffa,     0x1ff9,    0x15,      0xf8,      0x7fa,
    0x3fa,     0x3fb,     0xf9,      0x7fb,     0xfa,      0x16,      0x17,      0x18,      0x0,       0x1,
    0x2,       0x19,      0x1a,      0x1b,      0x1c,      0x1d,      0x1e,      0x1f,      0x5c,      0xfb,
    0x7ffc,    0x20,      0xffb,     0x3fc,     0x1ffa,    0x21,      0x5d,      0x5e,      0x5f,      0x60,
    0x61,      0x62,      0x63,      0x64,      0x65,      0x66,      0x67,      0x68,      0x69,      0x6a,
    0x6b,      0x6c,      0x6d,      0x6e,      0x6f,      0x70,      0x71,      0x72,      0xfc,      0x73,
    0xfd,      0x1ffb,    0x7fff0,   0x1ffc,    0x3ffc,    0x22,      0x7ffd,    0x3,       0x23,      0x4,
    0x24,      0x5,       0x25,      0x26,      0x27,      0x6,       0x74,      0x75,      0x28,      0x29,
    0x2a,      0x7,       0x2b,      0x76,      0x2c,      0x8,       0x9,       0x2d,      0x77,      0x78,
    0x79,      0x7a,      0x7b,      0x7ffe,    0x7fc,     0x3ffd,    0x1ffd,    0xffffffc, 0xfffe6,   0x3fffd2,
    0xfffe7,   0xfffe8,   0x3fffd3,  0x3fffd4,  0x3fffd5,  0x7fffd9,  0x3fffd6,  0x7fffda,  0x7fffdb,  0x7fffdc,
    0x7fffdd,  0x7fffde,  0xffffeb,  0x7fffdf,  0xffffec,  0xffffed,  0x3fffd7,  0x7fffe0,  0xffffee,  0x7fffe1,
    0x7fffe2,  0x7fffe3,  0x7fffe4,  0x1fffdc,  0x3fffd8,  0x7fffe5,  0x3fffd9,  0x7fffe6,  0x7fffe7,  0xffffef,
    0x3fffda,  0x1fffdd,  0xfffe9,   0x3fffdb,  0x3fffdc,  0x7fffe8,  0x7fffe9,  0x1fffde,  0x7fffea,  0x3fffdd,
    0x3fffde,  0xfffff0,  0x1fffdf,  0x3fffdf,  0x7fffeb,  0x7fffec,  0x1fffe0,  0x1fffe1,  0x3fffe0,  0x1fffe2,
    0x7fffed,  0x3fffe1,  0x7fffee,  0x7fffef,  0xfffea,   0x3fffe2,  0x3fffe3,  0x3fffe4,  0x7ffff0,  0x3fffe5,
    0x3fffe6,  0x7ffff1,  0x3ffffe0, 0x3ffffe1, 0xfffeb,   0x7fff1,   0x3fffe7,  0x7ffff2,  0x3fffe8,  0x1ffffec,
    0x3ffffe2, 0x3ffffe3, 0x3ffffe4, 0x7ffffde, 0x7ffffdf, 0x3ffffe5, 0xfffff1,  0x1ffffed, 0x7fff2,   0x1fffe3,
    0x3ffffe6, 0x7ffffe0, 0x7ffffe1, 0x3ffffe7, 0x7ffffe2, 0xfffff2,  0x1fffe4,  0x1fffe5,  0x3ffffe8, 0x3ffffe9,
    0xffffffd, 0x7ffffe3, 0x7ffffe4, 0x7ffffe5, 0xfffec,   0xfffff3,  0xfffed,   0x1fffe6,  0x3fffe9,  0x1fffe7,
    0x1fffe8,  0x7ffff3,  0x3fffea,  0x3fffeb,  0x1ffffee, 0x1ffffef, 0xfffff4,  0xfffff5,  0x3ffffea, 0x7ffff4,
    0x3ffffeb, 0x7ffffe6, 0x3ffffec, 0x3ffffed, 0x7ffffe7, 0x7ffffe8, 0x7ffffe9, 0x7ffffea, 0x7ffffeb, 0xffffffe,
    0x7ffffec, 0x7ffffed, 0x7ffffee, 0x7ffffef, 0x7fffff0, 0x3ffffee, 0x3fffffff,
};

static const uint8_t hp_len[257] = {
    13, 23, 28, 28, 28, 28, 28, 28, 28, 24, 30, 28, 28, 30, 28, 28, 28, 28, 28, 28, 28, 28, 30, 28, 28, 28,
    28, 28, 28, 28, 28, 28, 6,  10, 10, 12, 13, 6,  8,  11, 10, 10, 8,  11, 8,  6,  6,  6,  5,  5,  5,  6,
    6,  6,  6,  6,  6,  6,  7,  8,  15, 6,  12, 10, 13, 6,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  7,
    7,  7,  7,  7,  7,  7,  7,  7,  7,  7,  8,  7,  8,  13, 19, 13, 14, 6,  15, 5,  6,  5,  6,  5,  6,  6,
    6,  5,  7,  7,  6,  6,  6,  5,  6,  7,  6,  5,  5,  6,  7,  7,  7,  7,  7,  15, 11, 14, 13, 28, 20, 22,
    20, 20, 22, 22, 22, 23, 22, 23, 23, 23, 23, 23, 24, 23, 24, 24, 22, 23, 24, 23, 23, 23, 23, 21, 22, 23,
    22, 23, 23, 24, 22, 21, 20, 22, 22, 23, 23, 21, 23, 22, 22, 24, 21, 22, 23, 23, 21, 21, 22, 21, 23, 22,
    23, 23, 20, 22, 22, 22, 23, 22, 22, 23, 26, 26, 20, 19, 22, 23, 22, 25, 26, 26, 26, 27, 27, 26, 24, 25,
    19, 21, 26, 27, 27, 26, 27, 24, 21, 21, 26, 26, 28, 27, 27, 27, 20, 24, 20, 21, 22, 21, 21, 23, 22, 22,
    25, 25, 24, 24, 26, 23, 26, 27, 26, 26, 27, 27, 27, 27, 27, 28, 27, 27, 27, 27, 27, 26, 30,
};

/* Canonical decoding tables, made on first use: for each code length,
 * the first code, how many codes have it, and where its symbols start in
 * hp_sym (symbols ordered by length, then code). */
static uint16_t hp_sym[257];
static uint32_t hp_first[31];
static uint16_t hp_count[31], hp_start[31];
static bool hp_ready;

static void hp_tables(void)
{
    if (hp_ready)
        return;
    size_t n = 0;
    for (int l = 1; l <= 30; l++) {
        hp_start[l] = (uint16_t)n;
        hp_count[l] = 0;
        hp_first[l] = 0;
        /* The symbols of this length, by code. */
        for (;;) {
            int best = -1;
            for (int s = 0; s < 257; s++) {
                if (hp_len[s] != l)
                    continue;
                bool taken = false;
                for (size_t k = hp_start[l]; k < n; k++)
                    if (hp_sym[k] == s)
                        taken = true;
                if (!taken && (best < 0 || hp_code[s] < hp_code[best]))
                    best = s;
            }
            if (best < 0)
                break;
            if (!hp_count[l])
                hp_first[l] = hp_code[best];
            hp_sym[n++] = (uint16_t)best;
            hp_count[l]++;
        }
    }
    hp_ready = true;
}

bool au_hpack_huffman_decode(const uint8_t *p, size_t len, AuBuf *out)
{
    hp_tables();
    uint32_t code = 0;
    int bits = 0; /* bits in code since the last symbol */
    bool all_ones = true;
    for (size_t i = 0; i < len; i++) {
        for (int b = 7; b >= 0; b--) {
            int bit = (p[i] >> b) & 1;
            code = (code << 1) | (uint32_t)bit;
            bits++;
            all_ones = all_ones && bit;
            if (bits > 30)
                return false;
            if (hp_count[bits] && code >= hp_first[bits] && code - hp_first[bits] < hp_count[bits]) {
                int sym = hp_sym[hp_start[bits] + (code - hp_first[bits])];
                if (sym == 256)
                    return false; /* EOS in a string */
                au_buf_putc(out, (char)sym);
                code = 0;
                bits = 0;
                all_ones = true;
            }
        }
    }
    /* Padding: fewer than 8 bits, all ones (a prefix of EOS). */
    return bits < 8 && all_ones;
}

void au_hpack_huffman_encode(const uint8_t *p, size_t len, AuBuf *out)
{
    uint64_t acc = 0;
    int bits = 0;
    for (size_t i = 0; i < len; i++) {
        acc = (acc << hp_len[p[i]]) | hp_code[p[i]];
        bits += hp_len[p[i]];
        while (bits >= 8) {
            bits -= 8;
            au_buf_putc(out, (char)(acc >> bits));
        }
        acc &= ((uint64_t)1 << bits) - 1;
    }
    if (bits)
        au_buf_putc(out, (char)((acc << (8 - bits)) | ((1u << (8 - bits)) - 1)));
}

/* ---- HPACK decoder ---- */

typedef struct HpEntry {
    char *s;     /* name, NUL, value, NUL */
    uint32_t nlen, vlen;
} HpEntry;

struct AuHpack {
    HpEntry e[HPACK_ENTRIES];
    int head, n;     /* e[head] is the newest */
    size_t size, max;
    AuBuf name, value;
};

AuHpack *au_hpack_new(void)
{
    AuHpack *d = au_calloc(sizeof *d);
    d->max = HPACK_TABLE;
    au_buf_init(&d->name);
    au_buf_init(&d->value);
    return d;
}

static void hp_evict_one(AuHpack *d)
{
    int i = (d->head + d->n - 1) % HPACK_ENTRIES;
    d->size -= d->e[i].nlen + d->e[i].vlen + 32;
    au_free(d->e[i].s);
    d->e[i].s = NULL;
    d->n--;
}

static void hp_fit(AuHpack *d, size_t room)
{
    while (d->n && d->size + room > d->max)
        hp_evict_one(d);
}

void au_hpack_free(AuHpack *d)
{
    if (!d)
        return;
    while (d->n)
        hp_evict_one(d);
    au_buf_free(&d->name);
    au_buf_free(&d->value);
    au_free(d);
}

size_t au_hpack_table_size(const AuHpack *d) { return d->size; }

static void hp_add(AuHpack *d, const char *name, size_t nlen, const char *value, size_t vlen)
{
    size_t esz = nlen + vlen + 32;
    /* Copied first: the name may be an entry the insertion evicts. */
    char *s = NULL;
    if (esz <= d->max) {
        s = au_alloc(nlen + vlen + 2);
        memcpy(s, name, nlen);
        s[nlen] = 0;
        memcpy(s + nlen + 1, value, vlen);
        s[nlen + 1 + vlen] = 0;
    }
    hp_fit(d, esz <= d->max ? esz : d->max + 1);
    if (!s)
        return; /* larger than the table: it is left empty */
    /* An entry is at least 32 bytes, so the table never holds more than
     * HPACK_ENTRIES of them. */
    d->head = (d->head + HPACK_ENTRIES - 1) % HPACK_ENTRIES;
    d->e[d->head].s = s;
    d->e[d->head].nlen = (uint32_t)nlen;
    d->e[d->head].vlen = (uint32_t)vlen;
    d->n++;
    d->size += esz;
}

/* Index 1..61 static, then the dynamic table, newest first. */
static bool hp_lookup(const AuHpack *d, uint32_t idx, const char **name, size_t *nlen, const char **value,
                      size_t *vlen)
{
    if (idx == 0)
        return false;
    if (idx <= 61) {
        *name = hp_static[idx][0];
        *nlen = strlen(*name);
        *value = hp_static[idx][1];
        *vlen = strlen(*value);
        return true;
    }
    idx -= 62;
    if (idx >= (uint32_t)d->n)
        return false;
    const HpEntry *e = &d->e[(d->head + (int)idx) % HPACK_ENTRIES];
    *name = e->s;
    *nlen = e->nlen;
    *value = e->s + e->nlen + 1;
    *vlen = e->vlen;
    return true;
}

/* An integer with an N-bit prefix (RFC 7541 section 5.1), at most 2^28
 * and some: more continuation bytes are an error. */
static bool hp_int(const uint8_t *p, size_t len, size_t *pos, int prefix, uint32_t *out)
{
    if (*pos >= len)
        return false;
    uint32_t max = (1u << prefix) - 1;
    uint32_t v = p[(*pos)++] & max;
    if (v == max) {
        for (int shift = 0;; shift += 7) {
            if (*pos >= len || shift > 21)
                return false;
            uint8_t b = p[(*pos)++];
            v += (uint32_t)(b & 0x7f) << shift;
            if (!(b & 0x80))
                break;
        }
    }
    *out = v;
    return true;
}

static bool hp_string(const uint8_t *p, size_t len, size_t *pos, AuBuf *out)
{
    au_buf_clear(out);
    if (*pos >= len)
        return false;
    bool huff = (p[*pos] & 0x80) != 0;
    uint32_t n;
    if (!hp_int(p, len, pos, 7, &n) || n > len - *pos)
        return false;
    if (huff) {
        if (!au_hpack_huffman_decode(p + *pos, n, out))
            return false;
    } else {
        au_buf_append(out, p + *pos, n);
    }
    *pos += n;
    return true;
}

bool au_hpack_decode(AuHpack *d, const uint8_t *p, size_t len, AuHeaders *out, size_t max_bytes, size_t max_fields,
                     bool *too_large, bool *nul)
{
    size_t pos = 0, bytes = 0, fields = 0;
    bool any_field = false;
    *too_large = false;
    *nul = false;
    while (pos < len) {
        uint8_t b = p[pos];
        const char *name, *value;
        size_t nlen, vlen;
        if ((b & 0xe0) == 0x20) {
            /* Dynamic table size update: only before the block's fields. */
            uint32_t sz;
            if (any_field || !hp_int(p, len, &pos, 5, &sz) || sz > HPACK_TABLE)
                return false;
            d->max = sz;
            hp_fit(d, 0);
            continue;
        }
        any_field = true;
        if (b & 0x80) {
            uint32_t idx;
            if (!hp_int(p, len, &pos, 7, &idx) || !hp_lookup(d, idx, &name, &nlen, &value, &vlen))
                return false;
        } else {
            bool incremental = (b & 0xc0) == 0x40;
            uint32_t idx;
            if (!hp_int(p, len, &pos, incremental ? 6 : 4, &idx))
                return false;
            if (idx) {
                const char *v0;
                size_t v0len;
                if (!hp_lookup(d, idx, &name, &nlen, &v0, &v0len))
                    return false;
                au_buf_clear(&d->name);
                au_buf_append(&d->name, name, nlen);
            } else if (!hp_string(p, len, &pos, &d->name)) {
                return false;
            }
            if (!hp_string(p, len, &pos, &d->value))
                return false;
            name = au_buf_cstr(&d->name);
            nlen = d->name.len;
            value = au_buf_cstr(&d->value);
            vlen = d->value.len;
            if (incremental)
                hp_add(d, name, nlen, value, vlen);
        }
        /* A NUL would cut the C strings short: such a field is dropped
         * and reported. */
        if (memchr(name, 0, nlen) || memchr(value, 0, vlen)) {
            *nul = true;
            continue;
        }
        /* Kept while under the limits; the rest is still decoded, for the
         * table's sake, but dropped. */
        size_t sz = nlen + vlen + 32;
        if (*too_large || fields >= max_fields || sz > max_bytes - bytes) {
            *too_large = true;
            continue;
        }
        bytes += sz;
        fields++;
        au_headers_addn(out, name, nlen, value, vlen);
    }
    return true;
}

/* ---- Connection and streams ---- */

struct AuH2Stream {
    AuH2Stream *next;
    uint32_t id;
    int64_t send_win, recv_win;
    uint32_t unacked;      /* received bytes handed out but not yet given back */
    bool head_request;
    bool end_sent, end_recv;
    bool head_done, head_reported, end_reported;
    bool failed, retryable;
    int status, interim;
    AuHeaders headers;
    AuBuf body;
    size_t body_off;
    int64_t content_length, data_received;
    const char *error;
};

struct AuH2 {
    AuH2Stream *streams;
    int nstreams;
    uint32_t next_id;       /* the next stream to open */
    int64_t send_win, recv_win;
    uint32_t unacked;
    int64_t peer_init_win;
    uint32_t peer_max_frame, peer_max_streams;
    AuHpack *dec;
    AuBuf block;            /* a header block being collected */
    uint32_t block_stream;
    bool block_open, block_end_stream;
    bool got_settings, dead, closing;
    const char *err;
};

static void put24(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 16);
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)v;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get24(const uint8_t *p) { return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2]; }

static uint32_t get32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static void frame(AuBuf *out, uint8_t type, uint8_t flags, uint32_t sid, const void *payload, size_t len)
{
    uint8_t h[9];
    put24(h, (uint32_t)len);
    h[3] = type;
    h[4] = flags;
    put32(h + 5, sid & 0x7fffffffu);
    au_buf_append(out, h, 9);
    if (len)
        au_buf_append(out, payload, len);
}

static void frame_u32(AuBuf *out, uint8_t type, uint32_t sid, uint32_t v)
{
    uint8_t p[4];
    put32(p, v);
    frame(out, type, 0, sid, p, 4);
}

AuH2 *au_h2_new(AuBuf *out)
{
    AuH2 *h = au_calloc(sizeof *h);
    h->next_id = 1;
    h->send_win = DEFAULT_WINDOW;
    h->recv_win = AU_H2_CONN_WINDOW;
    h->peer_init_win = DEFAULT_WINDOW;
    h->peer_max_frame = FRAME_MAX;
    h->peer_max_streams = 100; /* unlimited until the server says; a sane cap */
    h->dec = au_hpack_new();
    au_buf_init(&h->block);
    au_buf_append(out, PREFACE, sizeof PREFACE - 1);
    /* ENABLE_PUSH 0, INITIAL_WINDOW_SIZE, MAX_HEADER_LIST_SIZE. */
    uint8_t s[18];
    s[0] = 0;
    s[1] = 2;
    put32(s + 2, 0);
    s[6] = 0;
    s[7] = 4;
    put32(s + 8, AU_H2_STREAM_WINDOW);
    s[12] = 0;
    s[13] = 6;
    put32(s + 14, AU_HTTP_MAX_HEADER_BYTES);
    frame(out, F_SETTINGS, 0, 0, s, sizeof s);
    frame_u32(out, F_WINDOW_UPDATE, 0, AU_H2_CONN_WINDOW - DEFAULT_WINDOW);
    return h;
}

static void stream_free(AuH2Stream *s)
{
    au_headers_free(&s->headers);
    au_buf_free(&s->body);
    au_free(s);
}

void au_h2_free(AuH2 *h)
{
    if (!h)
        return;
    while (h->streams) {
        AuH2Stream *s = h->streams;
        h->streams = s->next;
        stream_free(s);
    }
    au_hpack_free(h->dec);
    au_buf_free(&h->block);
    au_free(h);
}

bool au_h2_dead(const AuH2 *h) { return h->dead; }
bool au_h2_closing(const AuH2 *h) { return h->closing; }
const char *au_h2_error(const AuH2 *h) { return h->err ? h->err : ""; }
int au_h2_streams(const AuH2 *h) { return h->nstreams; }

bool au_h2_can_open(const AuH2 *h)
{
    return !h->dead && !h->closing && h->nstreams < AU_H2_MAX_STREAMS && (uint32_t)h->nstreams < h->peer_max_streams &&
           h->next_id <= 0x7fffffffu;
}

static AuH2Stream *find(AuH2 *h, uint32_t id)
{
    for (AuH2Stream *s = h->streams; s; s = s->next)
        if (s->id == id)
            return s;
    return NULL;
}

/* A stream this client never opened: even (the server's), or not yet
 * opened. */
static bool idle_stream(const AuH2 *h, uint32_t id) { return !(id & 1) || id >= h->next_id; }

static void stream_fail(AuH2Stream *s, const char *why, bool retryable)
{
    if (s->failed)
        return;
    s->failed = true;
    s->retryable = retryable;
    s->error = why;
}

static void conn_error(AuH2 *h, uint32_t code, const char *why, AuBuf *out)
{
    if (h->dead)
        return;
    h->dead = true;
    h->err = why;
    uint8_t p[8];
    put32(p, 0); /* no stream of the server's was processed */
    put32(p + 4, code);
    frame(out, F_GOAWAY, 0, 0, p, 8);
    for (AuH2Stream *s = h->streams; s; s = s->next)
        stream_fail(s, why, false);
}

/* A stream error: the stream is reset, the connection goes on. */
static void stream_error(AuH2Stream *s, uint32_t code, const char *why, AuBuf *out)
{
    if (s->failed)
        return;
    stream_fail(s, why, false);
    frame_u32(out, F_RST_STREAM, s->id, code);
}

/* Gives received bytes back to the connection's window, in batches. */
static void conn_release(AuH2 *h, uint32_t n, AuBuf *out)
{
    h->unacked += n;
    if (h->unacked >= AU_H2_CONN_WINDOW / 2 && !h->dead) {
        frame_u32(out, F_WINDOW_UPDATE, 0, h->unacked);
        h->recv_win += h->unacked;
        h->unacked = 0;
    }
}

static void stream_release(AuH2 *h, AuH2Stream *s, uint32_t n, AuBuf *out)
{
    conn_release(h, n, out);
    s->unacked += n;
    if (s->unacked >= AU_H2_STREAM_WINDOW / 2 && !s->end_recv && !s->failed && !h->dead) {
        frame_u32(out, F_WINDOW_UPDATE, s->id, s->unacked);
        s->recv_win += s->unacked;
        s->unacked = 0;
    }
}

static bool parse_length(const char *v, int64_t *out)
{
    int64_t n = 0;
    if (!*v)
        return false;
    for (; *v; v++) {
        if (*v < '0' || *v > '9' || n > (INT64_MAX - 9) / 10)
            return false;
        n = n * 10 + (*v - '0');
    }
    *out = n;
    return true;
}

/* A response's or trailers' fields (RFC 9113 section 8.2): lowercase
 * names, no connection-specific fields, no CR, LF or NUL in values, and
 * pseudo-fields (only :status, once, and not in trailers) before the
 * rest. Moves the regular fields into s->headers for a final head. */
static bool check_fields(AuH2Stream *s, AuHeaders *f, bool trailers, int *status)
{
    static const char *const banned[] = {"connection", "keep-alive", "proxy-connection", "transfer-encoding",
                                         "upgrade"};
    bool regular = false;
    *status = -1;
    for (size_t i = 0; i < f->n; i++) {
        const char *n = f->items[i].name, *v = f->items[i].value;
        if (n[0] == ':') {
            if (trailers || regular || strcmp(n, ":status") || *status >= 0)
                return false;
            if (strlen(v) != 3 || v[0] < '1' || v[0] > '5' || v[1] < '0' || v[1] > '9' || v[2] < '0' || v[2] > '9')
                return false;
            *status = (v[0] - '0') * 100 + (v[1] - '0') * 10 + (v[2] - '0');
            continue;
        }
        regular = true;
        if (!*n)
            return false;
        for (const char *p = n; *p; p++)
            if (!au_http_is_tchar((unsigned char)*p) || (*p >= 'A' && *p <= 'Z'))
                return false;
        for (size_t k = 0; k < sizeof banned / sizeof banned[0]; k++)
            if (!strcmp(n, banned[k]))
                return false;
        for (const char *p = v; *p; p++)
            if (*p == '\r' || *p == '\n')
                return false;
    }
    if (!trailers && *status < 0)
        return false;
    (void)s;
    return true;
}

static void head_done(AuH2Stream *s, AuHeaders *f, bool end_stream, bool too_large, bool nul, AuBuf *out)
{
    if (too_large) {
        stream_error(s, E_CANCEL, "response head too large", out);
        return;
    }
    if (nul) {
        stream_error(s, E_PROTOCOL, "NUL in a header field", out);
        return;
    }
    int status;
    if (s->head_done) {
        /* Trailers: they end the stream and are dropped. */
        if (!end_stream || !check_fields(s, f, true, &status)) {
            stream_error(s, E_PROTOCOL, "malformed trailers", out);
            return;
        }
        s->end_recv = true;
    } else {
        if (!check_fields(s, f, false, &status) || status == 101) {
            stream_error(s, E_PROTOCOL, "malformed response head", out);
            return;
        }
        if (status < 200) {
            if (end_stream || ++s->interim > AU_HTTP_MAX_INTERIM)
                stream_error(s, E_PROTOCOL, "too many interim responses", out);
            return;
        }
        s->status = status;
        /* Content-Length, all values the same (RFC 9110 section 8.6). */
        s->content_length = -1;
        for (size_t i = 0; i < f->n; i++) {
            if (strcmp(f->items[i].name, "content-length"))
                continue;
            int64_t n;
            if (!parse_length(f->items[i].value, &n) || (s->content_length >= 0 && n != s->content_length)) {
                stream_error(s, E_PROTOCOL, "bad content-length", out);
                return;
            }
            s->content_length = n;
        }
        if (s->head_request || status == 204 || status == 304)
            s->content_length = -1; /* no body, whatever it says */
        for (size_t i = 0; i < f->n; i++)
            if (f->items[i].name[0] != ':')
                au_headers_add(&s->headers, f->items[i].name, f->items[i].value);
        s->head_done = true;
        if (end_stream)
            s->end_recv = true;
    }
    if (s->end_recv && s->content_length >= 0 && s->data_received != s->content_length)
        stream_error(s, E_PROTOCOL, "body shorter than its content-length", out);
}

/* A complete header block (HEADERS and any CONTINUATION). It is always
 * decoded, for the HPACK table, even for a stream that is gone. */
static void block_done(AuH2 *h, AuBuf *out)
{
    AuHeaders f;
    au_headers_init(&f);
    bool too_large, nul;
    if (!au_hpack_decode(h->dec, (const uint8_t *)h->block.data, h->block.len, &f, AU_HTTP_MAX_HEADER_BYTES,
                         AU_HTTP_MAX_HEADERS, &too_large, &nul)) {
        au_headers_free(&f);
        conn_error(h, E_COMPRESSION, "HPACK error", out);
        return;
    }
    AuH2Stream *s = find(h, h->block_stream);
    if (s && !s->failed) {
        if (s->end_recv)
            stream_error(s, E_PROTOCOL, "header block after the end", out);
        else
            head_done(s, &f, h->block_end_stream, too_large, nul, out);
    }
    au_headers_free(&f);
    au_buf_clear(&h->block);
    h->block_open = false;
}

static void block_add(AuH2 *h, const uint8_t *p, size_t n, bool end, AuBuf *out)
{
    if (n > AU_HTTP_MAX_HEADER_BYTES - h->block.len) {
        conn_error(h, E_ENHANCE_YOUR_CALM, "response head too large", out);
        return;
    }
    au_buf_append(&h->block, p, n);
    if (end)
        block_done(h, out);
}

static void on_data(AuH2 *h, uint32_t sid, uint8_t flags, const uint8_t *p, uint32_t len, AuBuf *out)
{
    if (sid == 0) {
        conn_error(h, E_PROTOCOL, "DATA on stream 0", out);
        return;
    }
    if (len > h->recv_win) {
        conn_error(h, E_FLOW_CONTROL, "connection window exceeded", out);
        return;
    }
    h->recv_win -= len;
    AuH2Stream *s = find(h, sid);
    if (!s) {
        if (idle_stream(h, sid))
            conn_error(h, E_PROTOCOL, "DATA on an idle stream", out);
        else
            conn_release(h, len, out); /* a stream closed here: only the connection's window */
        return;
    }
    uint32_t off = 0, pad = 0;
    if (flags & FL_PADDED) {
        if (len < 1 || p[0] >= len) {
            conn_error(h, E_PROTOCOL, "bad padding", out);
            return;
        }
        pad = p[0];
        off = 1;
    }
    if (s->failed) {
        conn_release(h, len, out);
        return;
    }
    if (len > s->recv_win) {
        conn_release(h, len, out);
        stream_error(s, E_FLOW_CONTROL, "stream window exceeded", out);
        return;
    }
    s->recv_win -= len;
    uint32_t n = len - off - pad;
    if (!s->head_done || s->end_recv) {
        conn_release(h, len, out);
        stream_error(s, E_PROTOCOL, "DATA out of order", out);
        return;
    }
    au_buf_append(&s->body, p + off, n);
    s->data_received += n;
    stream_release(h, s, off + pad, out); /* the padding is never handed out */
    if (s->content_length >= 0 && s->data_received > s->content_length) {
        stream_error(s, E_PROTOCOL, "body longer than its content-length", out);
        return;
    }
    if (flags & FL_END_STREAM) {
        s->end_recv = true;
        if (s->content_length >= 0 && s->data_received != s->content_length)
            stream_error(s, E_PROTOCOL, "body shorter than its content-length", out);
    }
}

static void on_headers(AuH2 *h, uint32_t sid, uint8_t flags, const uint8_t *p, uint32_t len, AuBuf *out)
{
    if (sid == 0 || idle_stream(h, sid)) {
        conn_error(h, E_PROTOCOL, "HEADERS on a stream the client did not open", out);
        return;
    }
    uint32_t off = 0, pad = 0;
    if (flags & FL_PADDED) {
        if (len < 1) {
            conn_error(h, E_PROTOCOL, "bad padding", out);
            return;
        }
        pad = p[0];
        off = 1;
    }
    if (flags & FL_PRIORITY)
        off += 5;
    if (off > len || pad > len - off) {
        conn_error(h, E_PROTOCOL, "bad padding", out);
        return;
    }
    h->block_open = true;
    h->block_stream = sid;
    h->block_end_stream = (flags & FL_END_STREAM) != 0;
    au_buf_clear(&h->block);
    block_add(h, p + off, len - off - pad, (flags & FL_END_HEADERS) != 0, out);
}

static void on_settings(AuH2 *h, uint32_t sid, uint8_t flags, const uint8_t *p, uint32_t len, AuBuf *out)
{
    if (sid) {
        conn_error(h, E_PROTOCOL, "SETTINGS on a stream", out);
        return;
    }
    if (flags & FL_ACK) {
        if (len)
            conn_error(h, E_FRAME_SIZE, "SETTINGS acknowledgement with a payload", out);
        return;
    }
    if (len % 6) {
        conn_error(h, E_FRAME_SIZE, "SETTINGS of a bad length", out);
        return;
    }
    for (uint32_t i = 0; i < len; i += 6) {
        uint16_t id = (uint16_t)((p[i] << 8) | p[i + 1]);
        uint32_t v = get32(p + i + 2);
        switch (id) {
        case 0x2: /* ENABLE_PUSH: a server must not send 1 */
            if (v) {
                conn_error(h, E_PROTOCOL, "server enabled push", out);
                return;
            }
            break;
        case 0x3:
            h->peer_max_streams = v;
            break;
        case 0x4: {
            if (v > WINDOW_MAX) {
                conn_error(h, E_FLOW_CONTROL, "initial window too large", out);
                return;
            }
            int64_t delta = (int64_t)v - h->peer_init_win;
            for (AuH2Stream *s = h->streams; s; s = s->next) {
                s->send_win += delta;
                if (s->send_win > (int64_t)WINDOW_MAX) {
                    conn_error(h, E_FLOW_CONTROL, "stream window too large", out);
                    return;
                }
            }
            h->peer_init_win = v;
            break;
        }
        case 0x5:
            if (v < FRAME_MAX || v > 0xffffffu) {
                conn_error(h, E_PROTOCOL, "bad maximum frame size", out);
                return;
            }
            h->peer_max_frame = v;
            break;
        default:
            break; /* HEADER_TABLE_SIZE (no dynamic table is used to send), MAX_HEADER_LIST_SIZE, unknown */
        }
    }
    h->got_settings = true;
    frame(out, F_SETTINGS, FL_ACK, 0, NULL, 0);
}

static void on_rst(AuH2 *h, uint32_t sid, const uint8_t *p, uint32_t len, AuBuf *out)
{
    if (len != 4) {
        conn_error(h, E_FRAME_SIZE, "RST_STREAM of a bad length", out);
        return;
    }
    if (sid == 0 || idle_stream(h, sid)) {
        conn_error(h, E_PROTOCOL, "RST_STREAM on an idle stream", out);
        return;
    }
    AuH2Stream *s = find(h, sid);
    if (!s || s->failed)
        return;
    uint32_t code = get32(p);
    if (code == E_NO_ERROR && s->end_recv) {
        /* The response is complete; the server wants no more of the body. */
        s->end_sent = true;
        return;
    }
    stream_fail(s, code == E_REFUSED_STREAM ? "stream refused" : "stream reset by the server",
                code == E_REFUSED_STREAM);
}

static void on_goaway(AuH2 *h, uint32_t sid, const uint8_t *p, uint32_t len, AuBuf *out)
{
    if (sid) {
        conn_error(h, E_PROTOCOL, "GOAWAY on a stream", out);
        return;
    }
    if (len < 8) {
        conn_error(h, E_FRAME_SIZE, "GOAWAY too short", out);
        return;
    }
    uint32_t last = get32(p) & 0x7fffffffu;
    h->closing = true;
    /* Streams after the last one the server processed never ran. */
    for (AuH2Stream *s = h->streams; s; s = s->next)
        if (s->id > last)
            stream_fail(s, "connection closing", true);
}

static void on_window_update(AuH2 *h, uint32_t sid, const uint8_t *p, uint32_t len, AuBuf *out)
{
    if (len != 4) {
        conn_error(h, E_FRAME_SIZE, "WINDOW_UPDATE of a bad length", out);
        return;
    }
    uint32_t inc = get32(p) & 0x7fffffffu;
    if (sid == 0) {
        if (!inc) {
            conn_error(h, E_PROTOCOL, "WINDOW_UPDATE of 0", out);
            return;
        }
        h->send_win += inc;
        if (h->send_win > (int64_t)WINDOW_MAX)
            conn_error(h, E_FLOW_CONTROL, "connection window too large", out);
        return;
    }
    if (idle_stream(h, sid)) {
        conn_error(h, E_PROTOCOL, "WINDOW_UPDATE on an idle stream", out);
        return;
    }
    AuH2Stream *s = find(h, sid);
    if (!s || s->failed)
        return;
    if (!inc) {
        stream_error(s, E_PROTOCOL, "WINDOW_UPDATE of 0", out);
        return;
    }
    s->send_win += inc;
    if (s->send_win > (int64_t)WINDOW_MAX)
        stream_error(s, E_FLOW_CONTROL, "stream window too large", out);
}

bool au_h2_feed(AuH2 *h, const uint8_t *data, size_t len, size_t *used, AuBuf *out)
{
    size_t pos = 0;
    while (!h->dead && len - pos >= 9) {
        const uint8_t *f = data + pos;
        uint32_t flen = get24(f);
        uint8_t type = f[3], flags = f[4];
        uint32_t sid = get32(f + 5) & 0x7fffffffu;
        if (flen > FRAME_MAX) {
            conn_error(h, E_FRAME_SIZE, "frame too large", out);
            break;
        }
        if (len - pos - 9 < flen)
            break; /* the rest of the frame has not come */
        const uint8_t *p = f + 9;
        pos += 9 + (size_t)flen;
        if (!h->got_settings && type != F_SETTINGS) {
            conn_error(h, E_PROTOCOL, "the server did not start with SETTINGS", out);
            break;
        }
        if (h->block_open && (type != F_CONTINUATION || sid != h->block_stream)) {
            conn_error(h, E_PROTOCOL, "header block interrupted", out);
            break;
        }
        switch (type) {
        case F_DATA:
            on_data(h, sid, flags, p, flen, out);
            break;
        case F_HEADERS:
            on_headers(h, sid, flags, p, flen, out);
            break;
        case F_CONTINUATION:
            if (!h->block_open)
                conn_error(h, E_PROTOCOL, "CONTINUATION without HEADERS", out);
            else
                block_add(h, p, flen, (flags & FL_END_HEADERS) != 0, out);
            break;
        case F_PRIORITY:
            if (sid == 0)
                conn_error(h, E_PROTOCOL, "PRIORITY on stream 0", out);
            else if (flen != 5)
                conn_error(h, E_FRAME_SIZE, "PRIORITY of a bad length", out);
            break;
        case F_RST_STREAM:
            on_rst(h, sid, p, flen, out);
            break;
        case F_SETTINGS:
            on_settings(h, sid, flags, p, flen, out);
            break;
        case F_PUSH_PROMISE:
            conn_error(h, E_PROTOCOL, "PUSH_PROMISE with push disabled", out);
            break;
        case F_PING:
            if (sid)
                conn_error(h, E_PROTOCOL, "PING on a stream", out);
            else if (flen != 8)
                conn_error(h, E_FRAME_SIZE, "PING of a bad length", out);
            else if (!(flags & FL_ACK))
                frame(out, F_PING, FL_ACK, 0, p, 8);
            break;
        case F_GOAWAY:
            on_goaway(h, sid, p, flen, out);
            break;
        case F_WINDOW_UPDATE:
            on_window_update(h, sid, p, flen, out);
            break;
        default:
            break; /* unknown frame types are ignored */
        }
    }
    *used = h->dead ? len : pos;
    return !h->dead;
}

/* ---- Requests ---- */

static void hp_put_int(AuBuf *b, uint8_t first, int prefix, uint32_t v)
{
    uint32_t max = (1u << prefix) - 1;
    if (v < max) {
        au_buf_putc(b, (char)(first | v));
        return;
    }
    au_buf_putc(b, (char)(first | max));
    v -= max;
    while (v >= 128) {
        au_buf_putc(b, (char)((v & 0x7f) | 0x80));
        v >>= 7;
    }
    au_buf_putc(b, (char)v);
}

static void hp_put_str(AuBuf *b, const char *s, bool lower)
{
    size_t n = strlen(s);
    hp_put_int(b, 0x00, 7, (uint32_t)n);
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (lower && c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
        au_buf_putc(b, c);
    }
}

/* A field without indexing, its name from the static table. */
static void hp_put_indexed_name(AuBuf *b, uint32_t idx, const char *value)
{
    hp_put_int(b, 0x00, 4, idx);
    hp_put_str(b, value, false);
}

static bool forbidden_field(const char *n, const char *v)
{
    static const char *const banned[] = {"connection", "keep-alive", "proxy-connection", "transfer-encoding",
                                         "upgrade",    "host"};
    if (n[0] == ':')
        return true;
    for (size_t k = 0; k < sizeof banned / sizeof banned[0]; k++)
        if (au_ieq(n, strlen(n), banned[k], strlen(banned[k])))
            return true;
    return au_ieq(n, strlen(n), "te", 2) && !au_ieq(v, strlen(v), "trailers", 8);
}

AuH2Stream *au_h2_open(AuH2 *h, const char *method, const char *scheme, const char *authority, const char *path,
                       const AuHeaders *fields, bool end_stream, AuBuf *out)
{
    if (!au_h2_can_open(h))
        return NULL;
    AuH2Stream *s = au_calloc(sizeof *s);
    s->id = h->next_id;
    h->next_id += 2;
    s->send_win = h->peer_init_win;
    s->recv_win = AU_H2_STREAM_WINDOW;
    s->head_request = !strcmp(method, "HEAD");
    s->end_sent = end_stream;
    s->content_length = -1;
    au_headers_init(&s->headers);
    au_buf_init(&s->body);
    s->next = h->streams;
    h->streams = s;
    h->nstreams++;

    AuBuf b;
    au_buf_init(&b);
    if (!strcmp(method, "GET"))
        au_buf_putc(&b, (char)0x82);
    else if (!strcmp(method, "POST"))
        au_buf_putc(&b, (char)0x83);
    else
        hp_put_indexed_name(&b, 2, method);
    if (!strcmp(scheme, "https"))
        au_buf_putc(&b, (char)0x87);
    else
        au_buf_putc(&b, (char)0x86);
    hp_put_indexed_name(&b, 1, authority);
    if (!strcmp(path, "/"))
        au_buf_putc(&b, (char)0x84);
    else
        hp_put_indexed_name(&b, 4, path);
    for (size_t i = 0; fields && i < fields->n; i++) {
        const char *n = fields->items[i].name, *v = fields->items[i].value;
        if (forbidden_field(n, v))
            continue;
        /* Credentials are never indexed, by any intermediary either. */
        bool secret = au_ieq(n, strlen(n), "authorization", 13) || au_ieq(n, strlen(n), "cookie", 6) ||
                      au_ieq(n, strlen(n), "proxy-authorization", 19);
        au_buf_putc(&b, secret ? 0x10 : 0x00);
        hp_put_str(&b, n, true);
        hp_put_str(&b, v, false);
    }
    /* HEADERS, then CONTINUATION frames for a block over the frame size. */
    size_t pos = 0;
    bool first = true;
    do {
        size_t n = b.len - pos;
        if (n > h->peer_max_frame)
            n = h->peer_max_frame;
        bool last = pos + n == b.len;
        uint8_t flags = (uint8_t)(last ? FL_END_HEADERS : 0);
        if (first && end_stream)
            flags |= FL_END_STREAM;
        frame(out, first ? F_HEADERS : F_CONTINUATION, flags, s->id, b.data + pos, n);
        pos += n;
        first = false;
    } while (pos < b.len);
    au_buf_free(&b);
    return s;
}

size_t au_h2_send_room(const AuH2 *h, const AuH2Stream *s)
{
    if (h->dead || s->failed || s->end_sent)
        return 0;
    int64_t w = h->send_win < s->send_win ? h->send_win : s->send_win;
    return w > 0 ? (size_t)w : 0;
}

void au_h2_send(AuH2 *h, AuH2Stream *s, const uint8_t *data, size_t len, bool end, AuBuf *out)
{
    if (h->dead || s->failed || s->end_sent)
        return;
    size_t room = au_h2_send_room(h, s);
    if (len > room)
        len = room;
    size_t pos = 0;
    do {
        size_t n = len - pos;
        if (n > h->peer_max_frame)
            n = h->peer_max_frame;
        bool last = pos + n == len;
        frame(out, F_DATA, (uint8_t)(last && end ? FL_END_STREAM : 0), s->id, data + pos, n);
        pos += n;
    } while (pos < len);
    h->send_win -= (int64_t)len;
    s->send_win -= (int64_t)len;
    if (end)
        s->end_sent = true;
}

AuH2Event au_h2_poll(AuH2 *h, AuH2Stream *s, AuHttpEvent *ev, AuBuf *out)
{
    ev->data = NULL;
    ev->len = 0;
    if (s->failed)
        return AU_H2_RESET;
    if (s->head_done && !s->head_reported) {
        s->head_reported = true;
        return AU_H2_HEADERS;
    }
    if (s->body_off == s->body.len && s->body.len) {
        s->body.len = 0;
        s->body_off = 0;
    }
    if (s->head_reported && s->body.len > s->body_off) {
        size_t n = s->body.len - s->body_off;
        ev->data = (const uint8_t *)s->body.data + s->body_off;
        ev->len = n;
        s->body_off = s->body.len;
        stream_release(h, s, (uint32_t)n, out);
        return AU_H2_DATA;
    }
    if (s->head_reported && s->end_recv && !s->end_reported) {
        s->end_reported = true;
        return AU_H2_END;
    }
    return AU_H2_NONE;
}

int au_h2_status(const AuH2Stream *s) { return s->status; }
const AuHeaders *au_h2_headers(const AuH2Stream *s) { return &s->headers; }
const char *au_h2_stream_error(const AuH2Stream *s) { return s->error ? s->error : ""; }
bool au_h2_retryable(const AuH2Stream *s) { return s->failed && s->retryable; }
bool au_h2_finished(const AuH2Stream *s) { return s->failed || s->end_reported; }

void au_h2_close(AuH2 *h, AuH2Stream *s, AuBuf *out)
{
    if (!s)
        return;
    if (!h->dead && !s->failed && !(s->end_recv && s->end_sent))
        frame_u32(out, F_RST_STREAM, s->id, E_CANCEL);
    /* What it held and never handed out goes back to the connection. */
    if (s->body.len > s->body_off)
        conn_release(h, (uint32_t)(s->body.len - s->body_off), out);
    for (AuH2Stream **pp = &h->streams; *pp; pp = &(*pp)->next)
        if (*pp == s) {
            *pp = s->next;
            break;
        }
    h->nstreams--;
    stream_free(s);
}
