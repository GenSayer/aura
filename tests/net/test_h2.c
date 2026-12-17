/* HTTP/2 tests: HPACK against RFC 7541's examples and hostile blocks,
 * the frame layer (src/net/h2.c) against scripted server bytes,
 * including every connection and stream error it must catch, and the
 * HTTP client over HTTP/2 against the fake server (fake_h2.c). */
#include "fake_h2.h"
#include "fakenet.h"
#include "net/h2.h"
#include "net/net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;

#define CHECK(cond, ...)                                                                                          \
    do {                                                                                                          \
        checks++;                                                                                                 \
        if (!(cond)) {                                                                                            \
            failures++;                                                                                           \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                           \
            printf(__VA_ARGS__);                                                                                  \
            printf("\n");                                                                                         \
        }                                                                                                         \
    } while (0)

/* "8286 8441" and the like, spaces ignored, into bytes. */
static size_t hex(const char *s, uint8_t *out)
{
    size_t n = 0;
    while (*s) {
        if (*s == ' ') {
            s++;
            continue;
        }
        unsigned v;
        sscanf(s, "%2x", &v);
        out[n++] = (uint8_t)v;
        s += 2;
    }
    return n;
}

static bool has(const AuHeaders *h, size_t i, const char *n, const char *v)
{
    return i < h->n && !strcmp(h->items[i].name, n) && !strcmp(h->items[i].value, v);
}

/* ---- HPACK ---- */

static void test_huffman(void)
{
    /* Every byte, and every byte after every short prefix, round-trips:
     * the encoder uses the RFC's codes directly, the decoder its own
     * canonical tables, so this checks that the table is canonical. */
    for (int a = 0; a < 256; a++) {
        uint8_t in[3] = {(uint8_t)a, (uint8_t)(255 - a), (uint8_t)(a * 7)};
        for (size_t len = 1; len <= 3; len++) {
            AuBuf e, d;
            au_buf_init(&e);
            au_buf_init(&d);
            au_hpack_huffman_encode(in, len, &e);
            bool ok = au_hpack_huffman_decode((const uint8_t *)e.data, e.len, &d);
            CHECK(ok && d.len == len && !memcmp(d.data, in, len), "round trip of %d (%zu bytes)", a, len);
            au_buf_free(&e);
            au_buf_free(&d);
        }
    }
    /* RFC 7541 C.4.1. */
    uint8_t b[64];
    size_t n = hex("f1e3 c2e5 f23a 6ba0 ab90 f4ff", b);
    AuBuf d;
    au_buf_init(&d);
    CHECK(au_hpack_huffman_decode(b, n, &d) && !strcmp(au_buf_cstr(&d), "www.example.com"), "C.4.1 Huffman");
    /* Padding of 8 bits or more, padding that is not all ones, EOS. */
    au_buf_clear(&d);
    n = hex("f1e3 c2e5 f23a 6ba0 ab90 f4ff ff", b);
    CHECK(!au_hpack_huffman_decode(b, n, &d), "a whole byte of padding is an error");
    au_buf_clear(&d);
    n = hex("1e", b); /* '0' (00000) then 110: padding with a zero */
    CHECK(!au_hpack_huffman_decode(b, n, &d), "padding with a zero bit is an error");
    au_buf_clear(&d);
    n = hex("ff ff ff fc", b); /* EOS (30 ones) and two bits */
    CHECK(!au_hpack_huffman_decode(b, n, &d), "EOS in a string is an error");
    au_buf_free(&d);
}

static void decode_block(AuHpack *d, const char *hx, AuHeaders *out, bool *ok)
{
    uint8_t b[256];
    size_t n = hex(hx, b);
    bool big, nul;
    au_headers_clear(out);
    *ok = au_hpack_decode(d, b, n, out, 1u << 20, 1000, &big, &nul) && !big && !nul;
}

