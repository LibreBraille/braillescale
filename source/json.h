#ifndef BS_JSON_H
#define BS_JSON_H
#include <stddef.h>
#define BS_JSON_TOKENS 2048
typedef struct {
    int type, start, end, next, count;
} bs_token;
typedef struct {
    const char *text;
    size_t length;
    int count;
    bs_token t[BS_JSON_TOKENS];
} bs_json;
enum { BS_J_OBJECT = 1, BS_J_ARRAY, BS_J_STRING, BS_J_PRIMITIVE };
int bs_json_parse(bs_json *j, const char *text, size_t length);
int bs_json_get(const bs_json *j, int object, const char *key);
int bs_json_string(const bs_json *j, int token, char *out, size_t capacity);
int bs_json_equal(const bs_json *j, int token, const char *literal);
#endif
