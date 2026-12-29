#ifndef WEB_H
#define WEB_H

#include <stddef.h>
#include <stdint.h>

enum {
    MODE_DETECT = 0,
    MODE_TCP,
    MODE_HTTP,
    MODE_WS
};

/* Callback hooks into server.c client buffers and command dispatcher. */
typedef int (*web_queue_fn)(int client, const void *data, size_t len);
typedef void (*web_command_fn)(int client, char *line);

/* Detects whether buffered initial bytes belong to HTTP or raw TCP. */
int web_detect_mode(const char *buf, size_t len);

/* Queues an RFC 6455 unmasked server frame (text, pong, close). */
int web_ws_send_frame(int client, uint8_t opcode, const void *data, size_t len, web_queue_fn queue);

/* Processes an HTTP request in buf[0..*used].
 * Returns:
 *   0  need more bytes
 *   1  HTTP response queued (static_fd may be set >= 0; caller marks closing)
 *   2  upgraded to WebSocket (caller switches mode to MODE_WS)
 *  -1  protocol/buffer error (caller marks failed)
 */
int web_handle_http(int client, char *buf, size_t *used, size_t capacity,
                    int *static_fd, web_queue_fn queue);

/* Processes buffered WebSocket frames in buf[0..*used].
 * Stops if *closing, *failed, or *worker >= 0 (e.g. auth worker started).
 */
void web_handle_ws(int client, char *buf, size_t *used, int *closing, int *failed,
                   const int *worker, web_queue_fn queue, web_command_fn dispatch);

#endif
