#ifndef HUB_JSON_UTIL_H
#define HUB_JSON_UTIL_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Minimal dependency-free JSON reader/writer helpers */
const char *json_skip_ws(const char *p);
const char *json_skip_value(const char *p);
const char *json_parse_string(const char *p, char *out, size_t out_size);
const char *json_parse_int(const char *p, int64_t *out);
const char *json_parse_bool(const char *p, int *out);

/* Find top-level key inside a JSON object starting at obj ('{').
 * Returns pointer to the value token, or NULL if not found. */
const char *json_object_get(const char *obj, const char *key);

/* Convenience getters on a JSON object */
int json_object_get_string(const char *obj, const char *key, char *out, size_t out_size);
int json_object_get_int(const char *obj, const char *key, int64_t *out);
int json_object_get_bool(const char *obj, const char *key, int *out);

/* Write a properly escaped JSON string literal including quotes */
void json_write_escaped_string(FILE *fp, const char *s);

#endif /* HUB_JSON_UTIL_H */
