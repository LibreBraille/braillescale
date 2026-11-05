#define _GNU_SOURCE
#include <assert.h>
#include <dbus/dbus.h>
#include <stdio.h>
#include <string.h>
#define OWNER_SHELL_PLATFORM_TEST
#include "../source/platform.c"

static int argument_calls, focus_calls;
static dbus_uint32_t simulated_peer;
static char last_argument[80];
static void argument_received(const char *argument) {
    ++argument_calls; snprintf(last_argument, sizeof last_argument, "%s", argument);
}
static void focus_received(int active_state) { (void)active_state; ++focus_calls; }
static dbus_bool_t fake_send(DBusConnection *c, DBusMessage *m, dbus_uint32_t *serial) {
    (void)c; (void)m; (void)serial; return TRUE;
}
static void fake_flush(DBusConnection *c) { (void)c; }
static DBusMessage *fake_peer(DBusConnection *c, DBusMessage *m, int ms, DBusError *e) {
    (void)c; (void)m; (void)ms; (void)e;
    DBusMessage *response = dbus_message_new(DBUS_MESSAGE_TYPE_METHOD_RETURN);
    assert(dbus_message_append_args(response, DBUS_TYPE_UINT32, &simulated_peer, DBUS_TYPE_INVALID));
    return response;
}
static DBusHandlerResult resume(const char *sender, int valid) {
    DBusMessage *message = dbus_message_new_method_call(OWNER_PLATFORM_BUS_NAME,
        "/appFocusManagement", "hwcommon.appFocusManagement", "onResume");
    assert(message && dbus_message_set_sender(message, sender));
    dbus_message_set_serial(message, 1);
    if (valid) {
        const char *argument = "braillescale:file-sharing";
        assert(dbus_message_append_args(message, DBUS_TYPE_STRING, &argument, DBUS_TYPE_INVALID));
    } else {
        dbus_int32_t invalid = 1;
        assert(dbus_message_append_args(message, DBUS_TYPE_INT32, &invalid, DBUS_TYPE_INVALID));
    }
    DBusHandlerResult result = method(NULL, message, NULL);
    dbus_message_unref(message);
    return result;
}
int main(void) {
    assert(load());
    p_dbus_connection_send = fake_send;
    p_dbus_connection_flush = fake_flush;
    p_dbus_connection_send_with_reply_and_block = fake_peer;
    strcpy(baker_owner, ":1.42"); baker_pid = 1234; on_focus = focus_received;
    platform_set_resume_handler(argument_received);
    simulated_peer = 999;
    assert(resume(":1.99", 1) == DBUS_HANDLER_RESULT_NOT_YET_HANDLED);
    assert(argument_calls == 0 && focus_calls == 0);
    assert(resume(":1.42", 1) == DBUS_HANDLER_RESULT_HANDLED);
    assert(argument_calls == 1 && focus_calls == 1);
    assert(!strcmp(last_argument, "braillescale:file-sharing"));
    simulated_peer = baker_pid;
    assert(resume(":1.43", 1) == DBUS_HANDLER_RESULT_HANDLED);
    assert(argument_calls == 2 && focus_calls == 2);
    assert(resume(":1.42", 0) == DBUS_HANDLER_RESULT_HANDLED);
    assert(argument_calls == 2);
    platform_set_resume_handler(NULL);
    assert(resume(":1.42", 1) == DBUS_HANDLER_RESULT_HANDLED);
    assert(argument_calls == 2);
    puts("trusted resume: spoof rejected, Baker PID accepted, malformed args ignored");
}
