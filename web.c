#include "web.h"
#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { WS_LINE_MAX = 256, WS_FRAME_MAX = 1024 };

static uint32_t rol32(uint32_t v, unsigned n)
{
    return (v << n) | (v >> (32 - n));
}

static void sha1(const uint8_t *msg, size_t len, uint8_t out[20])
{
    uint32_t h[5] = {0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u};
    size_t total = ((len + 9 + 63) / 64) * 64;
    uint8_t block[64];
    for (size_t off = 0; off < total; off += 64) {
        memset(block, 0, sizeof block);
        for (size_t i = 0; i < 64; i++) {
            size_t pos = off + i;
            if (pos < len) block[i] = msg[pos];
            else if (pos == len) block[i] = 0x80;
        }
        if (off + 64 == total) {
            uint64_t bits = (uint64_t)len * 8;
            for (int i = 0; i < 8; i++) block[56 + i] = (uint8_t)(bits >> (56 - i * 8));
        }
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
                   ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
        for (int i = 16; i < 80; i++)
            w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20)      { f = (b & c) | ((~b) & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d;            k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else             { f = b ^ c ^ d;            k = 0xCA62C1D6u; }
            uint32_t tmp = rol32(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol32(b, 30); b = a; a = tmp;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    for (int i = 0; i < 5; i++) {
        out[i * 4]     = (uint8_t)(h[i] >> 24);
        out[i * 4 + 1] = (uint8_t)(h[i] >> 16);
        out[i * 4 + 2] = (uint8_t)(h[i] >> 8);
        out[i * 4 + 3] = (uint8_t)(h[i]);
    }
}

static void base64_20(const uint8_t in[20], char out[29])
{
    static const char tab[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t j = 0;
    for (size_t i = 0; i < 20; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < 20) v |= (uint32_t)in[i + 1] << 8;
        if (i + 2 < 20) v |= (uint32_t)in[i + 2];
        out[j++] = tab[(v >> 18) & 63];
        out[j++] = tab[(v >> 12) & 63];
        out[j++] = (i + 1 < 20) ? tab[(v >> 6) & 63] : '=';
        out[j++] = (i + 2 < 20) ? tab[v & 63] : '=';
    }
    out[j] = '\0';
}

int web_detect_mode(const char *buf, size_t len)
{
    if (!len) return MODE_DETECT;
    if (buf[0] != 'G' && buf[0] != 'H') return MODE_TCP;
    if (buf[0] == 'G') {
        if (len >= 4) return memcmp(buf, "GET ", 4) == 0 ? MODE_HTTP : MODE_TCP;
        return memchr(buf, '\n', len) ? MODE_TCP : MODE_DETECT;
    }
    if (len >= 5) return memcmp(buf, "HEAD ", 5) == 0 ? MODE_HTTP : MODE_TCP;
    return memchr(buf, '\n', len) ? MODE_TCP : MODE_DETECT;
}

int web_ws_send_frame(int client, uint8_t opcode, const void *data, size_t len, web_queue_fn queue)
{
    uint8_t hdr[4];
    size_t hlen;
    hdr[0] = (uint8_t)(0x80u | (opcode & 0x0Fu));
    if (len < 126) {
        hdr[1] = (uint8_t)len;
        hlen = 2;
    } else if (len <= 65535) {
        hdr[1] = 126;
        hdr[2] = (uint8_t)(len >> 8);
        hdr[3] = (uint8_t)(len & 0xFFu);
        hlen = 4;
    } else {
        return -1;
    }
    if (queue(client, hdr, hlen) < 0) return -1;
    if (len && queue(client, data, len) < 0) return -1;
    return 0;
}

static int http_error(int client, const char *status, const char *body, web_queue_fn queue)
{
    char resp[512];
    int n = snprintf(resp, sizeof resp,
                     "HTTP/1.1 %s\r\n"
                     "Content-Type: text/plain; charset=utf-8\r\n"
                     "Content-Length: %zu\r\n"
                     "X-Content-Type-Options: nosniff\r\n"
                     "Connection: close\r\n\r\n%s",
                     status, strlen(body), body);
    if (n < 0 || (size_t)n >= sizeof resp) return -1;
    return queue(client, resp, (size_t)n) < 0 ? -1 : 1;
}

static int find_header_end(const char *buf, size_t len, size_t *end_pos)
{
    for (size_t i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n') {
            *end_pos = i + 4;
            return 1;
        }
    }
    return 0;
}

static int copy_header(const char *hdrs, const char *name, char *out, size_t cap)
{
    size_t nlen = strlen(name);
    const char *p = hdrs;
    while (*p) {
        const char *eol = strstr(p, "\r\n");
        if (!eol || eol == p) break;
        if ((size_t)(eol - p) > nlen && strncasecmp(p, name, nlen) == 0 && p[nlen] == ':') {
            const char *v = p + nlen + 1;
            while (v < eol && (*v == ' ' || *v == '\t')) v++;
            const char *end = eol;
            while (end > v && (end[-1] == ' ' || end[-1] == '\t')) end--;
            size_t vlen = (size_t)(end - v);
            if (vlen >= cap) return -1;
            memcpy(out, v, vlen);
            out[vlen] = '\0';
            return 1;
        }
        p = eol + 2;
    }
    return 0;
}

static int header_has_token(const char *value, const char *token)
{
    size_t tlen = strlen(token);
    const char *p = value;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        const char *start = p;
        while (*p && *p != ',' && *p != ' ' && *p != '\t') p++;
        if ((size_t)(p - start) == tlen && strncasecmp(start, token, tlen) == 0) return 1;
    }
    return 0;
}

static int origin_matches_host(const char *origin, const char *host)
{
    const char *scheme = strstr(origin, "://");
    if (!scheme || !*host) return 0;
    const char *start = scheme + 3;
    const char *end = start;
    while (*end && *end != '/') end++;
    size_t olen = (size_t)(end - start);
    return olen == strlen(host) && strncasecmp(start, host, olen) == 0;
}

int web_handle_http(int client, char *buf, size_t *used, size_t capacity,
                    int *static_fd, web_queue_fn queue)
{
    size_t req_len = 0;
    if (!find_header_end(buf, *used, &req_len)) {
        if (*used >= capacity)
            return http_error(client, "431 Request Header Fields Too Large", "Headers too large\n", queue);
        return 0;
    }

    /* Copy headers to a NUL-terminated local scratch buffer without altering pipelined bytes. */
    char raw[8192 + 1];
    if (req_len >= sizeof raw)
        return http_error(client, "431 Request Header Fields Too Large", "Headers too large\n", queue);
    memcpy(raw, buf, req_len);
    raw[req_len] = '\0';

    char *first_eol = strstr(raw, "\r\n");
    if (!first_eol) return http_error(client, "400 Bad Request", "Bad request\n", queue);
    *first_eol = '\0';
    const char *headers = first_eol + 2;

    char *sp1 = strchr(raw, ' ');
    char *sp2 = sp1 ? strchr(sp1 + 1, ' ') : NULL;
    if (!sp1 || !sp2 || strncmp(sp2 + 1, "HTTP/1.", 7) != 0)
        return http_error(client, "400 Bad Request", "Bad request line\n", queue);
    *sp1 = '\0';
    *sp2 = '\0';
    const char *method = raw;
    char *target = sp1 + 1;
    char *q = strchr(target, '?');
    if (q) *q = '\0';

    int is_get = strcmp(method, "GET") == 0;
    int is_head = strcmp(method, "HEAD") == 0;
    if (!is_get && !is_head)
        return http_error(client, "405 Method Not Allowed", "Only GET and HEAD are supported\n", queue);

    if (strcmp(target, "/ws") == 0) {
        if (!is_get) return http_error(client, "405 Method Not Allowed", "GET required\n", queue);
        char upgrade[64] = {0}, conn[128] = {0}, key[128] = {0}, host[128] = {0}, origin[256] = {0}, ver[16] = {0};
        if (copy_header(headers, "Upgrade", upgrade, sizeof upgrade) <= 0 ||
            copy_header(headers, "Connection", conn, sizeof conn) <= 0 ||
            copy_header(headers, "Sec-WebSocket-Key", key, sizeof key) <= 0 ||
            !header_has_token(upgrade, "websocket") ||
            !header_has_token(conn, "upgrade") || !*key) {
            return http_error(client, "400 Bad Request", "Invalid WebSocket upgrade\n", queue);
        }
        if (copy_header(headers, "Sec-WebSocket-Version", ver, sizeof ver) > 0 && strcmp(ver, "13") != 0)
            return http_error(client, "426 Upgrade Required", "WebSocket version 13 required\n", queue);
        if (copy_header(headers, "Origin", origin, sizeof origin) > 0) {
            if (copy_header(headers, "Host", host, sizeof host) <= 0 || !origin_matches_host(origin, host))
                return http_error(client, "403 Forbidden", "Cross-origin WebSocket rejected\n", queue);
        }

        static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        char seed[256];
        int slen = snprintf(seed, sizeof seed, "%s%s", key, guid);
        if (slen < 0 || (size_t)slen >= sizeof seed) return -1;
        uint8_t digest[20];
        char accept_key[29];
        sha1((const uint8_t *)seed, (size_t)slen, digest);
        base64_20(digest, accept_key);

        char resp[256];
        int rlen = snprintf(resp, sizeof resp,
                            "HTTP/1.1 101 Switching Protocols\r\n"
                            "Upgrade: websocket\r\n"
                            "Connection: Upgrade\r\n"
                            "Sec-WebSocket-Accept: %s\r\n\r\n",
                            accept_key);
        if (rlen < 0 || (size_t)rlen >= sizeof resp) return -1;
        if (queue(client, resp, (size_t)rlen) < 0) return -1;

        *used -= req_len;
        memmove(buf, buf + req_len, *used);
        explicit_bzero(buf + *used, req_len);
        return 2;
    }

    static const struct {
        const char *route;
        const char *file;
        const char *mime;
    } routes[] = {
        {"/",            "web/index.html",  "text/html; charset=utf-8"},
        {"/index.html",  "web/index.html",  "text/html; charset=utf-8"},
        {"/style.css",   "web/style.css",   "text/css; charset=utf-8"},
        {"/app.js",      "web/app.js",      "text/javascript; charset=utf-8"},
        {"/favicon.svg", "web/favicon.svg", "image/svg+xml"}
    };

    const char *filepath = NULL, *mime = NULL;
    for (size_t i = 0; i < sizeof routes / sizeof routes[0]; i++) {
        if (strcmp(target, routes[i].route) == 0) {
            filepath = routes[i].file;
            mime = routes[i].mime;
            break;
        }
    }
    if (!filepath) return http_error(client, "404 Not Found", "Not found\n", queue);

    int fd = open(filepath, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) < 0 || !S_ISREG(st.st_mode)) {
        if (fd >= 0) close(fd);
        return http_error(client, "404 Not Found", "Static asset unavailable\n", queue);
    }

    char resp[512];
    int rlen = snprintf(resp, sizeof resp,
                        "HTTP/1.1 200 OK\r\n"
                        "Content-Type: %s\r\n"
                        "Content-Length: %lld\r\n"
                        "Cache-Control: no-cache\r\n"
                        "X-Content-Type-Options: nosniff\r\n"
                        "Connection: close\r\n\r\n",
                        mime, (long long)st.st_size);
    if (rlen < 0 || (size_t)rlen >= sizeof resp || queue(client, resp, (size_t)rlen) < 0) {
        close(fd);
        return -1;
    }
    if (is_get && st.st_size > 0) *static_fd = fd;
    else close(fd);

    *used = 0;
    explicit_bzero(buf, req_len);
    return 1;
}