static void test_hpack_rfc(void)
{
    /* RFC 7541 C.3 (no Huffman) and C.4 (Huffman): three requests on one
     * connection, the dynamic table carried between them. */
    static const char *const c3[] = {
        "8286 8441 0f77 7777 2e65 7861 6d70 6c65 2e63 6f6d",
        "8286 84be 5808 6e6f 2d63 6163 6865",
        "8287 85bf 400a 6375 7374 6f6d 2d6b 6579 0c63 7573 746f 6d2d 7661 6c75 65",
    };
    static const char *const c4[] = {
        "8286 8441 8cf1 e3c2 e5f2 3a6b a0ab 90f4 ff",
        "8286 84be 5886 a8eb 1064 9cbf",
        "8287 85bf 4088 25a8 49e9 5ba9 7d7f 8925 a849 e95b b8e8 b4bf",
    };
    static const size_t sizes[] = {57, 110, 164};
    for (int set = 0; set < 2; set++) {
        AuHpack *d = au_hpack_new();
        AuHeaders h;
        au_headers_init(&h);
        bool ok;
        const char *const *v = set ? c4 : c3;
        decode_block(d, v[0], &h, &ok);
        CHECK(ok && h.n == 4 && has(&h, 0, ":method", "GET") && has(&h, 1, ":scheme", "http") &&
                  has(&h, 2, ":path", "/") && has(&h, 3, ":authority", "www.example.com"),
              "C.%d.1", set + 3);
        CHECK(au_hpack_table_size(d) == sizes[0], "C.%d.1 table %zu", set + 3, au_hpack_table_size(d));
        decode_block(d, v[1], &h, &ok);
        CHECK(ok && h.n == 5 && has(&h, 3, ":authority", "www.example.com") && has(&h, 4, "cache-control", "no-cache"),
              "C.%d.2", set + 3);
        CHECK(au_hpack_table_size(d) == sizes[1], "C.%d.2 table %zu", set + 3, au_hpack_table_size(d));
        decode_block(d, v[2], &h, &ok);
        CHECK(ok && h.n == 5 && has(&h, 1, ":scheme", "https") && has(&h, 2, ":path", "/index.html") &&
                  has(&h, 4, "custom-key", "custom-value"),
              "C.%d.3", set + 3);
        CHECK(au_hpack_table_size(d) == sizes[2], "C.%d.3 table %zu", set + 3, au_hpack_table_size(d));
        au_headers_free(&h);
        au_hpack_free(d);
    }
}

static void test_hpack_hostile(void)
{
    static const struct {
        const char *hx, *what;
    } bad[] = {
        {"80", "index 0"},
        {"be", "index past the dynamic table"},
        {"ff ff ff ff ff 0f", "integer longer than 4 continuation bytes"},
        {"ff", "integer cut short"},
        {"40 05 61 62", "name longer than the block"},
        {"00 01 61 85 61 62", "value longer than the block"},
        {"3f e2 1f", "table size over 4096"},
        {"82 20", "table size update after a field"},
        {"00 81 ff 01 61", "bad Huffman in a name"},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        AuHpack *d = au_hpack_new();
        AuHeaders h;
        au_headers_init(&h);
        bool ok;
        decode_block(d, bad[i].hx, &h, &ok);
        CHECK(!ok, "%s is an error", bad[i].what);
        au_headers_free(&h);
        au_hpack_free(d);
    }
    /* Limits: fields past them are dropped but still enter the table, so
     * the next block (which names them by index) still decodes. */
    AuHpack *d = au_hpack_new();
    AuHeaders h;
    au_headers_init(&h);
    uint8_t b[64];
    size_t n = hex("400161 0162 400163 0164", b); /* a: b and c: d, both indexed */
    bool big, nul;
    CHECK(au_hpack_decode(d, b, n, &h, 1000, 1, &big, &nul) && big && h.n == 1, "field count limit");
    au_headers_clear(&h);
    n = hex("be bf", b); /* c: d (newest) and a: b */
    CHECK(au_hpack_decode(d, b, n, &h, 1000, 10, &big, &nul) && !big && has(&h, 0, "c", "d") && has(&h, 1, "a", "b"),
          "the dropped field is in the table");
    au_headers_clear(&h);
    CHECK(au_hpack_decode(d, b, n, &h, 40, 10, &big, &nul) && big && h.n == 1, "byte limit");
    /* An indexed field expands one byte to a whole entry: the byte limit
     * bounds what a block of such bytes can make. */
    au_headers_clear(&h);
    uint8_t many[2000];
    memset(many, 0xbe, sizeof many);
    CHECK(au_hpack_decode(d, many, sizeof many, &h, 3300, 1000, &big, &nul) && big && h.n == 3300 / 34,
          "amplified block capped at %zu fields", h.n);
    /* NUL in a value: reported, dropped. */
    au_headers_clear(&h);
    n = hex("00 0178 0261 00", b);
    CHECK(au_hpack_decode(d, b, n, &h, 1000, 10, &big, &nul) && nul && h.n == 0, "NUL in a value");
    /* An entry larger than the table empties it. */
    AuHpack *e = au_hpack_new();
    AuBuf blk;
    au_buf_init(&blk);
    au_buf_putc(&blk, 0x40);
    au_buf_putc(&blk, 0x01);
    au_buf_putc(&blk, 'x');
    au_buf_putc(&blk, 0x7f);
    au_buf_putc(&blk, (char)0x81); /* 127 + 0x81-0x80 + 0x20<<7 = 4224 */
    au_buf_putc(&blk, 0x20);
    for (int i = 0; i < 4224; i++)
        au_buf_putc(&blk, 'v');
    au_headers_clear(&h);
    CHECK(au_hpack_decode(e, (const uint8_t *)blk.data, blk.len, &h, 1u << 20, 10, &big, &nul) &&
              au_hpack_table_size(e) == 0,
          "an entry over 4096 bytes leaves the table empty");
    au_buf_free(&blk);
    au_hpack_free(e);
    au_headers_free(&h);
    au_hpack_free(d);
}

