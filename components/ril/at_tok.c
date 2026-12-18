// SPDX-License-Identifier: Apache-2.0
/*
 * Tokenizer for one line of an AT response; behaviour is specified in
 * SPEC.md §5 and compared with the stock tokenizer by the differential test.
 * at_tok_start leaves the pointer just after the first ':', next_token takes
 * a quoted field or text up to the next comma, nextint stores the parsed value
 * even when it returns -1, nextbool accepts only 0/1, and nextstr stores
 * next_token's result (which may be NULL).
 */
#include "at_tok.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* Skip the blanks that follow the ':' or a comma. */
static void skip_white_space(char** p_cur) {
    if (!*p_cur) return;
    while (**p_cur != '\0' && isspace((unsigned char)**p_cur) != 0) (*p_cur)++;
}

/* Skip whatever is left in the current field, and the comma after it. */
static void skip_next_comma(char** p_cur) {
    if (!*p_cur) return;
    while (**p_cur != '\0' && **p_cur != ',') (*p_cur)++;
    if (**p_cur == ',') (*p_cur)++;
}

/* One field: a quoted string (quote and following comma consumed) or the
 * text up to the next comma. Returns NULL only when nothing is left. */
static char* next_token(char** p_cur) {
    char* ret = NULL;

    skip_white_space(p_cur);
    if (!*p_cur) {
        ret = NULL;
    } else if (**p_cur == '"') {
        (*p_cur)++;
        ret = strsep(p_cur, "\"");
        skip_next_comma(p_cur);
    } else {
        ret = strsep(p_cur, ",");
    }
    return ret;
}

int at_tok_start(char** p_cur) {
    char* p;

    if (!*p_cur) return -1;
    p = strchr(*p_cur, ':');
    if (!p) {
        *p_cur = NULL;
        return -1;
    }
    *p_cur = p + 1;
    return 0;
}

int at_tok_char(char** p_cur) {
    char* p;

    if (!*p_cur) return -1;
    p = strchr(*p_cur, '(');
    if (!p) {
        *p_cur = NULL;
        return -1;
    }
    *p_cur = p + 1;
    return 0;
}

int at_tok_hasmore(char** p_cur) {
    return !(*p_cur == NULL || **p_cur == '\0');
}

static int nextint_base(char** p_cur, int* p_out, int base, int is_unsigned) {
    char* ret;
    char* end;
    long value;

    if (!*p_cur) return -1;
    ret = next_token(p_cur);
    if (!ret) return -1;
    if (is_unsigned)
        value = (long)strtoul(ret, &end, base);
    else
        value = strtol(ret, &end, base);
    *p_out = (int)value;
    return end == ret ? -1 : 0;
}

int at_tok_nextint(char** p_cur, int* p_out) {
    return nextint_base(p_cur, p_out, 10, 0);
}

int at_tok_nexthexint(char** p_cur, int* p_out) {
    return nextint_base(p_cur, p_out, 16, 1);
}

int at_tok_nextbool(char** p_cur, char* p_out) {
    int ret;
    int result;

    ret = at_tok_nextint(p_cur, &result);
    if (ret < 0) return -1;
    /* Only 0 and 1 are accepted; other values fail like SPEC.md §5 says. */
    if (!(result == 0 || result == 1)) return -1;
    if (p_out) *p_out = (char)result;
    return ret;
}

int at_tok_nextstr(char** p_cur, char** p_out) {
    if (!*p_cur) return -1;
    *p_out = next_token(p_cur);
    return 0;
}
