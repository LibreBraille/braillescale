#ifndef BRAILLESCALE_UI_H
#define BRAILLESCALE_UI_H
#include "app.h"
#include "control.h"
#include <stddef.h>

/* What the screens show, filled from the controller's snapshot. */
typedef struct {
    int connected, connecting, debug;
    char status[160], address[80], hostname[65], auth_url[BS_URL_MAX];
} BsUiData;

/* What the user asked for. */
typedef enum {
    BA_NONE, BA_CONNECT, BA_DISCONNECT, BA_EXPORT_INTERNAL, BA_EXPORT_USB, BA_EXPORT_SD
} BsUiAction;

/* Screen ids. The root (0) is a widget list; the others are pushed over it. */
enum {
    BS_SCREEN_ROOT = 0, BS_SCREEN_SIGN_IN = 20, BS_SCREEN_LINK = 21, BS_SCREEN_HELP = 30,
    BS_SCREEN_WAIT = 50, BS_SCREEN_NOTICE = 60
};
enum {
    BS_ROW_STATUS = 1, BS_ROW_CONNECTION, BS_ROW_SSH, BS_ROW_HELP,
    BS_ROW_LINK = 21, BS_ROW_SAVE_INTERNAL, BS_ROW_SAVE_USB, BS_ROW_SAVE_SD, BS_ROW_CANCEL_SIGN_IN
};

typedef struct {
    BreadApp *app;
    size_t width;
    uint32_t stack[8];   /* the open screens, root first */
    size_t depth;
    BsUiData shown;      /* what the widgets show now */
    size_t link_pan, link_extent;
    int link_dirty;
} BsUi;

/* Build the root list. Returns 0, or -1 with bread_app_error() set. */
int bs_ui_open(BsUi *ui, BreadApp *app, size_t width, const BsUiData *data);
/* Update every open screen from DATA and close the sign-in screen once it is not needed. */
void bs_ui_update(BsUi *ui, const BsUiData *data);
/* Open the sign-in screen if a sign-in link is waiting and the root list is on top.
 * Returns 1 if it opened. */
int bs_ui_offer_sign_in(BsUi *ui, const BsUiData *data);
/* Handle one event from bread_app_event. */
BsUiAction bs_ui_event(BsUi *ui, const BreadEvent *event, const BsUiData *data);
/* Handle one input from bread_app_poll (keys for the sign-in link surface). */
void bs_ui_input(BsUi *ui, const BrtInput *input);
/* Redraw the sign-in link if it is on top and has changed. */
void bs_ui_draw(BsUi *ui, const BsUiData *data);
/* Show or close the wait screen. */
void bs_ui_wait(BsUi *ui, int busy);
/* Show a one-row message, replacing any message already showing. */
void bs_ui_notice(BsUi *ui, const char *text);
int bs_ui_is_open(const BsUi *ui, uint32_t screen);
#endif
