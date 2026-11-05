#ifndef BRAILLESCALE_CONTROL_H
#define BRAILLESCALE_CONTROL_H
#include <stddef.h>
#include <stdint.h>
#define BS_URL_MAX 512
#define BS_PASSWORD_MAX 128
#define BS_MESSAGE_MAX 160
#define BS_CONTROL_SOCKET "/run/braillescale/control.sock"
#define BS_CONTROLLER "/mnt/user/.owner-apps/braillescale/bin/controller"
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
    BS_SHARING,
    BS_READ_ONLY,
    BS_PASSWORD,
    BS_EXPORT_INTERNAL,
    BS_EXPORT_USB,
    BS_EXPORT_SD,
    BS_CANCEL_LOGIN,
    BS_SHUTDOWN
} bs_action;
typedef struct {
    bs_state state;
    int busy, sharing, read_only, password_set, debug_allowed, ssh_forwarded;
    int error; /* errno-style; message never contains a secret */
    unsigned auth_seconds_left;
    char address[64], auth_url[BS_URL_MAX], message[BS_MESSAGE_MAX];
    char export_path[128];
    int passwordless;                     /* explicit tailnet-only guest access; sharing accepts
                                           * password_set || passwordless, neither means unset */
    int network_desired, sharing_desired; /* persisted user choices, distinct
                                           * from current connection/services */
} bs_snapshot;
typedef struct bs_control bs_control;
/* Client only. open/submit/poll never wait for service/network responses.
 * open allocates a client; the first request can start the private controller,
 * which then applies the owner's remembered network/sharing choices.
 * NULL socket_path uses production path; explicit paths are for host tests.
 * submit returns 0 or -1 (errno=EBUSY/EINVAL/etc). value is boolean except
 * BS_PASSWORD takes 1..128 ASCII bytes (33..126 excluding colon) in secret;
 * an explicitly submitted empty string selects passwordless tailnet access.
 * The secret is sent over a root-only Unix socket, never argv or logs.
 * poll returns 1 for a new snapshot, 0 while pending, -1 for transport failure.
 * Call refresh every 2 seconds when idle; controller monitors independently.
 * close ends only this UI session: enabled services persist after Home.
 * CONNECT remembers network ON; DISCONNECT/CANCEL remember network OFF and
 * preserve the sharing choice. SHARING remembers its choice even while offline.
 * SHUTDOWN stops the supervisor for maintenance without changing those choices.
 */
bs_control *bs_control_open(const char *socket_path);
void bs_control_close(bs_control *control);
int bs_control_submit(bs_control *control, bs_action action, int value, const char *secret);
int bs_control_poll(bs_control *control);
const bs_snapshot *bs_control_snapshot(const bs_control *control);
/* Pure bounded decoder and strict URL check, shared with host tests. */
int bs_status_decode(const char *json, size_t length, bs_snapshot *snapshot);
int bs_auth_url_valid(const char *url);
/* Internal LocalAPI transport; no HTTP response/URL logging. */
int bs_localapi(const char *socket_path, const char *method, const char *path, const char *body,
                const char *etag, char *response, size_t capacity, char *new_etag,
                size_t etag_capacity);
/* Private protocol: fixed-size, bounded, same-build local processes only. */
#define BS_WIRE_MAGIC 0x42534331u
typedef struct {
    uint32_t magic;
    int32_t action, value;
    char secret[BS_PASSWORD_MAX + 1];
} bs_request;
typedef struct {
    uint32_t magic;
    bs_snapshot snapshot;
} bs_response;
#endif
