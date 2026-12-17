/* Fuzzes the HTTP/2 client's frame layer and HPACK (src/net/h2.c). Each
 * iteration mutates a server's byte stream from the corpus and feeds it
 * to a client with five streams open (one a HEAD, one with a body to
 * send), twice: whole, and in random pieces. Both must end the same way
 * (the same events from every stream, the same connection state), what
 * a stream hands out must stay within its window and the limits, and
 * the client's own output must be well-formed frames. A third run polls
 * the streams between pieces, so window updates and closes interleave
 * with input (no comparison then). Some iterations decode the mutated
 * bytes as a bare HPACK block instead.
 *
 *     fuzz_h2 ITERATIONS SEED SECONDS
 *     fuzz_h2 replay FILE...
 *
 * See tests/fuzz.h and docs/fuzzing.md. */
#include "../fuzz.h"
#include "net/h2.h"

#define NSTREAMS 5

/* Frame headers and HPACK pieces the mutator splices in. */
static const char *const dict[] = {
    "\x00\x00\x00\x04\x00\x00\x00\x00\x00",             /* SETTINGS */
    "\x00\x00\x00\x04\x01\x00\x00\x00\x00",             /* SETTINGS ACK */
    "\x00\x00\x04\x08\x00\x00\x00\x00\x01",             /* WINDOW_UPDATE, stream 1 */
    "\x00\x00\x04\x03\x00\x00\x00\x00\x03",             /* RST_STREAM, stream 3 */
    "\x00\x00\x08\x07\x00\x00\x00\x00\x00",             /* GOAWAY */
    "\x00\x00\x08\x06\x00\x00\x00\x00\x00",             /* PING */
    "\x00\x00\x05\x01\x05\x00\x00\x00\x01",             /* HEADERS END_STREAM|END_HEADERS, stream 1 */
    "\x00\x00\x05\x01\x00\x00\x00\x00\x05",             /* HEADERS, stream 5 */
    "\x00\x00\x03\x09\x04\x00\x00\x00\x05",             /* CONTINUATION END_HEADERS, stream 5 */
    "\x00\x00\x05\x00\x01\x00\x00\x00\x03",             /* DATA END_STREAM, stream 3 */
    "\x00\x00\x05\x00\x08\x00\x00\x00\x07",             /* DATA PADDED, stream 7 */
    "\x00\x00\x05\x02\x00\x00\x00\x00\x01",             /* PRIORITY, stream 1 */
    "\x00\x00\x03\x01\x05\x00\x00\x00\x01\x40\x01x\x01", /* trailers-shaped HEADERS */
    "\x00\x04\x00\x00\x00\x00\x00\x00\x00\x01",         /* SETTINGS INITIAL_WINDOW_SIZE 1 */
    "\x00\x05\x00\x00\x40\x00",                         /* MAX_FRAME_SIZE 16384 */
    "\x7f\xff\xff\xff",                                  /* a window's maximum */
    "\x88", "\x89", "\x8d", "\xbe", "\xbf", "\x3f\xe1\x1f", "\x20", "\x40", "\x0f\x10", "\xff\xff\xff\xff\x0f",
    "\x07:status", "\x03" "200", "\x0e" "content-length", "\x0a" "connection", "\x87\x9c\xb4\x50\x75\x3c\x1e\xca\x24",
};

typedef struct Run {
    FzBuf log;
    bool dead, closing;
    int bad;
} Run;

static void logf_(Run *r, const char *s) { fz_insert(&r->log, r->log.n, s, strlen(s)); }

/* The client's output must be whole frames, each no larger than 16 KB
 * plus the frame header (the preface first). */
static void check_output(const AuBuf *o, size_t from, Run *r)
{
    size_t pos = from;
    while (pos < o->len) {
        if (o->len - pos < 9) {
            r->bad++;
            return;
        }
        const uint8_t *f = (const uint8_t *)o->data + pos;
        uint32_t len = ((uint32_t)f[0] << 16) | ((uint32_t)f[1] << 8) | f[2];
        if (len > 16384 || o->len - pos - 9 < len) {
            r->bad++;
            return;
        }
        pos += 9 + len;
    }
}

