/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

/* A one-shot challenge protects the USB window from line noise and stale
 * commands. Studio owners also require local unlock. No persistent request. */
struct update_gate { uint32_t challenge, issued; };
static inline int update_hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
static inline bool update_consume(struct update_gate *g, const char *line, uint32_t now) {
    uint32_t expected = g->challenge;
    g->challenge = 0;
    if (!expected || now - g->issued >= 10000u ||
        strlen(line) != 18 || memcmp(line, "zfu1 boot ", 10)) return false;
    uint32_t n = 0;
    for (int i = 10; i < 18; i++) {
        int d = update_hex_digit(line[i]);
        if (d < 0) return false;
        n = (n << 4) | (unsigned)d;
    }
    return n == expected;
}

struct update_line { char bytes[32]; unsigned len; bool discard; };
static inline bool update_feed(struct update_line *line, unsigned char c, char *out) {
    if (c == '\n') {
        unsigned len = line->len;
        if (len && line->bytes[len-1] == '\r') len--;
        bool ready = !line->discard && len >= 5 && !memcmp(line->bytes,"zfu1 ",5);
        if (ready) { memcpy(out,line->bytes,len); out[len]='\0'; }
        line->len = 0; line->discard = false;
        return ready;
    }
    if (c == 0 || c > 0x7e || (c < 0x20 && c != '\r') || line->len >= sizeof(line->bytes)-1)
        line->discard = true;
    if (!line->discard) line->bytes[line->len++] = (char)c;
    return false;
}
