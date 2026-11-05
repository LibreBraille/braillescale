#include "json.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "compat.h"
typedef struct {
    bs_json *j;
    size_t p;
} parser;
static void space(parser *p) {
    while (p->p < p->j->length && strchr(" \r\n\t", p->j->text[p->p]))
        p->p++;
}
static int hex(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
static int value(parser *p, int depth) {
    bs_json *j = p->j;
    space(p);
    if (depth > 24 || p->p >= j->length || j->count >= BS_JSON_TOKENS)
        return -1;
    int id = j->count++;
    bs_token *t = &j->t[id];
    memset(t, 0, sizeof *t);
    t->start = (int)p->p;
    char c = j->text[p->p++];
    if (c == '{' || c == '[') {
        t->type = c == '{' ? BS_J_OBJECT : BS_J_ARRAY;
        space(p);
        char end = c == '{' ? '}' : ']';
        if (p->p < j->length && j->text[p->p] == end) {
            p->p++;
            goto done;
        }
        for (;;) {
            if (c == '{') {
                space(p);
                if (p->p >= j->length || j->text[p->p] != '"')
                    return -1;
                int key = value(p, depth + 1);
                if (key < 0)
                    return -1;
                /* Duplicate keys are ambiguous and therefore invalid. */
                for (int k = id + 1; k < key;) {
                    char a[512], b[512];
                    if (bs_json_string(j, k, a, sizeof a) < 0 ||
                        bs_json_string(j, key, b, sizeof b) < 0)
                        return -1;
                    if (!strcmp(a, b))
                        return -1;
                    k = j->t[k + 1].next;
                }
                space(p);
                if (p->p >= j->length || j->text[p->p++] != ':')
                    return -1;
            }
            if (value(p, depth + 1) < 0)
                return -1;
            t->count++;
            space(p);
            if (p->p >= j->length)
                return -1;
            c = j->text[t->start];
            char sep = j->text[p->p++];
            if (sep == end)
                break;
            if (sep != ',')
                return -1;
        }
    } else if (c == '"') {
        t->type = BS_J_STRING;
        int closed = 0;
        while (p->p < j->length) {
            unsigned char x = (unsigned char)j->text[p->p++];
            if (x == '"') {
                closed = 1;
                break;
            }
            if (x < 32)
                return -1;
            if (x == '\\') {
                if (p->p >= j->length)
                    return -1;
                char e = j->text[p->p++];
                if (e == 'u') {
                    for (int n = 0; n < 4; n++) {
                        if (p->p >= j->length || !hex(j->text[p->p++]))
                            return -1;
                    }
                } else if (!strchr("\"\\/bfnrt", e))
                    return -1;
            }
        }
        if (!closed)
            return -1;
    } else {
        t->type = BS_J_PRIMITIVE;
        while (p->p < j->length && !strchr(" ,}\r\n\t]", j->text[p->p]))
            p->p++;
        size_t n = p->p - (size_t)t->start;
        const char *s = j->text + t->start;
        if (!((n == 4 && !memcmp(s, "true", 4)) || (n == 5 && !memcmp(s, "false", 5)) ||
              (n == 4 && !memcmp(s, "null", 4)))) {
            size_t q = 0;
            if (s[q] == '-')
                q++;
            if (q >= n)
                return -1;
            if (s[q] == '0')
                q++;
            else {
                if (s[q] < '1' || s[q] > '9')
                    return -1;
                while (q < n && isdigit((unsigned char)s[q]))
                    q++;
            }
            if (q < n && s[q] == '.') {
                q++;
                size_t k = q;
                while (q < n && isdigit((unsigned char)s[q]))
                    q++;
                if (q == k)
                    return -1;
            }
            if (q < n && (s[q] == 'e' || s[q] == 'E')) {
                q++;
                if (q < n && (s[q] == '+' || s[q] == '-'))
                    q++;
                size_t k = q;
                while (q < n && isdigit((unsigned char)s[q]))
                    q++;
                if (q == k)
                    return -1;
            }
            if (q != n)
                return -1;
        }
    }
done:
    t->end = (int)p->p;
    t->next = j->count;
    return id;
}
int bs_json_parse(bs_json *j, const char *text, size_t length) {
    if (!j || !text || !length || length > 65536)
        return -1;
    j->text = text;
    j->length = length;
    j->count = 0;
    parser p = {j, 0};
    if (value(&p, 0) != 0)
        return -1;
    space(&p);
    return p.p == length ? 0 : -1;
}
int bs_json_string(const bs_json *j, int token, char *out, size_t cap) {
    if (token < 0 || token >= j->count || j->t[token].type != BS_J_STRING || !cap)
        return -1;
    size_t n = 0;
    for (int p = j->t[token].start + 1; p < j->t[token].end - 1; p++) {
        unsigned char c = (unsigned char)j->text[p];
        if (c == '\\') {
            c = (unsigned char)j->text[++p];
            if (c == 'u') {
                char h[5];
                memcpy(h, j->text + p + 1, 4);
                h[4] = 0;
                unsigned long v = strtoul(h, 0, 16);
                if (v < 32 || v > 126)
                    return -1;
                c = (unsigned char)v;
                p += 4;
            } else {
                switch (c) {
                case 'n':
                    c = '\n';
                    break;
                case 'r':
                    c = '\r';
                    break;
                case 't':
                    c = '\t';
                    break;
                case 'b':
                    c = '\b';
                    break;
                case 'f':
                    c = '\f';
                    break;
                default:
                    break;
                }
            }
        }
        if (c < 32 || c > 126 || n + 1 >= cap)
            return -1;
        out[n++] = (char)c;
    }
    out[n] = 0;
    return (int)n;
}
int bs_json_get(const bs_json *j, int obj, const char *key) {
    if (obj < 0 || obj >= j->count || j->t[obj].type != BS_J_OBJECT)
        return -1;
    for (int k = obj + 1; k < j->t[obj].next;) {
        char name[512];
        if (bs_json_string(j, k, name, sizeof name) < 0)
            return -1;
        int v = k + 1;
        if (!strcmp(name, key))
            return v;
        k = j->t[v].next;
    }
    return -1;
}
int bs_json_equal(const bs_json *j, int t, const char *s) {
    return t >= 0 && t < j->count && (size_t)(j->t[t].end - j->t[t].start) == strlen(s) &&
           !memcmp(j->text + j->t[t].start, s, strlen(s));
}
