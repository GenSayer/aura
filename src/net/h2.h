/* HTTP/2 client (RFC 9113) and HPACK (RFC 7541), sans I/O: it consumes
 * the bytes a connection received, queues the bytes to send into an
 * AuBuf, and never touches a socket.
 *
 *     AuH2 *h = au_h2_new(&out);            after ALPN chose "h2"
 *     AuH2Stream *s = au_h2_open(h, "GET", "https", "example.com", "/",
 *                                &fields, true, &out);
 *     on input:  au_h2_feed(h, data, len, &used, &out)   (keep the rest)
 *     then, per stream: while ((e = au_h2_poll(h, s, &ev, &out)) != AU_H2_NONE) ...
 *     au_h2_close(h, s, &out)                when done with the stream
 *
 * Server push is refused (SETTINGS_ENABLE_PUSH 0). The request side never
 * uses the dynamic table or Huffman coding; the response side decodes
 * both. Interim (1xx) responses are skipped; trailers are decoded and
 * dropped.
 *
 * Limits, since the peer controls every length: frames at most 16 KB (our
 * SETTINGS_MAX_FRAME_SIZE); a header block (HEADERS and CONTINUATION)
 * at most AU_HTTP_MAX_HEADER_BYTES on the wire, and its decoded fields
 * at most that size and AU_HTTP_MAX_HEADERS in number (a larger one
 * fails its stream, not the connection, since the block is still decoded
 * to keep the HPACK table in step); the HPACK table at most 4 KB; at most
 * AU_H2_MAX_STREAMS streams at once; received data never beyond the
 * windows we gave (AU_H2_STREAM_WINDOW per stream), so a stream buffers at
 * most that much while its reader does not poll. */
#ifndef AURA_NET_H2_H
#define AURA_NET_H2_H

#include "headers.h"
#include "http_parse.h"

#define AU_H2_MAX_STREAMS 32
#define AU_H2_STREAM_WINDOW (128u * 1024)
#define AU_H2_CONN_WINDOW (1024u * 1024)

typedef struct AuH2 AuH2;
typedef struct AuH2Stream AuH2Stream;

typedef enum {
    AU_H2_NONE,    /* nothing for now */
    AU_H2_HEADERS, /* the final response head: au_h2_status, au_h2_headers */
    AU_H2_DATA,    /* ev->data, ev->len: body bytes, valid until the next call */
    AU_H2_END,     /* the response is complete */
    AU_H2_RESET    /* the stream failed: au_h2_stream_error, au_h2_retryable */
} AuH2Event;

/* Starts HTTP/2 on a connection: queues the client preface, SETTINGS and
 * a WINDOW_UPDATE for the connection into out. */
AuH2 *au_h2_new(AuBuf *out);
void au_h2_free(AuH2 *h);

/* Takes received bytes: consumes whole frames (*used) and leaves a
 * partial one for the next call with more. Replies (SETTINGS and PING
 * acknowledgements, window updates) go into out. Returns false on a
 * connection error, after queuing a GOAWAY: the connection is then dead
 * and every stream reports AU_H2_RESET. */
bool au_h2_feed(AuH2 *h, const uint8_t *data, size_t len, size_t *used, AuBuf *out);

bool au_h2_dead(const AuH2 *h);    /* a connection error happened */
bool au_h2_closing(const AuH2 *h); /* the server sent GOAWAY: no new streams */
const char *au_h2_error(const AuH2 *h);
int au_h2_streams(const AuH2 *h);  /* streams open (not yet closed with au_h2_close) */
/* Whether a new stream may be opened now (not dead or closing, under the
 * server's and our stream limits). */
bool au_h2_can_open(const AuH2 *h);

/* Opens a stream and queues its request head. fields are the request's
 * other header fields; names are sent lowercased, and fields HTTP/2
 * forbids (Connection, Keep-Alive, Proxy-Connection, Transfer-Encoding,
 * Upgrade, Host, TE other than "trailers") are left out. end_stream: no
 * body follows. Returns NULL when au_h2_can_open is false. */
AuH2Stream *au_h2_open(AuH2 *h, const char *method, const char *scheme, const char *authority, const char *path,
                       const AuHeaders *fields, bool end_stream, AuBuf *out);
/* How many body bytes the stream may send now (flow control); 0 after
 * its end was sent or once it failed. */
size_t au_h2_send_room(const AuH2 *h, const AuH2Stream *s);
/* Queues body bytes (len at most au_h2_send_room), and with end the end
 * of the body (len may be 0 then). */
void au_h2_send(AuH2 *h, AuH2Stream *s, const uint8_t *data, size_t len, bool end, AuBuf *out);

/* The stream's next event. AU_H2_DATA hands out what has arrived, and
 * the window it frees is given back to the server (through out). */
AuH2Event au_h2_poll(AuH2 *h, AuH2Stream *s, AuHttpEvent *ev, AuBuf *out);
int au_h2_status(const AuH2Stream *s);
const AuHeaders *au_h2_headers(const AuH2Stream *s);
const char *au_h2_stream_error(const AuH2Stream *s);
/* After AU_H2_RESET: the server did not process the request (it refused
 * the stream, or its GOAWAY came before the stream), so it may be sent
 * again on another connection. */
bool au_h2_retryable(const AuH2Stream *s);
/* Whether the stream reached AU_H2_END or AU_H2_RESET. */
bool au_h2_finished(const AuH2Stream *s);

/* Forgets the stream; one still running is cancelled (RST_STREAM). */
void au_h2_close(AuH2 *h, AuH2Stream *s, AuBuf *out);

/* HPACK on its own, for the tests and the fuzzer. A decoder keeps the
 * dynamic table between blocks of one connection. au_hpack_decode
 * appends the block's fields to out (at most max_bytes counted as RFC
 * 9113 does, and max_fields) and returns false when the block is
 * malformed; *too_large is set when fields were dropped for the limits,
 * *nul when a field held a NUL byte (dropped too: RFC 9113 calls such a
 * message malformed). */
typedef struct AuHpack AuHpack;
AuHpack *au_hpack_new(void);
void au_hpack_free(AuHpack *d);
bool au_hpack_decode(AuHpack *d, const uint8_t *p, size_t len, AuHeaders *out, size_t max_bytes, size_t max_fields,
                     bool *too_large, bool *nul);
/* The dynamic table's current size in bytes (RFC 7541 section 4.1). */
size_t au_hpack_table_size(const AuHpack *d);
/* Decodes a Huffman-coded string (RFC 7541 section 5.2) into out, and
 * encodes one (for the tests). */
bool au_hpack_huffman_decode(const uint8_t *p, size_t len, AuBuf *out);
void au_hpack_huffman_encode(const uint8_t *p, size_t len, AuBuf *out);

#endif
