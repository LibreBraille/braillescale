/* Exercise expiry before daemon/status I/O, including an unavailable daemon. */
#define main bs_controller_entry
#include "../source/controller.c"
#undef main
#include <assert.h>
int main(void) {
    supervisor v = {0};
    v.s.read_only = 1;
    v.s.state = BS_NEEDS_LOGIN;
    v.auth_started = (time_t)(bs_monotonic_ms() / 1000) - 601;
    strcpy(v.s.auth_url, "https://login.tailscale.com/a/expired-fixture");
    strcpy(v.session_url, v.s.auth_url);
    refresh(&v);
    assert(!v.s.auth_url[0]);
    assert(!v.session_url[0]);
    assert(!v.auth_started);
    assert(v.s.error == ETIMEDOUT);
    assert(v.s.state == BS_STOPPED);
    puts("controller: expiry is enforced independently of LocalAPI availability");
    return 0;
}