static void poll_all(AuH2 *h, AuH2Stream **s, bool *done, AuBuf *out, Run *r)
{
    for (int i = 0; i < NSTREAMS; i++) {
        if (!s[i] || done[i])
            continue;
        AuHttpEvent ev;
        AuH2Event e;
        while ((e = au_h2_poll(h, s[i], &ev, out)) != AU_H2_NONE) {
            char t[64];
            snprintf(t, sizeof t, "%d:%d:%lu;", i, (int)e, (unsigned long)ev.len);
            logf_(r, t);
            if (e == AU_H2_HEADERS) {
                const AuHeaders *hh = au_h2_headers(s[i]);
                if (au_h2_status(s[i]) < 200 || au_h2_status(s[i]) > 599 || hh->n > AU_HTTP_MAX_HEADERS)
                    r->bad++;
                for (size_t k = 0; k < hh->n; k++) {
                    const char *n = hh->items[k].name;
                    if (!*n || n[0] == ':')
                        r->bad++;
                    for (; *n; n++)
                        if (*n >= 'A' && *n <= 'Z')
                            r->bad++;
                }
            }
            if (e == AU_H2_DATA && ev.len > AU_H2_STREAM_WINDOW)
                r->bad++;
            if (e == AU_H2_END || e == AU_H2_RESET) {
                done[i] = true;
                break;
            }
        }
    }
}

/* mode 0: whole; 1: pieces, polled at the end; 2: pieces, polled and
 * streams closed between them. */
static void run(const FzBuf *in, int mode, Run *r)
{
    AuBuf out;
    au_buf_init(&out);
    AuH2 *h = au_h2_new(&out);
    AuH2Stream *s[NSTREAMS] = {0};
    bool done[NSTREAMS] = {0};
    AuHeaders f;
    au_headers_init(&f);
    au_headers_add(&f, "accept", "*/*");
    for (int i = 0; i < NSTREAMS; i++)
        s[i] = au_h2_open(h, i == 1 ? "HEAD" : i == 2 ? "POST" : "GET", "https", "fuzz.test", "/", &f, i != 2, &out);
    au_headers_free(&f);
    AuBuf rest;
    au_buf_init(&rest);
    size_t at = 0;
    while (at < in->n) {
        size_t n = in->n - at;
        if (mode) {
            size_t k = fz_rnd(3) ? 1 + fz_rnd(32) : 1 + fz_rnd((uint32_t)n);
            if (k < n)
                n = k;
        }
        au_buf_append(&rest, in->d + at, n);
        at += n;
        /* a copy of what is pending, so the sanitizer sees a read past it */
        uint8_t *copy = (uint8_t *)malloc(rest.len ? rest.len : 1);
        memcpy(copy, rest.data, rest.len);
        size_t used = 0;
        size_t before = out.len;
        au_h2_feed(h, copy, rest.len, &used, &out);
        free(copy);
        check_output(&out, before, r);
        if (used > rest.len)
            r->bad++;
        memmove(rest.data, rest.data + used, rest.len - used);
        rest.len -= used;
        if (mode == 2) {
            poll_all(h, s, done, &out, r);
            /* Send some of the body as the window allows. */
            static const uint8_t body[3000];
            if (s[2] && !done[2]) {
                size_t room = au_h2_send_room(h, s[2]);
                size_t k = room < sizeof body ? room : sizeof body;
                au_h2_send(h, s[2], body, k, fz_rnd(4) == 0, &out);
            }
            if (fz_rnd(16) == 0) {
                int i = (int)fz_rnd(NSTREAMS);
                if (s[i]) {
                    au_h2_close(h, s[i], &out);
                    s[i] = NULL;
                }
            }
        }
    }
    if (mode != 2)
        poll_all(h, s, done, &out, r);
    r->dead = au_h2_dead(h);
    r->closing = au_h2_closing(h);
    if (r->dead && au_h2_can_open(h))
        r->bad++;
    for (int i = 0; i < NSTREAMS; i++)
        if (s[i])
            au_h2_close(h, s[i], &out);
    if (au_h2_streams(h) != 0)
        r->bad++;
    au_h2_free(h);
    au_buf_free(&rest);
    au_buf_free(&out);
}

