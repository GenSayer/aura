/* A scripted HTTP/2 server for the network tests: see fake_h2.h. */
#include "fake_h2.h"

#include "net/h2.h"

#include <stdio.h>
#include <string.h>

void fake_h2_init(FakeH2 *h) { memset(h, 0, sizeof *h); }

void fake_h2_free(FakeH2 *h)
{
    for (int i = 0; i < h->nreqs; i++) {
        au_headers_free(&h->reqs[i].fields);
        au_buf_free(&h->reqs[i].body);
    }
    for (int i = 0; i < h->nconns; i++) {
        au_hpack_free(h->conns[i].dec);
        au_buf_free(&h->conns[i].block);
    }
}

FakeH2Route *fake_h2_route(FakeH2 *h, const char *path, int status, const char *fields, const char *body)
{
    FakeH2Route *r = &h->routes[h->nroutes++];
    memset(r, 0, sizeof *r);
    r->path = path;
    r->status = status;
    r->fields = fields ? fields : "";
    r->body = body ? body : "";
    return r;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void frame(AuBuf *out, uint8_t type, uint8_t flags, uint32_t sid, const void *p, size_t len)
{
    uint8_t h[9] = {(uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len, type, flags, 0, 0, 0, 0};
    put32(h + 5, sid);
    au_buf_append(out, h, 9);
    if (len)
        au_buf_append(out, p, len);
}

/* A literal field without indexing, new name, no Huffman. */
static void lit(AuBuf *b, const char *n, size_t nl, const char *v, size_t vl)
{
    au_buf_putc(b, 0x00);
    au_buf_putc(b, (char)nl); /* the tests' names and values are short */
    au_buf_append(b, n, nl);
    if (vl < 127) {
        au_buf_putc(b, (char)vl);
    } else {
        size_t x = vl - 127;
        au_buf_putc(b, 0x7f);
        while (x >= 128) {
            au_buf_putc(b, (char)((x & 0x7f) | 0x80));
            x >>= 7;
        }
        au_buf_putc(b, (char)x);
    }
    au_buf_append(b, v, vl);
}

static FakeH2Conn *conn_for(FakeH2 *h, const void *key)
{
    for (int i = 0; i < h->nconns; i++)
        if (h->conns[i].key == key)
            return &h->conns[i];
    if (h->nconns == FAKE_H2_CONNS)
        return NULL;
    FakeH2Conn *c = &h->conns[h->nconns++];
    memset(c, 0, sizeof *c);
    c->key = key;
    c->dec = au_hpack_new();
    au_buf_init(&c->block);
    return c;
}

static FakeH2Req *req_for(FakeH2 *h, int conn, uint32_t sid)
{
    for (int i = 0; i < h->nreqs; i++)
        if (h->reqs[i].conn == conn && h->reqs[i].stream == sid)
            return &h->reqs[i];
    return NULL;
}

static void answer(FakeH2 *h, FakeH2Req *rq, AuBuf *out)
{
    FakeH2Route *r = NULL;
    for (int i = 0; i < h->nroutes; i++)
        if (!strcmp(h->routes[i].path, rq->path))
            r = &h->routes[i];
    AuBuf b;
    au_buf_init(&b);
    if (!r) {
        lit(&b, ":status", 7, "404", 3);
        frame(out, 0x1, 0x5, rq->stream, b.data, b.len);
        au_buf_free(&b);
        return;
    }
    r->uses++;
    if (r->silent) {
        au_buf_free(&b);
        return;
    }
    if (r->refuse) {
        uint8_t code[4];
        put32(code, 0x7);
        frame(out, 0x3, 0, rq->stream, code, 4);
        au_buf_free(&b);
        return;
    }
    char st[8];
    snprintf(st, sizeof st, "%d", r->status);
    lit(&b, ":status", 7, st, strlen(st));
    for (const char *p = r->fields; *p;) {
        const char *nl = strchr(p, '\n');
        const char *e = nl ? nl : p + strlen(p);
        const char *colon = memchr(p, ':', (size_t)(e - p));
        if (colon) {
            const char *v = colon + 1;
            while (v < e && *v == ' ')
                v++;
            lit(&b, p, (size_t)(colon - p), v, (size_t)(e - v));
        }
        p = nl ? nl + 1 : e;
    }
    size_t blen = strlen(r->body);
    frame(out, 0x1, (uint8_t)(0x4 | (blen ? 0 : 0x1)), rq->stream, b.data, b.len);
    for (size_t pos = 0; pos < blen;) {
        size_t n = blen - pos > 16384 ? 16384 : blen - pos;
        frame(out, 0x0, pos + n == blen ? 0x1 : 0, rq->stream, r->body + pos, n);
        pos += n;
    }
    au_buf_free(&b);
}

static void block_done(FakeH2 *h, FakeH2Conn *c, int ci, AuBuf *out)
{
    AuHeaders f;
    au_headers_init(&f);
    bool big, nul;
    if (!au_hpack_decode(c->dec, (const uint8_t *)c->block.data, c->block.len, &f, 1u << 20, 1000, &big, &nul) ||
        h->nreqs == FAKE_H2_REQS) {
        au_headers_free(&f);
        return;
    }
    FakeH2Req *rq = &h->reqs[h->nreqs++];
    memset(rq, 0, sizeof *rq);
    au_headers_init(&rq->fields);
    au_buf_init(&rq->body);
    rq->stream = c->block_stream;
    rq->conn = ci;
    for (size_t i = 0; i < f.n; i++) {
        const char *n = f.items[i].name, *v = f.items[i].value;
        if (!strcmp(n, ":method"))
            snprintf(rq->method, sizeof rq->method, "%s", v);
        else if (!strcmp(n, ":path"))
            snprintf(rq->path, sizeof rq->path, "%s", v);
        else if (!strcmp(n, ":authority"))
            snprintf(rq->authority, sizeof rq->authority, "%s", v);
        else
            au_headers_add(&rq->fields, n, v);
    }
    au_headers_free(&f);
    au_buf_clear(&c->block);
    if (c->block_end)
        answer(h, rq, out);
}

static void raw(void *ctx, const void *key, AuBuf *in, AuBuf *out, bool *closed)
{
    FakeH2 *h = ctx;
    FakeH2Conn *c = conn_for(h, key);
    if (!c)
        return;
    int ci = (int)(c - h->conns);
    if (!c->preface) {
        static const char pre[] = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";
        if (in->len < 24)
            return;
        if (memcmp(in->data, pre, 24)) {
            h->bad_preface = true;
            *closed = true;
            in->len = 0;
            return;
        }
        memmove(in->data, in->data + 24, in->len - 24);
        in->len -= 24;
        c->preface = true;
    }
    if (!c->sent_settings) {
        uint8_t s[6] = {0, 3, 0, 0, 0, 0};
        put32(s + 2, h->max_streams);
        frame(out, 0x4, 0, 0, s, h->max_streams ? 6 : 0);
        c->sent_settings = true;
    }
    size_t pos = 0;
    while (in->len - pos >= 9) {
        const uint8_t *f = (const uint8_t *)in->data + pos;
        uint32_t len = ((uint32_t)f[0] << 16) | ((uint32_t)f[1] << 8) | f[2];
        if (in->len - pos - 9 < len)
            break;
        uint8_t type = f[3], flags = f[4];
        uint32_t sid = (((uint32_t)f[5] << 24) | ((uint32_t)f[6] << 16) | ((uint32_t)f[7] << 8) | f[8]) & 0x7fffffffu;
        const uint8_t *p = f + 9;
        pos += 9 + len;
        switch (type) {
        case 0x4:
            if (!(flags & 1))
                frame(out, 0x4, 1, 0, NULL, 0);
            else
                c->settings_acked = true;
            break;
        case 0x1:
        case 0x9:
            if (type == 0x1) {
                au_buf_clear(&c->block);
                c->block_stream = sid;
                c->block_end = (flags & 1) != 0;
            }
            au_buf_append(&c->block, p, len);
            if (flags & 4)
                block_done(h, c, ci, out);
            break;
        case 0x0: {
            FakeH2Req *rq = req_for(h, ci, sid);
            if (rq) {
                au_buf_append(&rq->body, p, len);
                if (flags & 1)
                    answer(h, rq, out);
            }
            break;
        }
        case 0x3: {
            h->rsts++;
            FakeH2Req *rq = req_for(h, ci, sid);
            if (rq)
                rq->cancelled = true;
            break;
        }
        case 0x6:
            if (!(flags & 1) && len == 8) {
                frame(out, 0x6, 1, 0, p, 8);
                h->pings_acked++;
            }
            break;
        case 0x8:
            h->window_updates++;
            break;
        default:
            break;
        }
    }
    memmove(in->data, in->data + pos, in->len - pos);
    in->len -= pos;
}

void fake_h2_attach(FakeH2 *h, FakeServer *s)
{
    s->raw = raw;
    s->raw_ctx = h;
}
