#include "ui.h"
#include <stdio.h>
#include <string.h>

static const char help_text[] =
    "braillescale connects this reader to your Tailscale network.\n"
    "To sign in, choose connect, then open the sign-in link on your phone or computer. "
    "You can read the link here or save it to internal storage (reach it with MTP over USB), "
    "a USB drive or an SD card. Saved link files are deleted after you sign in.\n"
    "SSH needs your SSH key, and devDebug must be enabled for this device in your tailnet.\n"
    "Leaving braillescale keeps it connected. Choose disconnect to stop its networking.";

static void report(const char *what) { fprintf(stderr, "braillescale: %s: %s\n", what, bread_app_error()); }

int bs_ui_is_open(const BsUi *ui, uint32_t screen) {
    for (size_t i = 1; i < ui->depth; ++i) if (ui->stack[i] == screen) return 1;
    return 0;
}
static uint32_t top(const BsUi *ui) { return ui->stack[ui->depth - 1]; }
static int pushed(BsUi *ui, uint32_t screen, int result, const char *what) {
    if (result < 0) { report(what); return 0; }
    if (ui->depth < sizeof(ui->stack) / sizeof(ui->stack[0])) ui->stack[ui->depth++] = screen;
    return 1;
}
/* Closing SCREEN also closed every screen above it. */
static void popped(BsUi *ui, uint32_t screen) {
    for (size_t i = 1; i < ui->depth; ++i) if (ui->stack[i] == screen) { ui->depth = i; return; }
}
static void close_screen(BsUi *ui, uint32_t screen) {
    if (!bs_ui_is_open(ui, screen)) return;
    if (bread_app_pop(ui->app, screen) < 0) report("close screen");
    popped(ui, screen);
}

static void status_text(const BsUiData *d, char *out, size_t size) {
    if (!d->connected) snprintf(out, size, "%s", d->status);
    else if (d->hostname[0] && d->address[0]) snprintf(out, size, "%s: %s (%s)", d->status, d->hostname, d->address);
    else if (d->hostname[0] || d->address[0]) snprintf(out, size, "%s: %s", d->status, d->hostname[0] ? d->hostname : d->address);
    else snprintf(out, size, "%s", d->status);
}
static const char *connection_label(const BsUiData *d) {
    if (d->connected) return "disconnect";
    if (d->auth_url[0]) return "sign in";
    return d->connecting ? "cancel connection" : "connect";
}
static const char *ssh_text(const BsUiData *d) {
    if (!d->connected) return "SSH: connect to check";
    return d->debug ? "SSH: on, devDebug enabled" : "SSH: off, needs devDebug";
}

int bs_ui_open(BsUi *ui, BreadApp *app, size_t width, const BsUiData *data) {
    memset(ui, 0, sizeof(*ui));
    ui->app = app; ui->width = width; ui->depth = 1; ui->stack[0] = BS_SCREEN_ROOT; ui->shown = *data;
    char status[320];
    status_text(data, status, sizeof(status));
    if (bread_app_add_status(app, BS_SCREEN_ROOT, BS_ROW_STATUS, status, 0) < 0 ||
        bread_app_insert_row(app, BS_SCREEN_ROOT, 1, BS_ROW_CONNECTION, connection_label(data)) < 0 ||
        bread_app_add_status(app, BS_SCREEN_ROOT, BS_ROW_SSH, ssh_text(data), 0) < 0 ||
        bread_app_insert_row(app, BS_SCREEN_ROOT, 3, BS_ROW_HELP, "help") < 0) return -1;
    return 0;
}

static void open_sign_in(BsUi *ui) {
    static const BrtRow rows[] = {
        {BS_ROW_LINK, "view sign-in link"},
        {BS_ROW_SAVE_INTERNAL, "save sign-in link: internal"},
        {BS_ROW_SAVE_USB, "save sign-in link: USB"},
        {BS_ROW_SAVE_SD, "save sign-in link: SD"},
        {BS_ROW_CANCEL_SIGN_IN, "cancel sign in"},
    };
    if (!pushed(ui, BS_SCREEN_SIGN_IN, bread_app_push(ui->app, BS_SCREEN_SIGN_IN, 0), "sign in")) return;
    if (bread_app_rows(ui->app, BS_SCREEN_SIGN_IN, rows, sizeof(rows) / sizeof(rows[0])) < 0) report("sign-in rows");
}

int bs_ui_offer_sign_in(BsUi *ui, const BsUiData *data) {
    if (data->connected || !data->auth_url[0] || top(ui) != BS_SCREEN_ROOT) return 0;
    open_sign_in(ui);
    return bs_ui_is_open(ui, BS_SCREEN_SIGN_IN);
}