static void run_hpack(const FzBuf *in)
{
    AuHpack *d = au_hpack_new();
    AuHeaders out;
    au_headers_init(&out);
    bool big, nul;
    size_t max = 64 + fz_rnd(4096);
    /* Twice, so the second decode starts from the table the first left. */
    for (int k = 0; k < 2; k++) {
        au_headers_clear(&out);
        if (au_hpack_decode(d, (const uint8_t *)in->d, in->n, &out, max, 50, &big, &nul)) {
            size_t bytes = 0;
            for (size_t i = 0; i < out.n; i++)
                bytes += strlen(out.items[i].name) + strlen(out.items[i].value) + 32;
            if (out.n > 50 || bytes > max || au_hpack_table_size(d) > 4096) {
                printf("fuzz_h2: HPACK limits broken at seed %lu iteration %ld\n", (unsigned long)fz_base_seed,
                       fz_iter);
                abort();
            }
        }
    }
    au_headers_free(&out);
    au_hpack_free(d);
}

static void run_one(const FzBuf *in)
{
    if (fz_rnd(5) == 0) {
        run_hpack(in);
        return;
    }
    Run whole = {{0}, false, false, 0}, split = {{0}, false, false, 0}, live = {{0}, false, false, 0};
    run(in, 0, &whole);
    run(in, 1, &split);
    run(in, 2, &live);
    if (whole.bad || split.bad || live.bad) {
        printf("fuzz_h2: a limit or invariant broke at seed %lu iteration %ld\n", (unsigned long)fz_base_seed, fz_iter);
        abort();
    }
    if (whole.dead != split.dead || whole.closing != split.closing || whole.log.n != split.log.n ||
        (whole.log.n && memcmp(whole.log.d, split.log.d, whole.log.n))) {
        printf("fuzz_h2: pieces changed the result at seed %lu iteration %ld\n", (unsigned long)fz_base_seed, fz_iter);
        abort();
    }
    free(whole.log.d);
    free(split.log.d);
    free(live.log.d);
}

