#ifndef BRAILLESCALE_UI_H
#define BRAILLESCALE_UI_H
#include <stddef.h>

typedef enum {
    BI_STATUS, BI_CONNECT, BI_LINK, BI_EXPORT_INTERNAL, BI_EXPORT_USB,
    BI_EXPORT_SD, BI_SHARING, BI_WRITES, BI_PASSWORD, BI_SSH, BI_RSYNC,
    BI_DISCONNECT, BI_HELP, BI_SIGN_IN, BI_SETTINGS, BI_CANCEL, BI_ITEM_COUNT
} BsItem;
typedef enum { BS_MENU, BS_SIGN_IN, BS_SETTINGS, BS_URL,
    BS_PASSWORD_FIRST, BS_PASSWORD_CONFIRM, BS_HELP_VIEW } BsScreen;
typedef enum { BU_NONE, BU_PREVIOUS, BU_NEXT, BU_LEFT, BU_RIGHT, BU_ENTER, BU_BACK, BU_HOME } BsUiKey;
typedef enum { BA_NONE, BA_CONNECT, BA_EXPORT_INTERNAL, BA_EXPORT_USB,
    BA_EXPORT_SD, BA_SHARING, BA_WRITES, BA_PASSWORD, BA_DISCONNECT, BA_HOME, BA_DEVICE_SETTINGS } BsUiAction;
typedef struct {
    int connected, connecting, sharing, sharing_desired, writable, debug, password_set, passwordless, rsync, external_settings;
    char status[160], address[80], hostname[65], auth_url[1024], message[160];
} BsUiData;
typedef struct {
    BsItem item;
    BsScreen screen;
    BsScreen help_parent;
    BsItem help_parent_item;
    size_t pan;
    int help, native_origin;
    char password[64], confirmation[64], notice[160];
} BsUi;
void bs_ui_init(BsUi *ui);
void bs_ui_clear_secret(BsUi *ui);
/* Reconcile navigation when asynchronous connection/login state changes. */
void bs_ui_sync(BsUi *ui, const BsUiData *data);
void bs_ui_show_help(BsUi *ui);
int bs_ui_offer_sign_in(BsUi *ui, const BsUiData *data);
void bs_ui_open_file_sharing(BsUi *ui);
BsUiAction bs_ui_key(BsUi *ui, BsUiKey key, const BsUiData *data, int width);
void bs_ui_character(BsUi *ui, unsigned character);
void bs_ui_backspace(BsUi *ui);
/* Render complete text for preferred translation; URL/password frames use
 * computer braille. pan is a braille-cell offset for ordinary labels. */
void bs_ui_line(const BsUi *ui, const BsUiData *data, char *line, size_t capacity, int *computer);
#endif