void bs_ui_update(BsUi *ui, const BsUiData *data) {
    char before[320], after[320];
    status_text(&ui->shown, before, sizeof(before));
    status_text(data, after, sizeof(after));
    if (strcmp(before, after)) bread_app_set_status(ui->app, BS_SCREEN_ROOT, BS_ROW_STATUS, after, 1);
    if (strcmp(connection_label(&ui->shown), connection_label(data)))
        bread_app_label(ui->app, BS_SCREEN_ROOT, 1, connection_label(data));
    if (strcmp(ssh_text(&ui->shown), ssh_text(data)))
        bread_app_set_status(ui->app, BS_SCREEN_ROOT, BS_ROW_SSH, ssh_text(data), 1);
    if (data->connected || !data->auth_url[0]) close_screen(ui, BS_SCREEN_SIGN_IN);
    if (strcmp(ui->shown.auth_url, data->auth_url)) ui->link_dirty = 1;
    ui->shown = *data;
}

void bs_ui_wait(BsUi *ui, int busy) {
    if (busy && !bs_ui_is_open(ui, BS_SCREEN_WAIT))
        pushed(ui, BS_SCREEN_WAIT, bread_app_wait(ui->app, BS_SCREEN_WAIT, BREAD_TEXT_PLEASE_WAIT, 0), "wait");
    else if (!busy) close_screen(ui, BS_SCREEN_WAIT);
}
void bs_ui_notice(BsUi *ui, const char *text) {
    if (!text || !*text) return;
    close_screen(ui, BS_SCREEN_NOTICE);
    pushed(ui, BS_SCREEN_NOTICE, bread_app_message(ui->app, BS_SCREEN_NOTICE, text, 0, 0), "message");
}

BsUiAction bs_ui_event(BsUi *ui, const BreadEvent *e, const BsUiData *d) {
    if (e->kind == BREAD_EVENT_CLOSED || e->kind == BREAD_EVENT_ANSWERED) {
        popped(ui, e->screen);
        return BA_NONE;
    }
    if (e->kind != BREAD_EVENT_ACTIVATED) return BA_NONE;
    if (e->screen == BS_SCREEN_ROOT) {
        if (e->row == BS_ROW_CONNECTION) {
            if (d->connected) return BA_DISCONNECT;
            if (d->auth_url[0]) { open_sign_in(ui); return BA_NONE; }
            return d->connecting ? BA_DISCONNECT : BA_CONNECT;
        }
        if (e->row == BS_ROW_HELP) pushed(ui, BS_SCREEN_HELP, bread_app_document(ui->app, BS_SCREEN_HELP, help_text), "help");
        return BA_NONE;
    }
    if (e->screen == BS_SCREEN_SIGN_IN) {
        switch (e->row) {
        case BS_ROW_LINK:
            if (pushed(ui, BS_SCREEN_LINK, bread_app_push_surface(ui->app, BS_SCREEN_LINK, 0), "sign-in link")) {
                ui->link_pan = 0; ui->link_extent = 0; ui->link_dirty = 1;
            }
            return BA_NONE;
        case BS_ROW_SAVE_INTERNAL: return BA_EXPORT_INTERNAL;
        case BS_ROW_SAVE_USB: return BA_EXPORT_USB;
        case BS_ROW_SAVE_SD: return BA_EXPORT_SD;
        case BS_ROW_CANCEL_SIGN_IN: return BA_DISCONNECT;
        default: return BA_NONE;
        }
    }
    return BA_NONE;
}

void bs_ui_input(BsUi *ui, const BrtInput *input) {
    if (input->kind == BRT_INPUT_STATE) { ui->link_dirty = 1; return; }
    if (top(ui) != BS_SCREEN_LINK || input->kind != BRT_INPUT_COMMAND) return;
    if (input->command == BRT_COMMAND_PAN_LEFT) {
        if (!ui->link_pan) { bread_app_feedback(ui->app, 21); return; }
        ui->link_pan = ui->link_pan > ui->width ? ui->link_pan - ui->width : 0;
        ui->link_dirty = 1;
    } else if (input->command == BRT_COMMAND_PAN_RIGHT) {
        if (ui->link_pan + ui->width >= ui->link_extent) { bread_app_feedback(ui->app, 21); return; }
        ui->link_pan += ui->width;
        ui->link_dirty = 1;
    }
}

void bs_ui_draw(BsUi *ui, const BsUiData *data) {
    if (top(ui) != BS_SCREEN_LINK || !ui->link_dirty) return;
    BreadAppFrame frame = {0};
    frame.text = data->auth_url[0] ? data->auth_url : "the sign-in link is no longer needed";
    frame.computer = 1;
    frame.pan = ui->link_pan;
    size_t extent = 0, occupied = 0;
    if (bread_app_present(ui->app, &frame, &extent, &occupied) == 1) { ui->link_extent = extent; ui->link_dirty = 0; }
}