/* Seeds: well-formed server streams. */
static void frame(FzBuf *b, uint8_t type, uint8_t flags, uint32_t sid, const void *p, size_t len)
{
    uint8_t h[9] = {(uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len, type, flags,
                    (uint8_t)(sid >> 24),  (uint8_t)(sid >> 16), (uint8_t)(sid >> 8), (uint8_t)sid};
    fz_insert(b, b->n, h, 9);
    if (len)
        fz_insert(b, b->n, p, len);
}

static void seeds(FzCorpus *c)
{
    FzBuf b = {0};
    /* SETTINGS, answers on every stream with interim, trailers, padding. */
    frame(&b, 0x4, 0, 0, "\x00\x03\x00\x00\x00\x64\x00\x04\x00\x01\x00\x00", 12);
    frame(&b, 0x4, 1, 0, NULL, 0);
    frame(&b, 0x1, 0x4, 1, "\x08\x03" "103", 5); /* :status 103 (literal, indexed name) */
    frame(&b, 0x1, 0x4, 1, "\x88\x0f\x0d\x01" "5", 5);  /* 200, content-length 5 */
    frame(&b, 0x0, 0, 1, "hel", 3);
    frame(&b, 0x0, 0x8, 1, "\x02lo\x00\x00", 5);
    frame(&b, 0x2, 0, 3, "\x00\x00\x00\x01\x10", 5);
    frame(&b, 0x1, 0x5, 1, "\x40\x01" "x\x01" "y", 6); /* trailers */
    frame(&b, 0x1, 0x4, 3, "\x88", 1);
    frame(&b, 0x0, 1, 3, "x", 1);
    frame(&b, 0x1, 0x5, 5, "\x8d", 1); /* HEAD: 404 */
    frame(&b, 0x1, 0x0, 7, "\x40\x01" "a", 3);
    frame(&b, 0x9, 0x4, 7, "\x01" "b\x88", 3);
    frame(&b, 0x0, 1, 7, "", 0);
    frame(&b, 0x1, 0x25, 9, "\x00\x00\x00\x00\x10\x89", 6); /* PRIORITY flag, 204 */
    frame(&b, 0x6, 0, 0, "12345678", 8);
    frame(&b, 0x8, 0, 0, "\x00\x00\x10\x00", 4);
    frame(&b, 0x8, 0, 3, "\x00\x00\x10\x00", 4);
    fz_corpus_add(c, b.d, b.n);
    b.n = 0;
    /* GOAWAY after one stream, RST on another, a dynamic-table entry used
     * across blocks, a table size update. */
    frame(&b, 0x4, 0, 0, NULL, 0);
    frame(&b, 0x1, 0x4, 1, "\x3f\xe1\x1f\x48\x03" "200\x5f\x1d\x0a" "text/plain", 20);
    frame(&b, 0x1, 0x5, 3, "\xbf\xbe", 2);
    frame(&b, 0x3, 0, 5, "\x00\x00\x00\x07", 4);
    frame(&b, 0x7, 0, 0, "\x00\x00\x00\x03\x00\x00\x00\x00", 8);
    frame(&b, 0x0, 1, 1, "body", 4);
    fz_corpus_add(c, b.d, b.n);
    b.n = 0;
    /* Fields an HTTP/2 response must not carry, on two streams. */
    frame(&b, 0x4, 0, 0, NULL, 0);
    frame(&b, 0x1, 0x5, 1, "\x88\x40\x0a" "connection\x05" "close", 19);
    frame(&b, 0x1, 0x5, 3, "\x88\x40\x02" "te\x08" "trailers", 14);
    fz_corpus_add(c, b.d, b.n);
    b.n = 0;
    /* Huffman-coded fields, a big DATA run. */
    frame(&b, 0x4, 0, 0, "\x00\x05\x00\x00\x40\x00", 6);
    frame(&b, 0x1, 0x4, 1, "\x88\x40\x88\x25\xa8\x49\xe9\x5b\xa9\x7d\x7f\x89\x25\xa8\x49\xe9\x5b\xb8\xe8\xb4\xbf", 21);
    static uint8_t chunk[4096];
    for (int i = 0; i < 8; i++)
        frame(&b, 0x0, i == 7, 1, chunk, sizeof chunk);
    fz_corpus_add(c, b.d, b.n);
    free(b.d);
}

static int fuzz_main(int argc, char **argv)
{
    long iters = 0, it;
    int first, i;
    FzCorpus corpus = {0};
    FzBuf in = {0};

    if (fz_args(argc, argv, &iters, &first)) {
        for (i = first; i < argc; i++) {
            if (!fz_read_file(argv[i], &in, 0))
                continue;
            fz_replay_seed(argv[i]);
            run_one(&in);
            printf("%s: ok\n", argv[i]);
        }
        return 0;
    }
    seeds(&corpus);
    for (it = fz_first; it < iters && !fz_expired(); it++) {
        fz_iteration(it);
        const FzBuf *seed = &corpus.v[fz_rnd((uint32_t)corpus.n)];
        fz_set(&in, seed->d, seed->n);
        fz_mutate(&in, dict, (int)(sizeof dict / sizeof dict[0]), &corpus, 65536);
        fz_save(in.d, in.n);
        run_one(&in);
    }
    printf("fuzz_h2: %ld iterations\n", it - fz_first);
    return 0;
}

int main(int argc, char **argv) { return fz_main(fuzz_main, argc, argv); }
