#ifndef BRAILLESCALE_CONTROL_H
#define BRAILLESCALE_CONTROL_H
#include <stddef.h>
#include <stdint.h>
#define BS_URL_MAX 512
#define BS_MESSAGE_MAX 160
#define BS_CONTROL_SOCKET "/run/braillescale/control.sock"
#define BS_CONTROLLER "/opt/lib/braillescale/bin/controller"
typedef enum {
    BS_STOPPED,
    BS_STARTING,
    BS_NEEDS_LOGIN,
    BS_CONNECTED,
    BS_OFFLINE,
    BS_ERROR
} bs_state;
typedef enum {
    BS_REFRESH,
    BS_CONNECT,
    BS_DISCONNECT,
    BS_EXPORT_INTERNAL,
    BS_EXPORT_USB,
    BS_EXPORT_SD,
    BS_CANCEL_LOGIN,
    BS_SHUTDOWN
} bs_action;
typedef struct {
    bs_state state;
    int busy, debug_allowed, ssh_forwarded;
    int error; /* errno value */
    unsigned auth_seconds_left;
    char address[64], auth_url[BS_URL_MAX], message[BS_MESSAGE_MAX];
    char export_path[128];
    /* The saved choice. It can differ from the current connection state. */
    int network_desired;
} bs_snapshot;
typedef struct bs_control bs_control;
/* UI client for the controller. open, submit and poll never wait on the
 * controller or the network.
 *
 * bs_control_open allocates a client. If the controller is not running, the
 * first request starts it, and it then reconnects if the user left it
 * connected. A NULL socket_path uses the production socket; host tests pass
 * their own path.
 *
 * bs_control_submit returns 0, or -1 with errno set (EBUSY, EINVAL and
 * others).
 *
 * bs_control_poll returns 1 for a new snapshot, 0 while the request is
 * pending, and -1 if the transport failed. Send BS_REFRESH every 2 seconds
 * while idle; the controller also checks state on its own.
 *
 * bs_control_close ends only this UI session. Tailscale keeps running after
 * the user presses Home.
 *
 * BS_CONNECT saves network on. BS_DISCONNECT and BS_CANCEL_LOGIN save network
 * off. BS_SHUTDOWN stops the controller for maintenance and leaves the saved
 * choice alone.
 */
bs_control *bs_control_open(const char *socket_path);
void bs_control_close(bs_control *control);
int bs_control_submit(bs_control *control, bs_action action);
int bs_control_poll(bs_control *control);
const bs_snapshot *bs_control_snapshot(const bs_control *control);
/* Pure, bounded parsers, also called directly by the host tests. */
int bs_status_decode(const char *json, size_t length, bs_snapshot *snapshot);
int bs_auth_url_valid(const char *url);
/* Small HTTP client for the tailscaled LocalAPI socket. It never logs
 * responses or URLs. */
int bs_localapi(const char *socket_path, const char *method, const char *path, const char *body,
                const char *etag, char *response, size_t capacity, char *new_etag,
                size_t etag_capacity);
/* Wire format between the UI and the controller. The structs travel as raw
 * fixed-size bytes, so both ends must come from the same build. */
#define BS_WIRE_MAGIC 0x42534332u
typedef struct {
    uint32_t magic;
    int32_t action;
} bs_request;
typedef struct {
    uint32_t magic;
    bs_snapshot snapshot;
} bs_response;
#endif