/* ---- Frames ---- */

static void sframe(AuBuf *b, uint8_t type, uint8_t flags, uint32_t sid, const void *p, size_t len)
{
    uint8_t h[9] = {(uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len, type, flags,
                    (uint8_t)(sid >> 24),  (uint8_t)(sid >> 16), (uint8_t)(sid >> 8), (uint8_t)sid};
    au_buf_append(b, h, 9);
    if (len)
        au_buf_append(b, p, len);
}

static void lit(AuBuf *b, const char *n, const char *v)
{
    au_buf_putc(b, 0x00);
    au_buf_putc(b, (char)strlen(n));
    au_buf_puts(b, n);
    au_buf_putc(b, (char)strlen(v));
    au_buf_puts(b, v);
}

/* A response head as one HEADERS frame: "name: value" pairs. */
static void sheaders(AuBuf *b, uint32_t sid, bool end, const char *const *f)
{
    AuBuf blk;
    au_buf_init(&blk);
    for (; *f; f += 2)
        lit(&blk, f[0], f[1]);
    sframe(b, 0x1, (uint8_t)(0x4 | (end ? 1 : 0)), sid, blk.data, blk.len);
    au_buf_free(&blk);
}

static void s_u32(AuBuf *b, uint8_t type, uint32_t sid, uint32_t v)
{
    uint8_t p[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
    sframe(b, type, 0, sid, p, 4);
}

/* A client with its preface sent and the server's SETTINGS taken. */
typedef struct Cli {
    AuH2 *h;
    AuBuf out;
} Cli;

static void cli_feed_buf(Cli *c, AuBuf *in, bool *ok);

static void cli_init(Cli *c)
{
    au_buf_init(&c->out);
    c->h = au_h2_new(&c->out);
    AuBuf in;
    au_buf_init(&in);
    sframe(&in, 0x4, 0, 0, NULL, 0);
    bool ok;
    cli_feed_buf(c, &in, &ok);
    au_buf_free(&in);
    au_buf_clear(&c->out);
}

/* Feeds the bytes whole; *ok: the connection survived. */
static void cli_feed_buf(Cli *c, AuBuf *in, bool *ok)
{
    size_t used;
    *ok = au_h2_feed(c->h, (const uint8_t *)in->data, in->len, &used, &c->out);
    if (*ok)
        CHECK(used == in->len, "fed %zu of %zu", used, in->len);
    au_buf_clear(in);
}

static void cli_free(Cli *c)
{
    au_h2_free(c->h);
    au_buf_free(&c->out);
}

/* The client's next frame from c->out, from *pos. */
static bool next_frame(const AuBuf *o, size_t *pos, uint8_t *type, uint8_t *flags, uint32_t *sid, const uint8_t **p,
                       uint32_t *len)
{
    if (o->len - *pos < 9)
        return false;
    const uint8_t *f = (const uint8_t *)o->data + *pos;
    *len = ((uint32_t)f[0] << 16) | ((uint32_t)f[1] << 8) | f[2];
    *type = f[3];
    *flags = f[4];
    *sid = (((uint32_t)f[5] << 24) | ((uint32_t)f[6] << 16) | ((uint32_t)f[7] << 8) | f[8]) & 0x7fffffffu;
    *p = f + 9;
    *pos += 9 + *len;
    return true;
}

/* Whether the client sent a frame of the type (and, for RST_STREAM and
 * GOAWAY, that error code). */
static bool sent(const AuBuf *o, uint8_t want, uint32_t code)
{
    size_t pos = 0;
    uint8_t type, flags;
    uint32_t sid, len;
    const uint8_t *p;
    while (next_frame(o, &pos, &type, &flags, &sid, &p, &len)) {
        if (type != want)
            continue;
        uint32_t at = type == 0x7 ? 4 : 0;
        if ((type == 0x3 || type == 0x7) && len >= at + 4) {
            uint32_t c = ((uint32_t)p[at] << 24) | ((uint32_t)p[at + 1] << 16) | ((uint32_t)p[at + 2] << 8) | p[at + 3];
            if (c != code)
                continue;
        }
        return true;
    }
    return false;
}

static void test_request_encoding(void)
{
    AuBuf out;
    au_buf_init(&out);
    AuH2 *h = au_h2_new(&out);
    CHECK(out.len > 24 && !memcmp(out.data, "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n", 24), "preface");
    size_t pos = 24;
    uint8_t type, flags;
    uint32_t sid, len;
    const uint8_t *p;
    CHECK(next_frame(&out, &pos, &type, &flags, &sid, &p, &len) && type == 0x4 && len == 18, "SETTINGS");
    CHECK(next_frame(&out, &pos, &type, &flags, &sid, &p, &len) && type == 0x8 && sid == 0, "WINDOW_UPDATE");
    au_buf_clear(&out);
    AuHeaders f;
    au_headers_init(&f);
    au_headers_add(&f, "User-Agent", "Aura");
    au_headers_add(&f, "Connection", "keep-alive");
    au_headers_add(&f, "Host", "example.com");
    au_headers_add(&f, "Transfer-Encoding", "chunked");
    au_headers_add(&f, "TE", "gzip");
    au_headers_add(&f, "Cookie", "a=b");
    AuH2Stream *s = au_h2_open(h, "PUT", "https", "example.com:8443", "/a?b", &f, false, &out);
    pos = 0;
    CHECK(s && next_frame(&out, &pos, &type, &flags, &sid, &p, &len) && type == 0x1 && sid == 1 && flags == 0x4,
          "HEADERS on stream 1, no END_STREAM");
    AuHpack *d = au_hpack_new();
    AuHeaders got;
    au_headers_init(&got);
    bool big, nul;
    CHECK(au_hpack_decode(d, p, len, &got, 1u << 20, 100, &big, &nul), "the request block decodes");
    CHECK(got.n == 6 && has(&got, 0, ":method", "PUT") && has(&got, 1, ":scheme", "https") &&
              has(&got, 2, ":authority", "example.com:8443") && has(&got, 3, ":path", "/a?b") &&
              has(&got, 4, "user-agent", "Aura") && has(&got, 5, "cookie", "a=b"),
          "fields: pseudo first, names lowercased, forbidden ones left out (%zu)", got.n);
    CHECK(au_hpack_table_size(d) == 0, "nothing indexed");
    /* A body: room is the server's 65535 until it says otherwise. */
    CHECK(au_h2_send_room(h, s) == 65535, "send room %zu", au_h2_send_room(h, s));
    static uint8_t body[40000];
    au_buf_clear(&out);
    au_h2_send(h, s, body, sizeof body, true, &out);
    pos = 0;
    int frames = 0;
    bool end = false;
    while (next_frame(&out, &pos, &type, &flags, &sid, &p, &len)) {
        frames++;
        CHECK(type == 0x0 && len <= 16384, "DATA within the frame size");
        end = flags & 1;
    }
    CHECK(frames == 3 && end, "a 40000-byte body in 3 frames, the last with END_STREAM");
    CHECK(au_h2_send_room(h, s) == 0, "no room after the end");
    au_headers_free(&f);
    au_headers_free(&got);
    au_hpack_free(d);
    au_h2_close(h, s, &out);
    au_h2_free(h);
    au_buf_free(&out);
}

static void test_response(void)
{
    /* Two streams, interleaved, fed whole and then one byte at a time. */
    for (int bytewise = 0; bytewise < 2; bytewise++) {
        Cli c;
        cli_init(&c);
        AuH2Stream *s1 = au_h2_open(c.h, "GET", "https", "a", "/1", NULL, true, &c.out);
        AuH2Stream *s3 = au_h2_open(c.h, "HEAD", "https", "a", "/3", NULL, true, &c.out);
        AuBuf in;
        au_buf_init(&in);
        static const char *const h100[] = {":status", "100", NULL};
        static const char *const h1[] = {":status", "200", "content-length", "5", "content-type", "text/plain", NULL};
        static const char *const h3[] = {":status", "200", "content-length", "1000", NULL};
        static const char *const trailers[] = {"x-checksum", "1", NULL};
        sheaders(&in, 1, false, h100);
        sheaders(&in, 1, false, h1);
        sheaders(&in, 3, true, h3);
        sframe(&in, 0x0, 0, 1, "hel", 3);
        uint8_t padded[8] = {3, 'l', 'o', 0, 0, 0};
        sframe(&in, 0x0, 0x8, 1, padded, 6);
        sheaders(&in, 1, true, trailers);
        sframe(&in, 0x6, 0, 0, "pingpong", 8);
        bool ok = true;
        if (bytewise) {
            AuBuf rest;
            au_buf_init(&rest);
            for (size_t i = 0; i < in.len && ok; i++) {
                au_buf_putc(&rest, in.data[i]);
                size_t used;
                ok = au_h2_feed(c.h, (const uint8_t *)rest.data, rest.len, &used, &c.out);
                memmove(rest.data, rest.data + used, rest.len - used);
                rest.len -= used;
            }
            CHECK(rest.len == 0, "nothing left over");
            au_buf_free(&rest);
        } else {
            cli_feed_buf(&c, &in, &ok);
        }
        CHECK(ok, "connection alive (%s)", au_h2_error(c.h));
        AuHttpEvent ev;
        CHECK(au_h2_poll(c.h, s1, &ev, &c.out) == AU_H2_HEADERS && au_h2_status(s1) == 200, "stream 1 head");
        const AuHeaders *hh = au_h2_headers(s1);
        CHECK(hh->n == 2 && has(hh, 1, "content-type", "text/plain"), "stream 1 fields, :status not among them");
        AuBuf body;
        au_buf_init(&body);
        AuH2Event e;
        while ((e = au_h2_poll(c.h, s1, &ev, &c.out)) == AU_H2_DATA)
            au_buf_append(&body, ev.data, ev.len);
        CHECK(e == AU_H2_END && body.len == 5 && !memcmp(body.data, "hello", 5), "stream 1 body, padding removed");
        CHECK(au_h2_poll(c.h, s3, &ev, &c.out) == AU_H2_HEADERS, "stream 3 head");
        CHECK(au_h2_poll(c.h, s3, &ev, &c.out) == AU_H2_END, "HEAD: no body despite its content-length");
        CHECK(sent(&c.out, 0x6, 0), "PING answered");
        au_buf_free(&body);
        au_buf_free(&in);
        au_h2_close(c.h, s1, &c.out);
        au_h2_close(c.h, s3, &c.out);
        CHECK(au_h2_streams(c.h) == 0, "streams closed");
        cli_free(&c);
    }
}

static void test_flow_control(void)
{
    Cli c;
    cli_init(&c);
    AuH2Stream *s = au_h2_open(c.h, "GET", "https", "a", "/", NULL, true, &c.out);
    AuBuf in;
    au_buf_init(&in);
    static const char *const h[] = {":status", "200", NULL};
    sheaders(&in, 1, false, h);
    static uint8_t chunk[16384];
    /* Up to the stream's window: fine, and polling it gives window back. */
    for (int i = 0; i < 8; i++)
        sframe(&in, 0x0, 0, 1, chunk, sizeof chunk);
    bool ok;
    cli_feed_buf(&c, &in, &ok);
    CHECK(ok, "128 KB within the window");
    au_buf_clear(&c.out);
    AuHttpEvent ev;
    CHECK(au_h2_poll(c.h, s, &ev, &c.out) == AU_H2_HEADERS, "head");
    CHECK(au_h2_poll(c.h, s, &ev, &c.out) == AU_H2_DATA && ev.len == 8 * sizeof chunk, "data");
    CHECK(sent(&c.out, 0x8, 0), "WINDOW_UPDATE after reading half a window or more");
    /* A server that sends past the stream's window resets the stream. */
    Cli c2;
    cli_init(&c2);
    AuH2Stream *s2 = au_h2_open(c2.h, "GET", "https", "a", "/", NULL, true, &c2.out);
    sheaders(&in, 1, false, h);
    for (int i = 0; i < 9; i++)
        sframe(&in, 0x0, 0, 1, chunk, sizeof chunk);
    cli_feed_buf(&c2, &in, &ok);
    CHECK(ok && sent(&c2.out, 0x3, 0x3), "stream window exceeded: RST_STREAM FLOW_CONTROL_ERROR");
    CHECK(au_h2_poll(c2.h, s2, &ev, &c2.out) == AU_H2_RESET && !au_h2_retryable(s2), "the stream failed");
    /* Settings change the send window of open streams. */
    Cli c3;
    cli_init(&c3);
    AuH2Stream *s3 = au_h2_open(c3.h, "POST", "https", "a", "/", NULL, false, &c3.out);
    uint8_t set[6] = {0, 4, 0, 0, 0, 10};
    sframe(&in, 0x4, 0, 0, set, 6);
    cli_feed_buf(&c3, &in, &ok);
    CHECK(ok && au_h2_send_room(c3.h, s3) == 10, "INITIAL_WINDOW_SIZE 10: room %zu", au_h2_send_room(c3.h, s3));
    s_u32(&in, 0x8, 1, 5);
    cli_feed_buf(&c3, &in, &ok);
    CHECK(au_h2_send_room(c3.h, s3) == 15, "WINDOW_UPDATE: room %zu", au_h2_send_room(c3.h, s3));
    s_u32(&in, 0x8, 1, 0x7fffffffu);
    cli_feed_buf(&c3, &in, &ok);
    CHECK(ok && sent(&c3.out, 0x3, 0x3) && au_h2_send_room(c3.h, s3) == 0, "a window past 2^31-1 fails the stream");
    au_buf_free(&in);
    cli_free(&c);
    cli_free(&c2);
    cli_free(&c3);
}

/* Each script, after the server's SETTINGS, must kill the connection
 * with the error code given. */
static void test_connection_errors(void)
{
    static const char *const h200[] = {":status", "200", NULL};
    for (int i = 0; i < 17; i++) {
        Cli c;
        AuBuf in;
        au_buf_init(&in);
        uint32_t code = 0x1;
        const char *what = "";
        au_buf_init(&c.out);
        c.h = au_h2_new(&c.out);
        if (i != 0)
            sframe(&in, 0x4, 0, 0, NULL, 0);
        au_h2_open(c.h, "GET", "https", "a", "/", NULL, true, &c.out);
        uint8_t z[16] = {0};
        switch (i) {
        case 0:
            what = "a first frame that is not SETTINGS";
            s_u32(&in, 0x8, 0, 1);
            break;
        case 1:
            what = "a frame over 16 KB";
            code = 0x6;
            sframe(&in, 0x0, 0, 1, NULL, 0);
            in.data[in.len - 9] = 0x01; /* length 0x010000 */
            au_buf_reserve(&in, 65536);
            break;
        case 2:
            what = "PUSH_PROMISE";
            sframe(&in, 0x5, 0x4, 1, z, 4);
            break;
        case 3:
            what = "HEADERS on an even stream";
            sheaders(&in, 2, true, h200);
            break;
        case 4:
            what = "HEADERS on a stream not yet opened";
            sheaders(&in, 5, true, h200);
            break;
        case 5:
            what = "a header block interrupted";
            sframe(&in, 0x1, 0, 1, "\x88", 1);
            sframe(&in, 0x6, 0, 0, z, 8);
            break;
        case 6:
            what = "CONTINUATION alone";
            sframe(&in, 0x9, 0x4, 1, "\x88", 1);
            break;
        case 7:
            what = "a bad HPACK block";
            code = 0x9;
            sframe(&in, 0x1, 0x5, 1, "\x80", 1);
            break;
        case 8:
            what = "DATA on stream 0";
            sframe(&in, 0x0, 0, 0, "x", 1);
            break;
        case 9:
            what = "padding longer than the frame";
            sheaders(&in, 1, false, h200);
            sframe(&in, 0x0, 0x8, 1, "\x05xy", 3);
            break;
        case 10:
            what = "SETTINGS of a bad length";
            code = 0x6;
            sframe(&in, 0x4, 0, 0, z, 5);
            break;
        case 11:
            what = "ENABLE_PUSH 1 from a server";
            sframe(&in, 0x4, 0, 0, "\x00\x02\x00\x00\x00\x01", 6);
            break;
        case 12:
            what = "MAX_FRAME_SIZE under 16384";
            sframe(&in, 0x4, 0, 0, "\x00\x05\x00\x00\x00\x10", 6);
            break;
        case 13:
            what = "WINDOW_UPDATE of 0 on the connection";
            s_u32(&in, 0x8, 0, 0);
            break;
        case 14:
            what = "the connection window past 2^31-1";
            code = 0x3;
            s_u32(&in, 0x8, 0, 0x7fffffffu);
            break;
        case 15:
            what = "PING of 7 bytes";
            code = 0x6;
            sframe(&in, 0x6, 0, 0, z, 7);
            break;
        case 16: {
            what = "a header block over the limit";
            code = 0xb;
            static uint8_t big[16384];
            sframe(&in, 0x1, 0, 1, big, sizeof big);
            for (int k = 0; k < 6; k++)
                sframe(&in, 0x9, 0, 1, big, sizeof big);
            break;
        }
        }
        au_buf_clear(&c.out);
        size_t used;
        bool ok = au_h2_feed(c.h, (const uint8_t *)in.data, in.len, &used, &c.out);
        CHECK(!ok && au_h2_dead(c.h) && !au_h2_can_open(c.h), "%s kills the connection", what);
        CHECK(sent(&c.out, 0x7, code), "%s: GOAWAY with code %u", what, code);
        au_buf_free(&in);
        cli_free(&c);
    }
}

/* Each response is malformed: the stream fails, the connection lives. */
static void test_stream_errors(void)
{
    static const char *const heads[][9] = {
        {"content-length", "1", ":status", "200", NULL},
        {":status", "200", ":status", "200", NULL},
        {":path", "/", ":status", "200", NULL},
        {":status", "20x", NULL},
        {":status", "101", NULL},
        {":status", "200", "Content-Type", "x", NULL},
        {":status", "200", "connection", "close", NULL},
        {":status", "200", "transfer-encoding", "chunked", NULL},
        {":status", "200", "content-length", "1", "content-length", "2", NULL},
        {"x", "y", NULL},
    };
    for (size_t i = 0; i < sizeof heads / sizeof heads[0]; i++) {
        Cli c;
        cli_init(&c);
        AuH2Stream *s = au_h2_open(c.h, "GET", "https", "a", "/", NULL, true, &c.out);
        AuBuf in;
        au_buf_init(&in);
        sheaders(&in, 1, true, heads[i]);
        bool ok;
        cli_feed_buf(&c, &in, &ok);
        AuHttpEvent ev;
        CHECK(ok && au_h2_poll(c.h, s, &ev, &c.out) == AU_H2_RESET, "malformed head %zu fails its stream", i);
        CHECK(sent(&c.out, 0x3, 0x1) && au_h2_can_open(c.h), "head %zu: RST_STREAM, connection open", i);
        au_buf_free(&in);
        cli_free(&c);
    }
    /* Body and Content-Length disagree; data before the head; data after
     * the end. */
    for (int i = 0; i < 3; i++) {
        Cli c;
        cli_init(&c);
        AuH2Stream *s = au_h2_open(c.h, "GET", "https", "a", "/", NULL, true, &c.out);
        AuBuf in;
        au_buf_init(&in);
        static const char *const h[] = {":status", "200", "content-length", "3", NULL};
        if (i != 1)
            sheaders(&in, 1, false, h);
        sframe(&in, 0x0, i == 2 ? 1 : 1, 1, i == 0 ? "ab" : "abc", i == 0 ? 2 : 3);
        if (i == 2)
            sframe(&in, 0x0, 1, 1, "d", 1);
        bool ok;
        cli_feed_buf(&c, &in, &ok);
        AuHttpEvent ev;
        AuH2Event e;
        while ((e = au_h2_poll(c.h, s, &ev, &c.out)) == AU_H2_HEADERS || e == AU_H2_DATA)
            ;
        CHECK(ok && e == AU_H2_RESET, "body case %d fails the stream", i);
        au_buf_free(&in);
        cli_free(&c);
    }
}

static void test_reset_and_goaway(void)
{
    Cli c;
    cli_init(&c);
    AuH2Stream *s1 = au_h2_open(c.h, "GET", "https", "a", "/", NULL, true, &c.out);
    AuH2Stream *s3 = au_h2_open(c.h, "GET", "https", "a", "/", NULL, true, &c.out);
    AuH2Stream *s5 = au_h2_open(c.h, "GET", "https", "a", "/", NULL, true, &c.out);
    AuBuf in;
    au_buf_init(&in);
    s_u32(&in, 0x3, 3, 0x7); /* REFUSED_STREAM */
    uint8_t ga[8] = {0, 0, 0, 1, 0, 0, 0, 0};
    sframe(&in, 0x7, 0, 0, ga, 8);
    bool ok;
    cli_feed_buf(&c, &in, &ok);
    AuHttpEvent ev;
    CHECK(ok && au_h2_closing(c.h) && !au_h2_can_open(c.h), "GOAWAY: no new streams");
    CHECK(au_h2_poll(c.h, s3, &ev, &c.out) == AU_H2_RESET && au_h2_retryable(s3), "refused stream may be retried");
    CHECK(au_h2_poll(c.h, s5, &ev, &c.out) == AU_H2_RESET && au_h2_retryable(s5), "stream past GOAWAY's last too");
    CHECK(au_h2_poll(c.h, s1, &ev, &c.out) == AU_H2_NONE, "stream 1 goes on");
    static const char *const h[] = {":status", "204", NULL};
    sheaders(&in, 1, true, h);
    s_u32(&in, 0x3, 1, 0x0); /* NO_ERROR after a complete response: not a failure */
    cli_feed_buf(&c, &in, &ok);
    CHECK(au_h2_poll(c.h, s1, &ev, &c.out) == AU_H2_HEADERS, "stream 1 answered");
    /* Frames for a stream closed here still count for the connection. */
    au_h2_close(c.h, s3, &c.out);
    sframe(&in, 0x0, 0, 3, "late", 4);
    cli_feed_buf(&c, &in, &ok);
    CHECK(ok, "DATA for a stream the client closed is ignored");
    au_buf_free(&in);
    cli_free(&c);
}

/* ---- The HTTP client over HTTP/2 ---- */

typedef struct Res {
    int status;
    AuBuf body;
    bool done;
    AuNetError err;
    char alpn[16];
    bool cancel_on_data;
} Res;

static void r_response(void *ctx, AuHttpTransfer *t, const AuHttpResponse *r)
{
    Res *res = ctx;
    (void)t;
    res->status = r->status;
    snprintf(res->alpn, sizeof res->alpn, "%s", r->security.alpn ? r->security.alpn : "");
}

static void r_data(void *ctx, AuHttpTransfer *t, const void *d, size_t n)
{
    Res *res = ctx;
    au_buf_append(&res->body, d, n);
    if (res->cancel_on_data)
        au_http_cancel(t);
}

static void r_done(void *ctx, AuHttpTransfer *t, AuNetError e)
{
    Res *res = ctx;
    (void)t;
    res->done = true;
    res->err = e;
}

static AuHttpTransfer *start(AuNet *net, Res *r, const char *method, const char *url, const char *body)
{
    memset(r, 0, sizeof *r);
    au_buf_init(&r->body);
    AuHttpRequest rq;
    au_http_request_init(&rq, url);
    rq.method = method;
    if (body)
        rq.body = au_body_from_bytes(body, strlen(body), "text/plain");
    AuHttpCallbacks cb = {r, r_response, r_data, r_done, NULL, NULL};
    AuHttpTransfer *t = au_http_start(net, &rq, &cb);
    au_http_request_free(&rq);
    return t;
}

static bool body_is(const Res *r, const char *s) { return r->body.len == strlen(s) && !memcmp(r->body.data, s, r->body.len); }

static void test_client(void)
{
    FakeNet f;
    fake_init(&f);
    AuNet *net = au_net_new(&f.ops);
    au_net_config(net)->http2_cleartext = true;
    FakeServer *srv = fake_server(&f, "h2.test", 80);
    FakeH2 h;
    fake_h2_init(&h);
    fake_h2_attach(&h, srv);
    fake_h2_route(&h, "/a", 200, "content-type: text/plain\n", "alpha");
    fake_h2_route(&h, "/b", 200, "content-type: text/plain\n", "bravo");
    fake_h2_route(&h, "/old", 301, "location: /a\n", "moved");
    fake_h2_route(&h, "/post", 200, "", "posted");
    FakeH2Route *refused = fake_h2_route(&h, "/refused", 200, "", "");
    refused->refuse = true;
    static char big[100000];
    memset(big, 'z', sizeof big - 1);
    fake_h2_route(&h, "/big", 200, "", big);

    /* Three requests at once share one connection. */
    Res a, b, c;
    start(net, &a, "GET", "http://h2.test/a", NULL);
    start(net, &b, "GET", "http://h2.test/b", NULL);
    start(net, &c, "GET", "http://h2.test/old", NULL);
    fake_run(&f, net, 2000, 10);
    CHECK(a.done && a.err == AU_NET_OK && a.status == 200 && body_is(&a, "alpha"), "a: %s %d",
          au_net_error_name(a.err), a.status);
    CHECK(b.done && b.err == AU_NET_OK && body_is(&b, "bravo"), "b: %s", au_net_error_name(b.err));
    CHECK(c.done && c.err == AU_NET_OK && c.status == 200 && body_is(&c, "alpha"), "redirect followed: %s %d",
          au_net_error_name(c.err), c.status);
    CHECK(srv->connections == 1, "one connection for all (%d)", srv->connections);
    CHECK(h.nreqs == 4 && !h.bad_preface, "4 streams (%d)", h.nreqs);
    bool ua = false;
    for (int i = 0; i < h.nreqs; i++)
        ua |= au_headers_get(&h.reqs[i].fields, "user-agent") != NULL;
    CHECK(ua && !strcmp(h.reqs[0].authority, "h2.test") && !au_headers_get(&h.reqs[0].fields, "host"),
          "request fields: :authority, no Host");
    au_buf_free(&a.body);
    au_buf_free(&b.body);
    au_buf_free(&c.body);

    /* A body; a refused stream (retried on a new stream, refused again,
     * then failed); a body larger than the stream window. */
    start(net, &a, "POST", "http://h2.test/post", "hello server");
    start(net, &b, "GET", "http://h2.test/refused", NULL);
    start(net, &c, "GET", "http://h2.test/big", NULL);
    fake_run(&f, net, 4000, 10);
    CHECK(a.done && a.err == AU_NET_OK && body_is(&a, "posted"), "POST: %s", au_net_error_name(a.err));
    bool got_body = false;
    for (int i = 0; i < h.nreqs; i++)
        if (!strcmp(h.reqs[i].path, "/post"))
            got_body = h.reqs[i].body.len == 12 && !memcmp(h.reqs[i].body.data, "hello server", 12);
    CHECK(got_body, "the server got the request body");
    CHECK(b.done && b.err != AU_NET_OK && refused->uses == 2, "refused: retried once (%d), then %s", refused->uses,
          au_net_error_name(b.err));
    CHECK(c.done && c.err == AU_NET_OK && c.body.len == sizeof big - 1, "big body: %s, %zu bytes",
          au_net_error_name(c.err), c.body.len);
    au_buf_free(&a.body);
    au_buf_free(&b.body);
    au_buf_free(&c.body);

    /* Cancelling one stream leaves the connection to the others. */
    FakeH2Route *hold = fake_h2_route(&h, "/hold", 200, "", "");
    hold->silent = true;
    AuHttpTransfer *th = start(net, &a, "GET", "http://h2.test/hold", NULL);
    fake_run(&f, net, 50, 10);
    au_http_cancel(th);
    start(net, &b, "GET", "http://h2.test/a", NULL);
    fake_run(&f, net, 2000, 10);
    CHECK(b.done && b.err == AU_NET_OK && body_is(&b, "alpha"), "after a cancel: %s", au_net_error_name(b.err));
    CHECK(h.rsts >= 1, "the cancelled stream was reset");
    CHECK(srv->connections <= 2, "connections: %d", srv->connections);
    au_buf_free(&a.body);
    au_buf_free(&b.body);

    au_net_free(net);
    CHECK(f.open_socks == 0, "sockets left open: %d", f.open_socks);
    fake_h2_free(&h);
    fake_free(&f);
}

int main(void)
{
    test_huffman();
    test_hpack_rfc();
    test_hpack_hostile();
    test_request_encoding();
    test_response();
    test_flow_control();
    test_connection_errors();
    test_stream_errors();
    test_reset_and_goaway();
    test_client();
    printf("test_h2: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
