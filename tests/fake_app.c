/* A host stand-in for libbread-app.so. It keeps the screens and widgets the UI builds so tests
 * can read them back, and answers dialogs with values the test sets. */
#include "fake_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FakeApp fake;
struct BreadApp { int unused; };
static struct BreadApp the_app;

static FakeScreen *find(uint32_t id) {
    for (size_t i = 0; i < fake.depth; ++i) if (fake.screens[i].id == id) return &fake.screens[i];
    return NULL;
}
FakeScreen *fake_screen(uint32_t id) { return find(id); }
uint32_t fake_top(void) { return fake.screens[fake.depth - 1].id; }
static FakeScreen *push(uint32_t id, FakeKind kind) {
    if (find(id) || fake.depth >= FAKE_SCREENS) return NULL;
    FakeScreen *s = &fake.screens[fake.depth++];
    memset(s, 0, sizeof(*s));
    s->id = id; s->kind = kind;
    return s;
}
static FakeRow *row(uint32_t screen, uint32_t id) {
    FakeScreen *s = find(screen);
    if (!s) return NULL;
    for (size_t i = 0; i < s->count; ++i) if (s->rows[i].id == id) return &s->rows[i];
    return NULL;
}
FakeRow *fake_row(uint32_t screen, uint32_t id) { return row(screen, id); }
static FakeRow *add(uint32_t screen, size_t index, uint32_t id, FakeRowKind kind, const char *text) {
    FakeScreen *s = find(screen);
    if (!s || s->count >= FAKE_ROWS || index > s->count || row(screen, id)) return NULL;
    memmove(&s->rows[index + 1], &s->rows[index], (s->count - index) * sizeof(FakeRow));
    FakeRow *r = &s->rows[index];
    memset(r, 0, sizeof(*r));
    r->id = id; r->kind = kind;
    snprintf(r->text, sizeof(r->text), "%s", text);
    ++s->count;
    return r;
}

void fake_reset(void) {
    memset(&fake, 0, sizeof(fake));
    fake.depth = 1; fake.screens[0].kind = FAKE_LIST; fake.cells = 20;
}
BreadApp *fake_app(void) { return &the_app; }
/* These do what the firmware does before it reports each event. */
BreadEvent fake_activate(uint32_t screen, uint32_t id) {
    return (BreadEvent){BREAD_EVENT_ACTIVATED, screen, id, 0};
}
BreadEvent fake_close(uint32_t screen) {
    FakeScreen *s = find(screen);
    if (s) fake.depth = (size_t)(s - fake.screens);
    return (BreadEvent){BREAD_EVENT_CLOSED, screen, 0, 0};
}

const char *bread_app_error(void) { return "fake error"; }
int bread_app_cells(void) { return fake.cells; }
unsigned bread_app_abi_version(void) { return BREAD_APP_ABI_VERSION; }
int bread_app_probe(void) { return 1; }
BreadApp *bread_app_open(const BreadAppOptions *options) { (void)options; return &the_app; }
int bread_app_close(BreadApp *app) { (void)app; return 0; }
int bread_app_poll(BreadApp *app, int ms, BrtInput *input) { (void)app; (void)ms; (void)input; return 0; }
int bread_app_event(BreadApp *app, BreadEvent *event) { (void)app; (void)event; return 0; }
int bread_app_state(BreadApp *app, BrtState *state) {
    (void)app; memset(state, 0, sizeof(*state)); state->focused = 1; state->root_current = fake.depth == 1; return 0;
}
int bread_app_push(BreadApp *app, uint32_t screen, unsigned flags) { (void)app; (void)flags; return push(screen, FAKE_LIST) ? 0 : -1; }
int bread_app_push_surface(BreadApp *app, uint32_t screen, unsigned flags) { (void)app; (void)flags; return push(screen, FAKE_SURFACE) ? 0 : -1; }
int bread_app_pop(BreadApp *app, uint32_t screen) {
    (void)app;
    FakeScreen *s = find(screen);
    if (!s || s == fake.screens) return -1;
    fake.depth = (size_t)(s - fake.screens);
    return 0;
}
uint32_t bread_app_top(BreadApp *app) { (void)app; return fake_top(); }
static FakeScreen *dialog(uint32_t screen, FakeKind kind, const char *text) {
    FakeScreen *s = push(screen, kind);
    if (s) snprintf(s->text, sizeof(s->text), "%s", text);
    return s;
}
int bread_app_message(BreadApp *app, uint32_t screen, const char *text, unsigned timeout_ms, int feedback) {
    (void)app; (void)timeout_ms; (void)feedback; return dialog(screen, FAKE_MESSAGE, text) ? 0 : -1;
}
int bread_app_document(BreadApp *app, uint32_t screen, const char *text) { (void)app; return dialog(screen, FAKE_DOCUMENT, text) ? 0 : -1; }
int bread_app_wait(BreadApp *app, uint32_t screen, const char *message, unsigned flags) { (void)app; (void)flags; return dialog(screen, FAKE_WAIT, message) ? 0 : -1; }
int bread_app_rows(BreadApp *app, uint32_t screen, const BrtRow *rows, size_t count) {
    (void)app;
    FakeScreen *s = find(screen);
    if (!s) return -1;
    s->count = 0;
    for (size_t i = 0; i < count; ++i) if (!add(screen, i, rows[i].id, FAKE_ROW, rows[i].label)) return -1;
    return 0;
}
int bread_app_insert_row(BreadApp *app, uint32_t screen, size_t index, uint32_t id, const char *label) {
    (void)app; return add(screen, index, id, FAKE_ROW, label) ? 0 : -1;
}
int bread_app_label(BreadApp *app, uint32_t screen, size_t index, const char *text) {
    (void)app;
    FakeScreen *s = find(screen);
    if (!s || index >= s->count) return -1;
    snprintf(s->rows[index].text, sizeof(s->rows[index].text), "%s", text);
    return 0;
}
int bread_app_add_status(BreadApp *app, uint32_t screen, uint32_t id, const char *text, unsigned flags) {
    (void)app; (void)flags;
    FakeScreen *s = find(screen);
    return s && add(screen, s->count, id, FAKE_STATUS, text) ? 0 : -1;
}
int bread_app_set_status(BreadApp *app, uint32_t screen, uint32_t id, const char *text, int announce) {
    (void)app;
    FakeRow *r = row(screen, id);
    if (!r || r->kind != FAKE_STATUS) return -1;
    snprintf(r->text, sizeof(r->text), "%s", text);
    r->announced += announce != 0;
    return 0;
}
int bread_app_feedback(BreadApp *app, int feedback) { (void)app; fake.feedback = feedback; ++fake.feedbacks; return 1; }
int bread_app_present(BreadApp *app, const BreadAppFrame *frame, size_t *extent, size_t *occupied) {
    (void)app;
    if (fake.screens[fake.depth - 1].kind != FAKE_SURFACE) return 0;
    snprintf(fake.frame, sizeof(fake.frame), "%s", frame->text);
    fake.frame_pan = frame->pan; fake.frame_computer = frame->computer; ++fake.presents;
    *extent = strlen(frame->text);
    *occupied = *extent - frame->pan < (size_t)fake.cells ? *extent - frame->pan : (size_t)fake.cells;
    return 1;
}
