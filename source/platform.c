/* Share the tested native lifecycle/input adapter without linking terminal
 * emulation or starting a shell. Keep this app's bus identity separate. */
#define OWNER_PLATFORM_BUS_NAME "com.humanware.app.owner_braillescale"
static void (*resume_handler)(const char *);
static void resume_argument(const char *argument) {
    if (resume_handler) resume_handler(argument);
}
#define OWNER_PLATFORM_RESUME_ARGUMENT(argument) resume_argument(argument)
#include "../shared/shell/platform.c"

void platform_set_resume_handler(void (*handler)(const char *)) {
    resume_handler = handler;
}
void platform_device_settings(void) { platform_focus_activity(7, ""); }

static int preferred_translation(const char *text, unsigned char *out, int capacity) {
    DBusMessage *response = answer(call("com.humanware.service.brailletranslator", "/translator",
        "braille.translator", "getPreferredBrailleTranslatorForDisplay"));
    if (!response) return -1;
    char table[256]; int good = !strcmp(p_dbus_message_get_signature(response), "(isbs)");
    if (good) {
        DBusMessageIter top, fields;
        p_dbus_message_iter_init(response, &top); p_dbus_message_iter_recurse(&top, &fields);
        for (int i = 0; i < 3; ++i) p_dbus_message_iter_next(&fields);
        const char *name; p_dbus_message_iter_get_basic(&fields, &name);
        good = *name && strlen(name) < sizeof(table);
        if (good) strcpy(table, name);
    }
    p_dbus_message_unref(response);
    size_t length = strlen(text);
    if (!good || length > 160) return -1;
    dbus_uint32_t unicode[160];
    for (size_t i = 0; i < length; ++i) unicode[i] = (unsigned char)text[i];
    const dbus_uint32_t *input = unicode; const char *identifier = table;
    DBusMessage *request = call("com.humanware.service.brailletranslator", "/translator", "braille.translator", "forwardW");
    if (!request) return -1;
    dbus_int32_t cursor = 0;
    p_dbus_message_append_args(request, DBUS_TYPE_STRING, &identifier,
        DBUS_TYPE_ARRAY, DBUS_TYPE_UINT32, &input, (int)length, DBUS_TYPE_INT32, &cursor, DBUS_TYPE_INVALID);
    response = answer(request);
    if (!response) return -1;
    int count = -1;
    if (!strcmp(p_dbus_message_get_signature(response), "(biaiabauaus)")) {
        DBusMessageIter top, fields, array; dbus_bool_t forward;
        p_dbus_message_iter_init(response, &top); p_dbus_message_iter_recurse(&top, &fields);
        p_dbus_message_iter_get_basic(&fields, &forward);
        if (forward) {
            for (int i = 0; i < 4; ++i) p_dbus_message_iter_next(&fields);
            p_dbus_message_iter_recurse(&fields, &array);
            const dbus_uint32_t *dots;
            p_dbus_message_iter_get_fixed_array(&array, &dots, &count);
            if (count < 0 || count > capacity) count = -1;
            for (int i = 0; i < count; ++i) {
                if (dots[i] < 0x2800 || dots[i] > 0x28ff) { count = -1; break; }
                out[i] = (unsigned char)(dots[i] - 0x2800);
            }
        }
    }
    p_dbus_message_unref(response);
    return count;
}
int platform_preferred_probe(void) {
    unsigned char cells[320];
    int count = preferred_translation("braillescale connected", cells, sizeof(cells));
    return count > 0 && count <= 80;
}
int platform_text_frame(const char *text, int width, size_t pan, int computer, unsigned long expected) {
    if (width < 1 || width > 80) return 0;
    if (computer) {
        uint32_t unicode[80]; size_t length = strlen(text);
        for (int i = 0; i < width; ++i) unicode[i] = pan + (size_t)i < length ? (unsigned char)text[pan+i] : ' ';
        return platform_frame(unicode, width, -1, expected);
    }
    unsigned char translated[320], cells[80] = {0};
    int count = preferred_translation(text, translated, sizeof(translated));
    if (count < 0) return 0;
    if (count && pan >= (size_t)count) pan = ((size_t)count - 1) / (size_t)width * (size_t)width;
    for (int i = 0; i < width && pan+(size_t)i < (size_t)count; ++i) cells[i] = translated[pan+i];
    if (!platform_pump(0) || !platform_active() || expected != generation) return 0;
    return write(display, cells, (size_t)width) == width;
}
