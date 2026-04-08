#include <event2/event.h>
#include <event2/http.h>
#include <event2/buffer.h>
#include <event2/util.h>

#include <valkey/valkey.h>
#include <valkey/adapters/libevent.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct event_base *base;
static valkeyAsyncContext *vk_ctx;

/* ---------- Reply → HTTP buffer ---------- */
static void reply_to_buffer(struct evbuffer *buf, valkeyReply *reply) {
    if (!reply) {
        evbuffer_add_printf(buf, "(null)");
        return;
    }

    switch (reply->type) {
        case VALKEY_REPLY_STRING:
        case VALKEY_REPLY_STATUS:
            evbuffer_add(buf, reply->str, reply->len);
            break;
        case VALKEY_REPLY_INTEGER:
            evbuffer_add_printf(buf, "%lld", reply->integer);
            break;
        case VALKEY_REPLY_NIL:
            evbuffer_add_printf(buf, "(nil)");
            break;
        case VALKEY_REPLY_ERROR:
            evbuffer_add(buf, reply->str, reply->len);
            break;
        default:
            evbuffer_add_printf(buf, "(unsupported)");
    }
}

/* ---------- Callback from Valkey ---------- */
static void on_valkey_reply(valkeyAsyncContext *c, void *r, void *privdata) {
    struct evhttp_request *req = privdata;
    valkeyReply *reply = r;

    struct evbuffer *buf = evbuffer_new();

    if (!buf) {
        evhttp_send_error(req, 500, "OOM");
        return;
    }

    int code = 200;
    const char *msg = "OK";

    if (!reply) {
        code = 502;
        msg = "Valkey error";
        evbuffer_add_printf(buf, "%s", c->errstr);
    } else {
        if (reply->type == VALKEY_REPLY_ERROR) {
            code = 500;
            msg = "Valkey command error";
        }
        reply_to_buffer(buf, reply);
    }

    evhttp_add_header(evhttp_request_get_output_headers(req),
                      "Content-Type", "text/plain");

    evhttp_send_reply(req, code, msg, buf);
    evbuffer_free(buf);
}

/* ---------- HTTP handler ---------- */
static void handle_request(struct evhttp_request *req, void *arg) {

    printf("request received\n");


    (void)arg;

    const char *uri = evhttp_request_get_uri(req);
    struct evhttp_uri *decoded = evhttp_uri_parse(uri);
    const char *path = decoded ? evhttp_uri_get_path(decoded) : NULL;

    if (!path || path[0] == '\0') {
        evhttp_send_error(req, 400, "Missing path");
        if (decoded) evhttp_uri_free(decoded);
        return;
    }

    char *path_decoded = evhttp_uridecode(path, 0, NULL);

    /* Split into argv */
    int argc = 0;
    char *argv[16];  // fixed small buffer for simplicity

    char *saveptr;
    char *token = strtok_r(path_decoded, "/", &saveptr);
    // SET/foo/bar1
    // SET foo bar1

    while (token && argc < 16) {
        argv[argc++] = token;
        token = strtok_r(NULL, "/", &saveptr);
    }

    if (argc == 0) {
        evhttp_send_error(req, 400, "No command");
        free(path_decoded);
        if (decoded) evhttp_uri_free(decoded);
        return;
    }

    /* Async command */
    if (valkeyAsyncCommandArgv(vk_ctx,
                              on_valkey_reply,
                              req,   // <-- passed to callback
                              argc,
                              (const char **)argv,
                              NULL) != VALKEY_OK) {

        evhttp_send_error(req, 500, "Failed to send command");
    }

    /* IMPORTANT: do NOT free req or send reply here */

    free(path_decoded);
    if (decoded) evhttp_uri_free(decoded);
}


/* ---------- Connect callback ---------- */
static void on_connect(valkeyAsyncContext *c, int status) {
    if (status != VALKEY_OK) {
        fprintf(stderr, "Valkey connect error: %s\n", c->errstr);
        exit(1);
    }
    printf("Connected to Valkey\n");
}

/* ---------- Disconnect callback ---------- */
static void on_disconnect(const valkeyAsyncContext *c, int status) {
    printf("Disconnected: %s\n", c->errstr);
    event_base_loopexit(base, NULL);
}

/* ---------- main ---------- */
int main() {
    base = event_base_new();

    /* Create async connection */
    vk_ctx = valkeyAsyncConnect("127.0.0.1", 6379);
    if (vk_ctx->err) {
        printf("Connection error: %s\n", vk_ctx->errstr);
        return 1;
    }

    valkeyLibeventAttach(vk_ctx, base);
    valkeyAsyncSetConnectCallback(vk_ctx, on_connect);
    valkeyAsyncSetDisconnectCallback(vk_ctx, on_disconnect);

    /* HTTP server */
    struct evhttp *http = evhttp_new(base);
    evhttp_bind_socket(http, "0.0.0.0", 9090);
    evhttp_set_gencb(http, handle_request, NULL);

    printf("Listening on port 9090\n");

    event_base_dispatch(base);

    evhttp_free(http);
    event_base_free(base);
    return 0;
}