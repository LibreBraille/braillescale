#include "ui.h"
#include "fake_app.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static BsUi ui;
static BsUiData data;

static BsUiAction event(BreadEvent e) { return bs_ui_event(&ui, &e, &data); }
static BsUiAction activate(uint32_t screen, uint32_t id) { return event(fake_activate(screen, id)); }
static const char *text(uint32_t screen, uint32_t id) { return fake_row(screen, id)->text; }
static void start(void) {
    fake_reset();
    memset(&data, 0, sizeof(data));
    strcpy(data.status, "not connected");
    assert(!bs_ui_open(&ui, fake_app(), 20, &data));
}

static void root_list(void) {
    start();
    FakeScreen *root = fake_screen(BS_SCREEN_ROOT);
    assert(root->count == 4);
    assert(root->rows[0].id == BS_ROW_STATUS && root->rows[0].kind == FAKE_STATUS);
    assert(root->rows[1].id == BS_ROW_CONNECTION && root->rows[1].kind == FAKE_ROW);
    assert(root->rows[2].id == BS_ROW_SSH && root->rows[2].kind == FAKE_STATUS);
    assert(root->rows[3].id == BS_ROW_HELP && root->rows[3].kind == FAKE_ROW);
    assert(!strcmp(root->rows[0].text, "not connected"));
    assert(!strcmp(text(BS_SCREEN_ROOT, BS_ROW_CONNECTION), "connect"));
    assert(!strcmp(text(BS_SCREEN_ROOT, BS_ROW_SSH), "SSH: connect to check"));
    assert(activate(BS_SCREEN_ROOT, BS_ROW_CONNECTION) == BA_CONNECT);
    assert(activate(BS_SCREEN_ROOT, BS_ROW_STATUS) == BA_NONE);

    data.connecting = 1; bs_ui_update(&ui, &data);
    assert(!strcmp(text(BS_SCREEN_ROOT, BS_ROW_CONNECTION), "cancel connection"));
    assert(activate(BS_SCREEN_ROOT, BS_ROW_CONNECTION) == BA_DISCONNECT);

    strcpy(data.status, "connected"); strcpy(data.hostname, "reader"); strcpy(data.address, "100.64.0.1");
    data.connected = 1; data.debug = 1;
    bs_ui_update(&ui, &data);
    assert(!strcmp(text(BS_SCREEN_ROOT, BS_ROW_STATUS), "connected: reader (100.64.0.1)"));
    assert(fake_row(BS_SCREEN_ROOT, BS_ROW_STATUS)->announced == 1);
    assert(!strcmp(text(BS_SCREEN_ROOT, BS_ROW_CONNECTION), "disconnect"));
    assert(!strcmp(text(BS_SCREEN_ROOT, BS_ROW_SSH), "SSH: on, devDebug enabled"));
    bs_ui_update(&ui, &data);
    assert(fake_row(BS_SCREEN_ROOT, BS_ROW_STATUS)->announced == 1); /* unchanged text is not spoken again */
    data.debug = 0; bs_ui_update(&ui, &data);
    assert(!strcmp(text(BS_SCREEN_ROOT, BS_ROW_SSH), "SSH: off, needs devDebug"));
    assert(activate(BS_SCREEN_ROOT, BS_ROW_CONNECTION) == BA_DISCONNECT);

    activate(BS_SCREEN_ROOT, BS_ROW_HELP);
    assert(fake_top() == BS_SCREEN_HELP && fake_screen(BS_SCREEN_HELP)->kind == FAKE_DOCUMENT);
    assert(strstr(fake_screen(BS_SCREEN_HELP)->text, "Tailscale network"));
    event(fake_close(BS_SCREEN_HELP));
    assert(!bs_ui_is_open(&ui, BS_SCREEN_HELP));
}

