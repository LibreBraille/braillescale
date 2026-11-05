#include "ui.h"
#include <stdio.h>
#include <string.h>

static const char *help[] = {
    "braillescale: private network and files",
    "up/down or space+1/4: choose item",
    "enter, dot8 or space+46: select",
    "left/right or space+3/6: pan text",
    "outer thumb keys: pan text",
    "escape or space+e: back one level",
    "settings: sharing, password and access",
    "sign in: view or save the login link",
    "home/select or space+h: main menu",
    "sign in on your phone or computer",
    "open the exact displayed login link",
    "save link: internal documents via MTP",
    "USB/SD export requires mounted media",
    "link files are deleted after sign-in",
    "blank password: tailnet-only sharing",
    "passwords: 1-63 characters, no spaces/colon",
    "file shares are Tailscale only",
    "writes are off until you enable them",
    "SSH needs devDebug and your SSH key",
    "Home leaves connected services running",
    "disconnect stops braillescale networking"
};
static void erase(void *memory, size_t length) {
    volatile unsigned char *p = memory;
    while (length--) *p++ = 0;
}
void bs_ui_clear_secret(BsUi *ui) {
    erase(ui->password, sizeof(ui->password));
    erase(ui->confirmation, sizeof(ui->confirmation));
}
void bs_ui_init(BsUi *ui) { memset(ui, 0, sizeof(*ui)); }
void bs_ui_open_file_sharing(BsUi *ui) {
    bs_ui_clear_secret(ui); ui->screen = BS_SETTINGS; ui->item = BI_SHARING;
    ui->native_origin = 1; ui->pan = 0; ui->notice[0] = 0;
}
static int secret(const BsUi *ui) {
    return ui->screen == BS_PASSWORD_FIRST || ui->screen == BS_PASSWORD_CONFIRM;
}
void bs_ui_character(BsUi *ui, unsigned character) {
    if (!secret(ui) || character < 32 || character > 126) return;
    ui->notice[0] = 0;
    char *buffer = ui->screen == BS_PASSWORD_FIRST ? ui->password : ui->confirmation;
    size_t n = strlen(buffer);
    if (n < sizeof(ui->password) - 1) { buffer[n] = (char)character; buffer[n+1] = 0; }
    else snprintf(ui->notice, sizeof(ui->notice), "password: maximum 63 characters");
}
void bs_ui_backspace(BsUi *ui) {
    if (!secret(ui)) return;
    char *buffer = ui->screen == BS_PASSWORD_FIRST ? ui->password : ui->confirmation;
    size_t n = strlen(buffer);
    if (n) buffer[n-1] = 0;
}
static BsItem connection_item(const BsUiData *data) {
    if (data->connected) return BI_DISCONNECT;
    if (data->auth_url[0]) return BI_SIGN_IN;
    return data->connecting ? BI_CANCEL : BI_CONNECT;
}
int bs_ui_offer_sign_in(BsUi *ui, const BsUiData *data) {
    if (data->connected || !data->auth_url[0]) return 0;
    if (ui->screen != BS_MENU || (ui->item != BI_STATUS && ui->item != BI_CONNECT &&
        ui->item != BI_SIGN_IN && ui->item != BI_CANCEL)) return 0;
    bs_ui_clear_secret(ui); ui->screen = BS_SIGN_IN; ui->item = BI_LINK;
    ui->pan = 0; ui->notice[0] = 0;
    return 1;
}
static size_t menu_items(BsScreen screen, const BsUiData *data, BsItem items[8]) {
    static const BsItem settings[] = {BI_SHARING, BI_WRITES, BI_PASSWORD, BI_SSH, BI_RSYNC};
    static const BsItem sign_in[] = {BI_LINK, BI_EXPORT_INTERNAL, BI_EXPORT_USB, BI_EXPORT_SD, BI_CANCEL};
    if (screen == BS_SETTINGS) { memcpy(items, settings, sizeof(settings)); return sizeof(settings)/sizeof(settings[0]); }
    if (screen == BS_SIGN_IN) { memcpy(items, sign_in, sizeof(sign_in)); return sizeof(sign_in)/sizeof(sign_in[0]); }
    items[0] = BI_STATUS; items[1] = connection_item(data);
    if (data->external_settings) { items[2] = BI_HELP; return 3; }
    items[2] = BI_SETTINGS; items[3] = BI_HELP;
    return 4;
}
void bs_ui_sync(BsUi *ui, const BsUiData *data) {
    if ((ui->screen == BS_SIGN_IN || ui->screen == BS_URL) &&
        (data->connected || !data->auth_url[0])) {
        ui->screen = BS_MENU; ui->item = BI_STATUS; ui->pan = 0; ui->notice[0] = 0;
    }
    if (ui->screen != BS_MENU && ui->screen != BS_SETTINGS && ui->screen != BS_SIGN_IN) return;
    BsItem items[8]; size_t count = menu_items(ui->screen, data, items);
    for (size_t i = 0; i < count; ++i) if (items[i] == ui->item) return;
    /* Keep the connection row selected when Connect becomes Disconnect, etc. */
    if (ui->screen == BS_MENU && (ui->item == BI_CONNECT || ui->item == BI_DISCONNECT ||
        ui->item == BI_SIGN_IN || ui->item == BI_CANCEL)) ui->item = connection_item(data);
    else ui->item = items[0];
    ui->pan = 0; ui->notice[0] = 0;
}
void bs_ui_show_help(BsUi *ui) {
    if (ui->screen == BS_HELP_VIEW) return;
    if (secret(ui)) { bs_ui_clear_secret(ui); ui->screen = BS_SETTINGS; ui->item = BI_PASSWORD; }
    ui->help_parent = ui->screen; ui->help_parent_item = ui->item;
    ui->screen = BS_HELP_VIEW; ui->help = 0; ui->pan = 0; ui->notice[0] = 0;
}
BsUiAction bs_ui_key(BsUi *ui, BsUiKey key, const BsUiData *data, int width) {
    if (width < 1 || width > 80) return BA_NONE;
    bs_ui_sync(ui, data);
    if (key == BU_HOME) {
        bs_ui_clear_secret(ui); ui->screen = BS_MENU; ui->item = BI_STATUS; ui->native_origin = 0;
        ui->pan = 0; ui->notice[0] = 0; return BA_HOME;
    }
    if (key == BU_BACK) {
        if (ui->screen == BS_MENU) return BA_HOME;
        if (ui->screen == BS_SETTINGS && ui->native_origin) {
            ui->screen = BS_MENU; ui->item = BI_STATUS; ui->native_origin = 0;
            ui->pan = 0; ui->notice[0] = 0; return BA_DEVICE_SETTINGS;
        }
        if (secret(ui)) { bs_ui_clear_secret(ui); ui->screen = BS_SETTINGS; ui->item = BI_PASSWORD; }
        else if (ui->screen == BS_HELP_VIEW) { ui->screen = ui->help_parent; ui->item = ui->help_parent_item; }
        else if (ui->screen == BS_URL) { ui->screen = BS_SIGN_IN; ui->item = BI_LINK; }
        else { ui->item = ui->screen == BS_SETTINGS ? BI_SETTINGS : BI_SIGN_IN; ui->screen = BS_MENU; }
        ui->pan = 0; ui->notice[0] = 0; bs_ui_sync(ui, data);
        return BA_NONE;
    }
    if (secret(ui)) {
        if (key == BU_ENTER) {
            if (ui->screen == BS_PASSWORD_FIRST) {
                if (strchr(ui->password, ' ') || strchr(ui->password, ':'))
                    snprintf(ui->notice, sizeof(ui->notice), "password cannot include spaces or colon");
                else { ui->screen = BS_PASSWORD_CONFIRM; ui->pan = 0; ui->notice[0] = 0; }
            } else if (strcmp(ui->password, ui->confirmation)) {
                bs_ui_clear_secret(ui); ui->screen = BS_PASSWORD_FIRST; ui->pan = 0;
                snprintf(ui->notice, sizeof(ui->notice), "passwords differ; enter again");
            } else { ui->screen = BS_SETTINGS; ui->item = BI_PASSWORD; ui->pan = 0; ui->notice[0] = 0; return BA_PASSWORD; }
        }
        return BA_NONE;
    }
    if (key == BU_LEFT) { ui->pan = ui->pan > (size_t)width ? ui->pan - (size_t)width : 0; return BA_NONE; }
    if (key == BU_RIGHT) {
        char line[1200]; int computer;
        bs_ui_line(ui, data, line, sizeof(line), &computer);
        if (ui->pan + (size_t)width < strlen(line)) ui->pan += (size_t)width;
        return BA_NONE;
    }
    if (ui->screen == BS_HELP_VIEW) {
        if (key == BU_PREVIOUS && ui->help > 0) --ui->help;
        if (key == BU_NEXT && ui->help + 1 < (int)(sizeof(help)/sizeof(help[0]))) ++ui->help;
        ui->pan = 0;
        return BA_NONE;
    }
    if (ui->screen == BS_URL) return BA_NONE;
    if (key == BU_PREVIOUS || key == BU_NEXT) {
        BsItem items[8]; size_t count = menu_items(ui->screen, data, items), index = 0;
        while (index < count && items[index] != ui->item) ++index;
        ui->item = items[(index + count + (key == BU_NEXT ? 1 : -1)) % count];
        ui->pan = 0; ui->notice[0] = 0;
        return BA_NONE;
    }
    if (key != BU_ENTER) return BA_NONE;
    ui->pan = 0; ui->notice[0] = 0;
    switch(ui->item) {
    case BI_CONNECT: return BA_CONNECT;
    case BI_SIGN_IN: ui->screen = BS_SIGN_IN; ui->item = BI_LINK; break;
    case BI_SETTINGS: ui->screen = BS_SETTINGS; ui->item = BI_SHARING; ui->native_origin = 0; break;
    case BI_LINK: ui->screen = BS_URL; break;
    case BI_EXPORT_INTERNAL: return BA_EXPORT_INTERNAL;
    case BI_EXPORT_USB: return BA_EXPORT_USB;
    case BI_EXPORT_SD: return BA_EXPORT_SD;
    case BI_SHARING:
        if (data->sharing_desired || data->password_set || data->passwordless || data->sharing) return BA_SHARING;
        else snprintf(ui->notice, sizeof(ui->notice), "choose a share password or leave it blank");
        break;
    case BI_WRITES: return BA_WRITES;
    case BI_PASSWORD: bs_ui_clear_secret(ui); ui->screen = BS_PASSWORD_FIRST; break;
    case BI_CANCEL: case BI_DISCONNECT: return BA_DISCONNECT;
    case BI_HELP: bs_ui_show_help(ui); break;
    default: break;
    }
    return BA_NONE;
}
void bs_ui_line(const BsUi *ui, const BsUiData *data, char *line, size_t capacity, int *computer) {
    if (!capacity) return;
    *computer = 0; line[0] = 0;
    if (ui->notice[0]) { snprintf(line, capacity, "%s", ui->notice); return; }
    if (ui->screen == BS_URL) {
        *computer = 1;
        snprintf(line, capacity, "%s", data->auth_url[0] ? data->auth_url : "login link no longer needed"); return;
    }
    if (ui->screen == BS_HELP_VIEW) {
        snprintf(line, capacity, "%s", help[ui->help]); return;
    }
    if (secret(ui)) {
        *computer = 1;
        char stars[64]; size_t n = strlen(ui->screen == BS_PASSWORD_FIRST ? ui->password : ui->confirmation);
        memset(stars, '*', n); stars[n] = 0;
        if (n) snprintf(line, capacity, "%s: %s", ui->screen == BS_PASSWORD_FIRST ? "password" : "confirm", stars);
        else snprintf(line, capacity, "%s", ui->screen == BS_PASSWORD_FIRST ? "password: blank = none" : "no password: enter to confirm");
        return;
    }
    switch(ui->item) {
    case BI_STATUS:
        if (!data->connected) snprintf(line, capacity, "%s", data->status);
        else if (data->hostname[0]) {
            if (data->address[0]) snprintf(line, capacity, "%s: %s (%s)", data->status, data->hostname, data->address);
            else snprintf(line, capacity, "%s: %s", data->status, data->hostname);
        } else snprintf(line, capacity, "%s%s%s", data->status, data->address[0] ? ": " : "", data->address);
        break;
    case BI_CONNECT: snprintf(line, capacity, "connect"); break;
    case BI_SIGN_IN: snprintf(line, capacity, "sign in"); break;
    case BI_SETTINGS: snprintf(line, capacity, "settings"); break;
    case BI_CANCEL: snprintf(line, capacity, "%s", ui->screen == BS_SIGN_IN ? "cancel sign in" : "cancel connection"); break;
    case BI_LINK: snprintf(line, capacity, "view sign-in link"); break;
    case BI_EXPORT_INTERNAL: snprintf(line, capacity, "save sign-in link: internal"); break;
    case BI_EXPORT_USB: snprintf(line, capacity, "save sign-in link: USB"); break;
    case BI_EXPORT_SD: snprintf(line, capacity, "save sign-in link: SD"); break;
    case BI_SHARING: snprintf(line, capacity, "file sharing: %s", !data->sharing_desired ? "off" :
        data->sharing ? "on" : !data->connected ? "on; waiting for connection" : "on; starting"); break;
    case BI_WRITES: snprintf(line, capacity, "write access: %s", data->writable ? "on" : "off"); break;
    case BI_PASSWORD: snprintf(line, capacity, "share password: %s", data->password_set ? "set / change" : data->passwordless ? "none; tailnet only" : "not configured"); break;
    case BI_SSH: snprintf(line, capacity, "SSH: %s", !data->connected ? "connect to check access" : data->debug ? "devDebug enabled" : "disabled; needs devDebug"); break;
    case BI_RSYNC: snprintf(line, capacity, "rsync: %s", data->rsync ? "file sharing enabled" : "file sharing off"); break;
    case BI_DISCONNECT: snprintf(line, capacity, "disconnect"); break;
    case BI_HELP: snprintf(line, capacity, "help"); break;
    default: snprintf(line, capacity, "braillescale"); break;
    }
}
