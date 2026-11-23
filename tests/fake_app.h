#ifndef BRAILLESCALE_FAKE_APP_H
#define BRAILLESCALE_FAKE_APP_H
#include "app.h"

#define FAKE_SCREENS 8
#define FAKE_ROWS 8
typedef enum { FAKE_LIST, FAKE_SURFACE, FAKE_MESSAGE, FAKE_DOCUMENT, FAKE_WAIT } FakeKind;
typedef enum { FAKE_ROW, FAKE_STATUS } FakeRowKind;
typedef struct { uint32_t id; FakeRowKind kind; char text[256]; int announced; } FakeRow;
typedef struct {
    uint32_t id; FakeKind kind;
    char text[2048];
    FakeRow rows[FAKE_ROWS]; size_t count;
} FakeScreen;
typedef struct {
    FakeScreen screens[FAKE_SCREENS]; size_t depth;
    int cells, feedback, feedbacks, presents, frame_computer;
    char frame[1024];
    size_t frame_pan;
} FakeApp;
extern FakeApp fake;

void fake_reset(void);
BreadApp *fake_app(void);
FakeScreen *fake_screen(uint32_t id);
FakeRow *fake_row(uint32_t screen, uint32_t id);
uint32_t fake_top(void);
BreadEvent fake_activate(uint32_t screen, uint32_t id);
BreadEvent fake_close(uint32_t screen);
#endif