void web_handle_ws(int client, char *buf, size_t *used, int *closing, int *failed,
                   const int *worker, web_queue_fn queue, web_command_fn dispatch)
{
    while (*used >= 2 && !*closing && !*failed && *worker < 0) {
        const uint8_t *b = (const uint8_t *)buf;
        int fin = (b[0] & 0x80u) != 0;
        int rsv = (b[0] & 0x70u) != 0;
        uint8_t opcode = b[0] & 0x0Fu;
        int masked = (b[1] & 0x80u) != 0;
        size_t plen = b[1] & 0x7Fu;
        size_t hdr = 2;

        /* shortcut: reject fragmented WS frames; quiz commands are short single frames. */
        if (rsv || !masked || !fin || plen == 127) {
            (void)web_ws_send_frame(client, 0x8, "\x03\xEA", 2, queue);
            *closing = 1;
            return;
        }
        if (plen == 126) {
            if (*used < 4) return;
            plen = ((size_t)b[2] << 8) | (size_t)b[3];
            hdr = 4;
        }
        if (plen > WS_FRAME_MAX) {
            (void)web_ws_send_frame(client, 0x8, "\x03\xF1", 2, queue);
            *closing = 1;
            return;
        }
        if (*used < hdr + 4 + plen) return;

        uint8_t mask[4];
        memcpy(mask, b + hdr, 4);
        char payload[WS_FRAME_MAX + 1];
        for (size_t i = 0; i < plen; i++)
            payload[i] = (char)(b[hdr + 4 + i] ^ mask[i & 3]);
        payload[plen] = '\0';

        size_t consumed = hdr + 4 + plen;
        *used -= consumed;
        memmove(buf, buf + consumed, *used);
        explicit_bzero(buf + *used, consumed);

        if (opcode == 0x8) {
            (void)web_ws_send_frame(client, 0x8, "", 0, queue);
            *closing = 1;
            explicit_bzero(payload, sizeof payload);
            return;
        }
        if (opcode == 0x9) {
            if (plen > 125) {
                *failed = 1;
            } else if (web_ws_send_frame(client, 0xA, payload, plen, queue) < 0) {
                *failed = 1;
            }
            explicit_bzero(payload, sizeof payload);
            continue;
        }
        if (opcode == 0xA) {
            explicit_bzero(payload, sizeof payload);
            continue;
        }
        if (opcode != 0x1) {
            (void)web_ws_send_frame(client, 0x8, "\x03\xEB", 2, queue);
            *closing = 1;
            explicit_bzero(payload, sizeof payload);
            return;
        }

        while (plen > 0 && (payload[plen - 1] == '\n' || payload[plen - 1] == '\r'))
            payload[--plen] = '\0';
        int ok = plen <= WS_LINE_MAX;
        for (size_t i = 0; ok && i < plen; i++)
            ok = (unsigned char)payload[i] >= 32 && (unsigned char)payload[i] <= 126;
        if (!ok) {
            if (web_ws_send_frame(client, 0x1, "ERR BAD_LINE", 12, queue) < 0) *failed = 1;
        } else {
            dispatch(client, payload);
        }
        explicit_bzero(payload, sizeof payload);
    }
}