static void sign_in(void) {
    start();
    strcpy(data.auth_url, "https://login.tailscale.com/a/abcdefghijklmnopqrstuvwxyz");
    data.connecting = 1;
    bs_ui_update(&ui, &data);
    assert(!strcmp(text(BS_SCREEN_ROOT, BS_ROW_CONNECTION), "sign in"));
    assert(activate(BS_SCREEN_ROOT, BS_ROW_CONNECTION) == BA_NONE);
    assert(fake_top() == BS_SCREEN_SIGN_IN && fake_screen(BS_SCREEN_SIGN_IN)->count == 5);
    assert(activate(BS_SCREEN_SIGN_IN, BS_ROW_SAVE_INTERNAL) == BA_EXPORT_INTERNAL);
    assert(activate(BS_SCREEN_SIGN_IN, BS_ROW_SAVE_USB) == BA_EXPORT_USB);
    assert(activate(BS_SCREEN_SIGN_IN, BS_ROW_SAVE_SD) == BA_EXPORT_SD);
    assert(activate(BS_SCREEN_SIGN_IN, BS_ROW_CANCEL_SIGN_IN) == BA_DISCONNECT);

    /* The link is drawn in computer braille and panned a display at a time. */
    activate(BS_SCREEN_SIGN_IN, BS_ROW_LINK);
    assert(fake_top() == BS_SCREEN_LINK && fake_screen(BS_SCREEN_LINK)->kind == FAKE_SURFACE);
    bs_ui_draw(&ui, &data);
    assert(fake.presents == 1 && fake.frame_computer && !strcmp(fake.frame, data.auth_url) && fake.frame_pan == 0);
    bs_ui_draw(&ui, &data);
    assert(fake.presents == 1);
    BrtInput pan = {.kind = BRT_INPUT_COMMAND, .command = BRT_COMMAND_PAN_LEFT};
    bs_ui_input(&ui, &pan);
    assert(fake.feedback == 21 && fake.feedbacks == 1);
    pan.command = BRT_COMMAND_PAN_RIGHT;
    for (int i = 0; i < 5; ++i) { bs_ui_input(&ui, &pan); bs_ui_draw(&ui, &data); }
    assert(fake.frame_pan == 40 && fake.feedbacks == 4);
    BrtInput state = {.kind = BRT_INPUT_STATE};
    bs_ui_input(&ui, &state); bs_ui_draw(&ui, &data);
    assert(fake.presents == 4);

    /* Signing in elsewhere closes the sign-in screens. */
    data.auth_url[0] = 0; data.connected = 1;
    bs_ui_update(&ui, &data);
    assert(fake_top() == BS_SCREEN_ROOT && !bs_ui_is_open(&ui, BS_SCREEN_SIGN_IN) && !bs_ui_is_open(&ui, BS_SCREEN_LINK));

    /* A late login link opens the sign-in screen only over the root list. */
    start();
    strcpy(data.auth_url, "https://login.tailscale.com/a/abcdefghijklmnop");
    activate(BS_SCREEN_ROOT, BS_ROW_HELP);
    assert(!bs_ui_offer_sign_in(&ui, &data) && fake_top() == BS_SCREEN_HELP);
    event(fake_close(BS_SCREEN_HELP));
    assert(bs_ui_offer_sign_in(&ui, &data) && fake_top() == BS_SCREEN_SIGN_IN);
}

static void waiting(void) {
    start();
    bs_ui_wait(&ui, 1);
    assert(fake_top() == BS_SCREEN_WAIT && fake_screen(BS_SCREEN_WAIT)->kind == FAKE_WAIT);
    bs_ui_wait(&ui, 1);
    assert(fake.depth == 2);
    bs_ui_wait(&ui, 0);
    assert(fake_top() == BS_SCREEN_ROOT);
    /* The user may close it; the request carries on. */
    bs_ui_wait(&ui, 1);
    event(fake_close(BS_SCREEN_WAIT));
    bs_ui_wait(&ui, 0);
    assert(fake_top() == BS_SCREEN_ROOT);
    bs_ui_notice(&ui, "first");
    bs_ui_notice(&ui, "second");
    assert(fake.depth == 2 && !strcmp(fake_screen(BS_SCREEN_NOTICE)->text, "second"));
    bs_ui_notice(&ui, "");
    assert(!strcmp(fake_screen(BS_SCREEN_NOTICE)->text, "second"));
}

int main(void) {
    root_list();
    sign_in();
    waiting();
    puts("braillescale UI tests passed");
    return 0;
}
