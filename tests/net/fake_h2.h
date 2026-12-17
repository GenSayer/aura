/* A scripted HTTP/2 server for the fake transport (fakenet.h): set it as
 * a FakeServer's raw handler with fake_h2_attach. It reads the client
 * preface, sends SETTINGS, decodes each request's header block with
 * Aura's own HPACK decoder (the client never uses the dynamic table), and
 * answers by path from its routes, each answer whole and at once. */
#ifndef AURA_TEST_FAKE_H2_H
#define AURA_TEST_FAKE_H2_H

#include "fakenet.h"

#define FAKE_H2_ROUTES 16
#define FAKE_H2_REQS 32
#define FAKE_H2_CONNS 8

typedef struct FakeH2Route {
    const char *path;
    int status;
    const char *fields; /* "name: value\n" lines, lowercase names */
    const char *body;
    bool refuse;        /* RST_STREAM REFUSED_STREAM instead of an answer */
    bool silent;        /* never answer */
    int uses;
} FakeH2Route;

typedef struct FakeH2Req {
    char method[16], path[256], authority[128];
    AuHeaders fields;
    AuBuf body;
    uint32_t stream;
    int conn; /* index of the connection it came on */
    bool cancelled; /* the client sent RST_STREAM for it */
} FakeH2Req;

typedef struct FakeH2Conn {
    const void *key;
    bool preface, sent_settings, settings_acked;
    struct AuHpack *dec;
    AuBuf block;
    uint32_t block_stream;
    bool block_end;
    int open_reqs[FAKE_H2_REQS]; /* request index by slot, -1 when free */
} FakeH2Conn;

typedef struct FakeH2 {
    FakeH2Route routes[FAKE_H2_ROUTES];
    int nroutes;
    FakeH2Req reqs[FAKE_H2_REQS];
    int nreqs;
    FakeH2Conn conns[FAKE_H2_CONNS];
    int nconns;
    uint32_t max_streams; /* SETTINGS_MAX_CONCURRENT_STREAMS sent, 0 for none */
    bool bad_preface;     /* a client preface was wrong */
    int pings_acked, window_updates, rsts;
} FakeH2;

void fake_h2_init(FakeH2 *h);
void fake_h2_free(FakeH2 *h);
void fake_h2_attach(FakeH2 *h, FakeServer *s);
FakeH2Route *fake_h2_route(FakeH2 *h, const char *path, int status, const char *fields, const char *body);

#endif
