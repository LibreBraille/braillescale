#include "ui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void root_cycle(BsUiData *data, BsItem connection, int width) {
    BsUi ui; bs_ui_init(&ui);
    const BsItem expected[] = {BI_STATUS, connection, data->external_settings ? BI_HELP : BI_SETTINGS, BI_HELP};
    unsigned count = data->external_settings ? 3 : 4;
    for (unsigned i = 0; i < count; ++i) {
        assert(ui.screen == BS_MENU && ui.item == expected[i]);
        bs_ui_key(&ui, BU_NEXT, data, width);
    }
    assert(ui.item == BI_STATUS);
    bs_ui_key(&ui, BU_PREVIOUS, data, width); assert(ui.item == BI_HELP);
    if (!data->external_settings) { bs_ui_key(&ui, BU_PREVIOUS, data, width); assert(ui.item == BI_SETTINGS); }
    bs_ui_key(&ui, BU_PREVIOUS, data, width); assert(ui.item == connection);
}
static void type(BsUi *ui, const char *text) {
    for (; *text; ++text) bs_ui_character(ui, (unsigned char)*text);
}
int main(void) {
    for (int width = 20; width <= 40; width += 20) {
        BsUi ui; BsUiData data = {0}; char line[1200]; int computer;
        strcpy(data.status, "not connected");
        root_cycle(&data, BI_CONNECT, width);
        data.external_settings = 1;
        root_cycle(&data, BI_CONNECT, width);
        bs_ui_init(&ui); bs_ui_open_file_sharing(&ui);
        assert(ui.screen == BS_SETTINGS && ui.native_origin);
        assert(bs_ui_key(&ui, BU_BACK, &data, width) == BA_DEVICE_SETTINGS);
        assert(ui.screen == BS_MENU && !ui.native_origin);
        bs_ui_open_file_sharing(&ui);
        assert(bs_ui_key(&ui, BU_HOME, &data, width) == BA_HOME && !ui.native_origin);
        data.external_settings = 0;
        /* Delayed sign-in must not steal focus from settings or secret entry. */
        bs_ui_init(&ui); ui.item = BI_SETTINGS;
        bs_ui_key(&ui, BU_ENTER, &data, width);
        ui.item = BI_PASSWORD; bs_ui_key(&ui, BU_ENTER, &data, width);
        type(&ui, "typing");
        strcpy(data.auth_url, "https://login.tailscale.com/a/abcdefghijklmnop");
        assert(!bs_ui_offer_sign_in(&ui, &data));
        assert(ui.screen == BS_PASSWORD_FIRST && !strcmp(ui.password, "typing"));
        bs_ui_key(&ui, BU_BACK, &data, width);
        assert(!bs_ui_offer_sign_in(&ui, &data));
        bs_ui_show_help(&ui); assert(!bs_ui_offer_sign_in(&ui, &data));
        bs_ui_key(&ui, BU_BACK, &data, width);
        bs_ui_key(&ui, BU_BACK, &data, width);
        assert(ui.screen == BS_MENU && ui.item == BI_SETTINGS);
        assert(!bs_ui_offer_sign_in(&ui, &data));
        ui.item = BI_SIGN_IN;
        assert(bs_ui_offer_sign_in(&ui, &data));
        assert(ui.screen == BS_SIGN_IN);
        data.auth_url[0] = 0;
        ui.screen = BS_SETTINGS; ui.item = BI_PASSWORD;
        bs_ui_key(&ui, BU_ENTER, &data, width); type(&ui, "x");
        bs_ui_key(&ui, BU_ENTER, &data, width);
        assert(ui.screen == BS_PASSWORD_CONFIRM);
        type(&ui, "x");
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_PASSWORD);
        bs_ui_clear_secret(&ui);
        bs_ui_key(&ui, BU_ENTER, &data, width);
        bs_ui_key(&ui, BU_ENTER, &data, width);
        assert(ui.screen == BS_PASSWORD_CONFIRM);
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_PASSWORD);
        assert(!ui.password[0]);
        bs_ui_clear_secret(&ui);
        data.passwordless = 1; data.connected = 1;
        ui.item = BI_SHARING;
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_SHARING);
        ui.item = BI_PASSWORD;
        bs_ui_line(&ui, &data, line, sizeof(line), &computer);
        assert(strstr(line, "none; tailnet only"));
        data.connected = 0;
        ui.item = BI_SHARING;
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_SHARING);
        data.sharing_desired = 1;
        bs_ui_line(&ui, &data, line, sizeof(line), &computer);
        assert(strstr(line, "on; waiting for connection"));
        data.passwordless = 0;
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_SHARING);
        data.sharing_desired = 0;
        data.passwordless = 0;
        bs_ui_init(&ui); bs_ui_key(&ui, BU_NEXT, &data, width);
        bs_ui_line(&ui, &data, line, sizeof(line), &computer);
        assert(!strcmp(line, "connect"));
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_CONNECT);
        data.connecting = 1; bs_ui_sync(&ui, &data);
        assert(ui.item == BI_CANCEL);
        root_cycle(&data, BI_CANCEL, width);
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_DISCONNECT);
        data.connecting = 0;
        strcpy(data.auth_url, "https://login.tailscale.com/a/abcdefghijklmnop");
        root_cycle(&data, BI_SIGN_IN, width);
        bs_ui_sync(&ui, &data); assert(ui.item == BI_SIGN_IN);
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_NONE);
        assert(ui.screen == BS_SIGN_IN && ui.item == BI_LINK);
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_NONE);
        assert(ui.screen == BS_URL && ui.pan == 0);
        bs_ui_line(&ui, &data, line, sizeof(line), &computer);
        assert(computer && !strcmp(line, data.auth_url));
        bs_ui_key(&ui, BU_RIGHT, &data, width); assert(ui.pan == (size_t)width);
        for (int i = 0; i < 10; ++i) bs_ui_key(&ui, BU_RIGHT, &data, width);
        assert(ui.pan < strlen(data.auth_url));
        bs_ui_key(&ui, BU_BACK, &data, width);
        assert(ui.screen == BS_SIGN_IN && ui.item == BI_LINK && ui.pan == 0);
        const BsItem login_items[] = {BI_EXPORT_INTERNAL, BI_EXPORT_USB, BI_EXPORT_SD, BI_CANCEL, BI_LINK};
        const BsUiAction login_actions[] = {BA_EXPORT_INTERNAL, BA_EXPORT_USB, BA_EXPORT_SD, BA_DISCONNECT};
        for (unsigned i = 0; i < sizeof(login_items)/sizeof(login_items[0]); ++i) {
            bs_ui_key(&ui, BU_NEXT, &data, width); assert(ui.item == login_items[i]);
            if (i < 4) assert(bs_ui_key(&ui, BU_ENTER, &data, width) == login_actions[i]);
        }
        bs_ui_key(&ui, BU_BACK, &data, width);
        assert(ui.screen == BS_MENU && ui.item == BI_SIGN_IN);
        bs_ui_key(&ui, BU_ENTER, &data, width);
        data.connected = 1; bs_ui_sync(&ui, &data);
        assert(ui.screen == BS_MENU && ui.item == BI_STATUS);
        root_cycle(&data, BI_DISCONNECT, width); /* even with a stale auth URL */
        BsUi status_ui; bs_ui_init(&status_ui);
        strcpy(data.status, "connected"); strcpy(data.hostname, "BrReader");
        strcpy(data.address, "100.93.3.5");
        bs_ui_line(&status_ui, &data, line, sizeof(line), &computer);
        assert(!strcmp(line, "connected: BrReader (100.93.3.5)"));
        bs_ui_key(&status_ui, BU_RIGHT, &data, width);
        assert(status_ui.pan == (width == 20 ? 20u : 0u));
        data.address[0] = 0;
        bs_ui_line(&status_ui, &data, line, sizeof(line), &computer);
        assert(!strcmp(line, "connected: BrReader"));
        data.hostname[0] = 0;
        bs_ui_line(&status_ui, &data, line, sizeof(line), &computer);
        assert(!strcmp(line, "connected"));
        bs_ui_key(&ui, BU_NEXT, &data, width); assert(ui.item == BI_DISCONNECT);
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_DISCONNECT);
        data.auth_url[0] = 0;
        bs_ui_key(&ui, BU_NEXT, &data, width); assert(ui.item == BI_SETTINGS);
        bs_ui_key(&ui, BU_ENTER, &data, width);
        assert(ui.screen == BS_SETTINGS && ui.item == BI_SHARING);
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_NONE);
        assert(strstr(ui.notice, "password"));
        data.password_set = 1;
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_SHARING);
        const BsItem settings[] = {BI_WRITES, BI_PASSWORD, BI_SSH, BI_RSYNC, BI_SHARING};
        for (unsigned i = 0; i < sizeof(settings)/sizeof(settings[0]); ++i) {
            bs_ui_key(&ui, BU_NEXT, &data, width); assert(ui.item == settings[i]);
        }
        bs_ui_show_help(&ui);
        assert(ui.screen == BS_HELP_VIEW);
        bs_ui_key(&ui, BU_NEXT, &data, width);
        bs_ui_key(&ui, BU_BACK, &data, width);
        assert(ui.screen == BS_SETTINGS && ui.item == BI_SHARING);
        bs_ui_key(&ui, BU_NEXT, &data, width); bs_ui_key(&ui, BU_NEXT, &data, width);
        assert(ui.item == BI_PASSWORD);
        bs_ui_key(&ui, BU_ENTER, &data, width); assert(ui.screen == BS_PASSWORD_FIRST);
        type(&ui, "private123451");
        bs_ui_line(&ui, &data, line, sizeof(line), &computer);
        assert(computer && !strstr(line, "private123451") && strstr(line, "*************"));
        bs_ui_key(&ui, BU_ENTER, &data, width); assert(ui.screen == BS_PASSWORD_CONFIRM);
        type(&ui, "different");
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_NONE);
        assert(ui.screen == BS_PASSWORD_FIRST && !ui.password[0] && !ui.confirmation[0]);
        type(&ui, "private123451"); bs_ui_key(&ui, BU_ENTER, &data, width);
        type(&ui, "private123451");
        assert(bs_ui_key(&ui, BU_ENTER, &data, width) == BA_PASSWORD);
        assert(!strcmp(ui.password, "private123451") && ui.screen == BS_SETTINGS && ui.item == BI_PASSWORD);
        bs_ui_clear_secret(&ui);
        bs_ui_key(&ui, BU_ENTER, &data, width); type(&ui, "cancelled");
        assert(bs_ui_key(&ui, BU_BACK, &data, width) == BA_NONE);
        assert(ui.screen == BS_SETTINGS && !ui.password[0] && !ui.confirmation[0]);
        bs_ui_key(&ui, BU_ENTER, &data, width); type(&ui, "cancelled");
        assert(bs_ui_key(&ui, BU_HOME, &data, width) == BA_HOME);
        assert(ui.screen == BS_MENU && !ui.password[0] && !ui.confirmation[0]);
        assert(bs_ui_key(&ui, BU_BACK, &data, width) == BA_HOME);
        data.connected = 0; strcpy(data.auth_url, "https://login.tailscale.com/a/abcdefghijklmnop");
        ui.item = BI_SIGN_IN; bs_ui_key(&ui, BU_ENTER, &data, width);
        bs_ui_key(&ui, BU_ENTER, &data, width); assert(ui.screen == BS_URL);
        data.auth_url[0] = 0; bs_ui_sync(&ui, &data);
        assert(ui.screen == BS_MENU && ui.item == BI_STATUS);
        root_cycle(&data, BI_CONNECT, width);
    }
    puts("braillescale UI: state-aware root, nested sign-in/settings, back navigation, 20/40-cell URL and secret tests passed");
}
