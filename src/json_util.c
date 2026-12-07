#include "json_util.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

const char *json_skip_ws(const char *p) {
    if (!p) return NULL;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    return p;
}

static const char *skip_string(const char *p) {
    if (!p || *p != '"') return NULL;
    p++;
    while (*p) {
        if (*p == '\\') {
            p++;
            if (!*p) return NULL;
            p++;
        } else if (*p == '"') {
            return p + 1;
        } else {
            p++;
        }
    }
    return NULL;
}

const char *json_skip_value(const char *p) {
    p = json_skip_ws(p);
    if (!p || !*p) return NULL;

    if (*p == '"') {
        return skip_string(p);
    }
    if (*p == '{' || *p == '[') {
        char open = *p;
        char close = (open == '{') ? '}' : ']';
        int depth = 1;
        p++;
        while (*p && depth > 0) {
            if (*p == '"') {
                p = skip_string(p);
                if (!p) return NULL;
            } else if (*p == open) {
                depth++;
                p++;
            } else if (*p == close) {
                depth--;
                p++;
            } else {
                p++;
            }
        }
        return (depth == 0) ? p : NULL;
    }

    /* number, boolean, or null */
    while (*p && *p != ',' && *p != '}' && *p != ']' &&
           *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        p++;
    }
    return p;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

const char *json_parse_string(const char *p, char *out, size_t out_size) {
    p = json_skip_ws(p);
    if (!p || *p != '"') return NULL;
    p++;

    size_t idx = 0;
    while (*p) {
        if (*p == '"') {
            if (out && out_size > 0) {
                out[idx < out_size ? idx : out_size - 1] = '\0';
            }
            return p + 1;
        }
        char ch = *p++;
        if (ch == '\\') {
            if (!*p) return NULL;
            char esc = *p++;
            switch (esc) {
                case '"':  ch = '"';  break;
                case '\\': ch = '\\'; break;
                case '/':  ch = '/';  break;
                case 'b':  ch = '\b'; break;
                case 'f':  ch = '\f'; break;
                case 'n':  ch = '\n'; break;
                case 'r':  ch = '\r'; break;
                case 't':  ch = '\t'; break;
                case 'u': {
                    if (!p[0] || !p[1] || !p[2] || !p[3]) return NULL;
                    int h0 = hex_val(p[0]), h1 = hex_val(p[1]);
                    int h2 = hex_val(p[2]), h3 = hex_val(p[3]);
                    if (h0 < 0 || h1 < 0 || h2 < 0 || h3 < 0) return NULL;
                    unsigned code = (unsigned)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                    p += 4;
                    ch = (code < 0x80) ? (char)code : '?';
                    break;
                }
                default:
                    ch = esc;
                    break;
            }
        }
        if (out && idx + 1 < out_size) {
            out[idx++] = ch;
        }
    }
    return NULL;
}

const char *json_parse_int(const char *p, int64_t *out) {
    p = json_skip_ws(p);
    if (!p || (!isdigit((unsigned char)*p) && *p != '-')) return NULL;
    char *end = NULL;
    long long v = strtoll(p, &end, 10);
    if (end == p) return NULL;
    if (out) *out = (int64_t)v;
    return end;
}

const char *json_parse_bool(const char *p, int *out) {
    p = json_skip_ws(p);
    if (!p) return NULL;
    if (strncmp(p, "true", 4) == 0) {
        if (out) *out = 1;
        return p + 4;
    }
    if (strncmp(p, "false", 5) == 0) {
        if (out) *out = 0;
        return p + 5;
    }
    return NULL;
}

const char *json_object_get(const char *obj, const char *key) {
    if (!obj || !key) return NULL;
    const char *p = json_skip_ws(obj);
    if (!p || *p != '{') return NULL;
    p = json_skip_ws(p + 1);

    char cur_key[256];
    while (p && *p && *p != '}') {
        p = json_parse_string(p, cur_key, sizeof(cur_key));
        if (!p) return NULL;
        p = json_skip_ws(p);
        if (*p != ':') return NULL;
        p = json_skip_ws(p + 1);

        if (strcmp(cur_key, key) == 0) {
            return p;
        }
        p = json_skip_value(p);
        if (!p) return NULL;
        p = json_skip_ws(p);
        if (*p == ',') {
            p = json_skip_ws(p + 1);
        }
    }
    return NULL;
}

int json_object_get_string(const char *obj, const char *key, char *out, size_t out_size) {
    const char *val = json_object_get(obj, key);
    if (!val) return -1;
    return json_parse_string(val, out, out_size) ? 0 : -1;
}

int json_object_get_int(const char *obj, const char *key, int64_t *out) {
    const char *val = json_object_get(obj, key);
    if (!val) return -1;
    return json_parse_int(val, out) ? 0 : -1;
}

int json_object_get_bool(const char *obj, const char *key, int *out) {
    const char *val = json_object_get(obj, key);
    if (!val) return -1;
    return json_parse_bool(val, out) ? 0 : -1;
}

void json_write_escaped_string(FILE *fp, const char *s) {
    fputc('"', fp);
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
            switch (*p) {
                case '"':  fputs("\\\"", fp); break;
                case '\\': fputs("\\\\", fp); break;
                case '\b': fputs("\\b", fp);  break;
                case '\f': fputs("\\f", fp);  break;
                case '\n': fputs("\\n", fp);  break;
                case '\r': fputs("\\r", fp);  break;
                case '\t': fputs("\\t", fp);  break;
                default:
                    if (*p < 0x20) {
                        fprintf(fp, "\\u%04x", *p);
                    } else {
                        fputc(*p, fp);
                    }
                    break;
            }
        }
    }
    fputc('"', fp);
}
