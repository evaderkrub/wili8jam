/*
 * p8_preprocess.c — PICO-8 Lua dialect → standard Lua 5.4 preprocessor
 *
 * Single-pass, line-oriented transform. Allocates output via TLSF on PSRAM.
 */

#include "p8_preprocess.h"
#include "tlsf/tlsf.h"
#include <string.h>
#include <stdbool.h>
#include <ctype.h>
#include <stdio.h>
#include <stdint.h>

static tlsf_t s_tlsf;

/* Short-form `if(c)body` whose body opens a MULTI-LINE long string
 * (`if(a)x=[[…` … `]]`) can't take its closing `end` at end-of-line — it
 * would land inside the string. Count them here and emit the `end`(s) right
 * after the long string closes. Reset per p8_preprocess() run. */
static int s_pending_end;

void p8_preprocess_init(void *tlsf_handle) {
    s_tlsf = (tlsf_t)tlsf_handle;
}

/* --- Dynamic buffer --- */

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} buf_t;

static bool buf_init(buf_t *b, size_t initial) {
    b->data = (char *)tlsf_malloc(s_tlsf, initial);
    if (!b->data) return false;
    b->len = 0;
    b->cap = initial;
    return true;
}

static bool buf_grow(buf_t *b, size_t need) {
    if (b->len + need <= b->cap) return true;
    size_t newcap = b->cap * 2;
    if (newcap < b->len + need) newcap = b->len + need;
    char *nd = (char *)tlsf_realloc(s_tlsf, b->data, newcap);
    if (!nd) return false;
    b->data = nd;
    b->cap = newcap;
    return true;
}

static bool buf_append(buf_t *b, const char *s, size_t n) {
    if (!buf_grow(b, n)) return false;
    memcpy(b->data + b->len, s, n);
    b->len += n;
    return true;
}

static bool buf_putc(buf_t *b, char c) {
    return buf_append(b, &c, 1);
}

static bool buf_puts(buf_t *b, const char *s) {
    return buf_append(b, s, strlen(s));
}

/* --- Forward declarations for helpers used in post-pass --- */
static size_t skip_ws(const char *s, size_t i, size_t len);
static bool match_keyword(const char *s, size_t pos, size_t len, const char *kw);
static bool is_value_before(const char *line, size_t pos);

/* --- String literal / long-string detection helpers --- */

/* Check if pos starts a long string/comment opening bracket: [=*[ */
static int long_bracket_level(const char *s, size_t pos, size_t len) {
    if (pos >= len || s[pos] != '[') return -1;
    size_t i = pos + 1;
    int level = 0;
    while (i < len && s[i] == '=') { level++; i++; }
    if (i < len && s[i] == '[') return level;
    return -1;
}

/* Skip past the closing long bracket ]=*] of given level. Returns index after it, or len if not found. */
static size_t skip_long_bracket(const char *s, size_t pos, size_t len, int level) {
    while (pos < len) {
        if (s[pos] == ']') {
            size_t j = pos + 1;
            int cnt = 0;
            while (j < len && s[j] == '=') { cnt++; j++; }
            if (cnt == level && j < len && s[j] == ']')
                return j + 1;
        }
        pos++;
    }
    /* Unterminated. Return an out-of-band sentinel: a close bracket at the
       very end of the line returns j+1 == len, so `len` itself must mean
       "terminated exactly at EOL", not "unterminated". */
    return (size_t)-1;
}

/* Skip a quoted string starting at s[pos] (pos points to the opening quote).
   Returns index after closing quote, or len if unterminated. */
static size_t skip_string(const char *s, size_t pos, size_t len) {
    char q = s[pos];
    pos++;
    while (pos < len) {
        if (s[pos] == '\\') { pos += 2; continue; }
        if (s[pos] == q) return pos + 1;
        if (s[pos] == '\n') return pos; /* unterminated */
        pos++;
    }
    return len;
}

/* --- Line extraction helper --- */

/* Get the next line from src starting at *pos. Sets *line_start, *line_len.
   Advances *pos past the newline. Handles \r\n, \n, \r. */
static bool next_line(const char *src, size_t src_len, size_t *pos,
                      const char **line_start, size_t *line_len) {
    if (*pos >= src_len) return false;
    *line_start = src + *pos;
    size_t start = *pos;
    while (*pos < src_len && src[*pos] != '\n' && src[*pos] != '\r')
        (*pos)++;
    *line_len = *pos - start;
    /* consume newline */
    if (*pos < src_len) {
        if (src[*pos] == '\r') {
            (*pos)++;
            if (*pos < src_len && src[*pos] == '\n') (*pos)++;
        } else {
            (*pos)++;
        }
    }
    return true;
}

/* --- Identifier helpers --- */

static bool is_ident_char(char c) {
    /* Bytes >= 0x80 are P8SCII glyph chars — valid identifier chars in
     * PICO-8's Lua (carts use them as variable names). */
    return isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80;
}

/* Chars that can START an identifier (everything but digits). A digit→start
   transition is a token boundary in minified PICO-8 (`1if`, `10n.e+=1`). */
static bool is_ident_start_char(char c) {
    return isalpha((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80;
}

/* --- Per-line transforms --- */

/*
 * Process a single line (without trailing newline) and append the
 * transformed result to buf. We track whether we're inside a long
 * string/comment that spans multiple lines via *in_long and *long_level.
 */
static bool process_line(buf_t *out, const char *line, size_t len,
                         bool *in_long, int *long_level);

/* Check if line (trimmed) starts with backslash for line continuation.
   PICO-8: backslash at end of line = continuation. We join lines. */

/* --- Main entry point --- */

char *p8_preprocess(const char *src, size_t src_len, size_t *out_len) {
    if (!s_tlsf) return NULL;
    s_pending_end = 0;

    /* Estimate output size: usually similar to input, with some expansion */
    buf_t out;
    if (!buf_init(&out, src_len + src_len / 4 + 256))
        return NULL;

    bool in_long = false;
    int long_level = 0;

    size_t pos = 0;
    const char *line;
    size_t line_len;

    /* Line continuation buffer */
    buf_t joined;
    if (!buf_init(&joined, 512)) {
        tlsf_free(s_tlsf, out.data);
        return NULL;
    }

    while (next_line(src, src_len, &pos, &line, &line_len)) {
        /* Handle backslash line continuation */
        if (!in_long && line_len > 0 && line[line_len - 1] == '\\') {
            buf_append(&joined, line, line_len - 1);
            buf_putc(&joined, ' ');
            continue;
        }

        /* PICO-8 allows the RHS of a compound assignment to start on the
         * next line (`peephole +=` ⏎ `expr`). Our expansion is line-based,
         * so join such lines. Only when the trailing op is real code — not
         * inside a comment or string. */
        if (!in_long && line_len > 0) {
            size_t e = line_len;
            while (e > 0 && (line[e-1] == ' ' || line[e-1] == '\t' || line[e-1] == '\r')) e--;
            if (e >= 2 && line[e-1] == '=') {
                char pv = line[e-2];
                if (pv == '+' || pv == '-' || pv == '*' || pv == '/' || pv == '%' ||
                    pv == '\\' || pv == '|' || pv == '&' || pv == '^' || pv == '<' ||
                    pv == '>' || pv == '.') {
                    /* Verify no comment starts before the op */
                    bool in_comment = false;
                    size_t s = 0;
                    while (s + 1 < e) {
                        if (line[s] == '"' || line[s] == '\'') { s = skip_string(line, s, e); continue; }
                        if ((line[s] == '-' && line[s+1] == '-') ||
                            (line[s] == '/' && line[s+1] == '/')) { in_comment = true; break; }
                        s++;
                    }
                    if (!in_comment) {
                        buf_append(&joined, line, e);
                        buf_putc(&joined, ' ');
                        continue;
                    }
                }
            }
        }

        const char *proc_line = line;
        size_t proc_len = line_len;

        if (joined.len > 0) {
            buf_append(&joined, line, line_len);
            proc_line = joined.data;
            proc_len = joined.len;
        }

        if (!process_line(&out, proc_line, proc_len, &in_long, &long_level)) {
            tlsf_free(s_tlsf, out.data);
            tlsf_free(s_tlsf, joined.data);
            return NULL;
        }
        buf_putc(&out, '\n');

        joined.len = 0;
    }

    /* Handle trailing continuation without final newline */
    if (joined.len > 0) {
        if (!process_line(&out, joined.data, joined.len, &in_long, &long_level)) {
            tlsf_free(s_tlsf, out.data);
            tlsf_free(s_tlsf, joined.data);
            return NULL;
        }
        buf_putc(&out, '\n');
    }

    tlsf_free(s_tlsf, joined.data);

    /* --- Post-pass: fix multi-line "if (...) do" → "if ... then" --- */
    /* PICO-8 allows if conditions to span multiple lines, with "do" on a
       subsequent line meaning "then". The line-by-line pass can't catch this.
       Scan the output for unresolved "if" followed by "do" and fix them. */
    {
        size_t i = 0;
        while (i < out.len) {
            /* Skip strings and comments */
            if (out.data[i] == '"' || out.data[i] == '\'') {
                i = skip_string(out.data, i, out.len);
                continue;
            }
            if (out.data[i] == '-' && i + 1 < out.len && out.data[i+1] == '-') {
                /* Skip to end of line */
                while (i < out.len && out.data[i] != '\n') i++;
                continue;
            }
            if (out.data[i] == '[') {
                int lvl = long_bracket_level(out.data, i, out.len);
                if (lvl >= 0) {
                    i = skip_long_bracket(out.data, i + lvl + 2, out.len, lvl);
                    continue;
                }
            }

            /* Look for "if" (or "elseif") at an ident boundary — without the
             * boundary check the scan would match the `if` inside `gif` etc. */
            size_t kw_skip = 0;
            if (i == 0 || !is_ident_start_char(out.data[i-1])) {
                if (match_keyword(out.data, i, out.len, "elseif")) kw_skip = 6;
                else if (match_keyword(out.data, i, out.len, "if")) kw_skip = 2;
            }
            if (kw_skip) {
                size_t if_pos = i;
                i += kw_skip;
                /* Skip to start of condition */
                size_t p = i;
                while (p < out.len && (out.data[p] == ' ' || out.data[p] == '\t' ||
                       out.data[p] == '\n' || out.data[p] == '\r')) p++;

                /* Scan the condition expression at depth 0 (counting parens,
                 * brackets, braces) for the FIRST `do` or `then` keyword.
                 * Handles all forms uniformly:
                 *   if (...) do            → if (...) then
                 *   if cond do             → if cond then
                 *   if (sub) > x do        → if (sub) > x then
                 * Bails if we hit `end`/`else`/`elseif` first, meaning the
                 * if has neither do nor then on this branch (malformed). */
                size_t after = 0;
                bool ok = false;
                if (p < out.len) {
                    int depth = 0;
                    size_t q = p;
                    while (q < out.len) {
                        char c = out.data[q];
                        if (c == '(' || c == '[' || c == '{') { depth++; q++; continue; }
                        if (c == ')' || c == ']' || c == '}') { if (depth > 0) depth--; q++; continue; }
                        if (c == '"' || c == '\'') { q = skip_string(out.data, q, out.len); continue; }
                        if (c == '-' && q + 1 < out.len && out.data[q+1] == '-') {
                            while (q < out.len && out.data[q] != '\n') q++;
                            continue;
                        }
                        if (depth == 0 &&
                            (q == p || !is_ident_start_char(out.data[q-1]))) {
                            if (match_keyword(out.data, q, out.len, "do") ||
                                match_keyword(out.data, q, out.len, "then")) break;
                            /* If we hit ANY of these before do/then, the if
                             * lacks a proper end-of-condition marker on this
                             * branch — bail out so we don't grab a 'do' that
                             * belongs to a downstream for/while loop. */
                            if (match_keyword(out.data, q, out.len, "end") ||
                                match_keyword(out.data, q, out.len, "else") ||
                                match_keyword(out.data, q, out.len, "elseif") ||
                                match_keyword(out.data, q, out.len, "for") ||
                                match_keyword(out.data, q, out.len, "while") ||
                                match_keyword(out.data, q, out.len, "repeat") ||
                                match_keyword(out.data, q, out.len, "until") ||
                                match_keyword(out.data, q, out.len, "return") ||
                                match_keyword(out.data, q, out.len, "local") ||
                                match_keyword(out.data, q, out.len, "break") ||
                                match_keyword(out.data, q, out.len, "goto") ||
                                match_keyword(out.data, q, out.len, "if")) { q = out.len; break; }
                        }
                        if (depth == 0 && out.data[q] == ';') { q = out.len; break; }
                        q++;
                    }
                    if (q < out.len) { after = q; ok = true; }
                }

                if (ok) {
                    if (match_keyword(out.data, after, out.len, "do")) {
                        /* Replace "do" with "then" — need to expand by 2 chars */
                        size_t do_pos = after;
                        if (buf_grow(&out, 2)) {
                            memmove(out.data + do_pos + 4, out.data + do_pos + 2, out.len - do_pos - 2);
                            memcpy(out.data + do_pos, "then", 4);
                            out.len += 2;
                        }
                        i = do_pos + 4;
                        continue;
                    }
                }
                i = if_pos + 2;
                continue;
            }
            i++;
        }
    }

    /* Null-terminate */
    if (!buf_putc(&out, '\0')) {
        tlsf_free(s_tlsf, out.data);
        return NULL;
    }

    if (out_len) *out_len = out.len - 1; /* exclude null terminator */
    return out.data;
}

/* Forward declaration for transform_line_content (called by process_line and try_short_form) */
static bool transform_line_content(buf_t *out, const char *line, size_t len,
                                   bool *in_long, int *long_level);

/* --- Process one line, handling long strings/comments spanning lines --- */

static bool process_line(buf_t *out, const char *line, size_t len,
                         bool *in_long, int *long_level) {
    if (*in_long) {
        /* We're inside a multi-line long string or long comment. Copy until close. */
        size_t i = 0;
        while (i < len) {
            if (line[i] == ']') {
                size_t j = i + 1;
                int cnt = 0;
                while (j < len && line[j] == '=') { cnt++; j++; }
                if (cnt == *long_level && j < len && line[j] == ']') {
                    /* Found closing bracket — output everything up to and including it */
                    buf_append(out, line, j + 1);
                    /* Process remainder of line normally */
                    *in_long = false;
                    size_t r = j + 1;
                    bool res = true;
                    if (r < len)
                        res = transform_line_content(out, line + r, len - r,
                                                     in_long, long_level);
                    /* Deferred `end`s from short-forms whose body opened the
                     * multi-line long string: PICO-8 injects them at the
                     * first NEWLINE OUTSIDE STRINGS. If the remainder
                     * reopened a long string (`]]elseif c do x=d[[…`), this
                     * line's newline is again inside a string — keep
                     * carrying. Otherwise the deferred end(s) go at EOL,
                     * AFTER any trailing code (`]]end yield()` → the
                     * injected end lands after yield(), keeping it inside
                     * the wrapped while). */
                    if (!*in_long) {
                        while (s_pending_end > 0) {
                            buf_puts(out, " end");
                            s_pending_end--;
                        }
                    }
                    return res;
                }
            }
            i++;
        }
        /* Entire line is inside long string */
        buf_append(out, line, len);
        return true;
    }

    return transform_line_content(out, line, len, in_long, long_level);
}

/* --- Check for short-form if/while --- */

/* Skip whitespace, return new index */
static size_t skip_ws(const char *s, size_t i, size_t len) {
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    return i;
}

/* Check if string at pos matches keyword (not followed by ident char) */
static bool match_keyword(const char *s, size_t pos, size_t len, const char *kw) {
    size_t klen = strlen(kw);
    if (pos + klen > len) return false;
    if (memcmp(s + pos, kw, klen) != 0) return false;
    if (pos + klen < len && is_ident_char(s[pos + klen])) return false;
    return true;
}

/* Find the matching close paren for an open paren at s[pos].
   Respects strings and nested parens. Returns index of ')' or len if not found. */
static size_t find_close_paren(const char *s, size_t pos, size_t len) {
    int depth = 1;
    pos++; /* skip opening '(' */
    while (pos < len && depth > 0) {
        char c = s[pos];
        if (c == '(' ) { depth++; pos++; }
        else if (c == ')') { depth--; if (depth == 0) return pos; pos++; }
        else if (c == '"' || c == '\'') { pos = skip_string(s, pos, len); }
        else if (c == '[') {
            int lvl = long_bracket_level(s, pos, len);
            if (lvl >= 0) pos = skip_long_bracket(s, pos + lvl + 2, len, lvl);
            else pos++;
        }
        else pos++;
    }
    return len;
}

/* --- Short-form condition extension ---
 * PICO-8's `if (cond) stmt` shorthand allows the condition to CONTINUE past
 * the close paren: `if (a==1) and b music"10"` has condition
 * `(a==1) and b` and body `music"10"`. We extend the condition through
 * binary-operator/operand chains. */

/* Scan one expression operand at j (unary prefixes + value + postfixes).
   Returns the index after the operand, or 0 on failure. */
static size_t scan_cond_operand(const char *line, size_t j, size_t len) {
    j = skip_ws(line, j, len);
    /* Unary prefixes: not - # ~ and PICO-8 peek ops @ % $ */
    for (;;) {
        if (match_keyword(line, j, len, "not")) { j = skip_ws(line, j + 3, len); continue; }
        if (j < len && (line[j] == '-' || line[j] == '#' || line[j] == '~' ||
                        line[j] == '@' || line[j] == '%' || line[j] == '$')) {
            j = skip_ws(line, j + 1, len); continue;
        }
        break;
    }
    if (j >= len) return 0;
    char c = line[j];
    if (c == '(') {
        size_t cl = find_close_paren(line, j, len);
        if (cl >= len) return 0;
        j = cl + 1;
    } else if (c == '"' || c == '\'') {
        j = skip_string(line, j, len);
    } else if (c == '{') {
        int d = 1; j++;
        while (j < len && d > 0) {
            if (line[j] == '"' || line[j] == '\'') { j = skip_string(line, j, len); continue; }
            if (line[j] == '{') d++;
            else if (line[j] == '}') d--;
            j++;
        }
        if (d > 0) return 0;
    } else if ((c >= '0' && c <= '9') ||
               (c == '.' && j + 1 < len && line[j+1] >= '0' && line[j+1] <= '9')) {
        if (c == '0' && j + 1 < len && (line[j+1] == 'x' || line[j+1] == 'X')) {
            j += 2;
            while (j < len && (isxdigit((unsigned char)line[j]) || line[j] == '.')) j++;
        } else if (c == '0' && j + 1 < len && (line[j+1] == 'b' || line[j+1] == 'B')) {
            j += 2;
            while (j < len && (line[j] == '0' || line[j] == '1' || line[j] == '.')) j++;
        } else {
            while (j < len && line[j] >= '0' && line[j] <= '9') j++;
            if (j < len && line[j] == '.') {
                j++;
                while (j < len && line[j] >= '0' && line[j] <= '9') j++;
            }
        }
    } else if (is_ident_start_char(c)) {
        /* Statement/structure keywords can't be operands */
        if (match_keyword(line, j, len, "then") || match_keyword(line, j, len, "do") ||
            match_keyword(line, j, len, "end") || match_keyword(line, j, len, "else") ||
            match_keyword(line, j, len, "elseif") || match_keyword(line, j, len, "and") ||
            match_keyword(line, j, len, "or") || match_keyword(line, j, len, "return") ||
            match_keyword(line, j, len, "if") || match_keyword(line, j, len, "while") ||
            match_keyword(line, j, len, "for") || match_keyword(line, j, len, "until") ||
            match_keyword(line, j, len, "local") || match_keyword(line, j, len, "break") ||
            match_keyword(line, j, len, "repeat") || match_keyword(line, j, len, "function") ||
            match_keyword(line, j, len, "goto"))
            return 0;
        while (j < len && is_ident_char(line[j])) j++;
        /* Postfixes: .field [idx] (call) "stringcall" :method(call) */
        for (;;) {
            if (j < len && line[j] == '.' && j + 1 < len && is_ident_start_char(line[j+1])) {
                j++;
                while (j < len && is_ident_char(line[j])) j++;
                continue;
            }
            if (j < len && line[j] == '[') {
                int lvl = long_bracket_level(line, j, len);
                if (lvl >= 0) {
                    size_t e = skip_long_bracket(line, j + lvl + 2, len, lvl);
                    if (e == (size_t)-1) return 0;
                    j = e; continue;
                }
                int d = 1; size_t k = j + 1;
                while (k < len && d > 0) {
                    if (line[k] == '"' || line[k] == '\'') { k = skip_string(line, k, len); continue; }
                    if (line[k] == '[') d++;
                    else if (line[k] == ']') d--;
                    k++;
                }
                if (d > 0) return 0;
                j = k; continue;
            }
            if (j < len && line[j] == '(') {
                size_t cl = find_close_paren(line, j, len);
                if (cl >= len) return 0;
                j = cl + 1; continue;
            }
            if (j < len && (line[j] == '"' || line[j] == '\'')) {
                j = skip_string(line, j, len); continue;
            }
            if (j < len && line[j] == ':' && j + 1 < len && is_ident_start_char(line[j+1])) {
                j++;
                while (j < len && is_ident_char(line[j])) j++;
                continue;
            }
            break;
        }
    } else {
        return 0;
    }
    return j;
}

/* Match a binary operator at j (after whitespace). Returns the index after
   the operator, or 0 if none. */
static size_t scan_cond_binop(const char *line, size_t j, size_t len) {
    j = skip_ws(line, j, len);
    if (j >= len) return 0;
    if (match_keyword(line, j, len, "and")) return j + 3;
    if (match_keyword(line, j, len, "or")) return j + 2;
    char c = line[j];
    /* Comments are never binops */
    if (c == '-' && j + 1 < len && line[j+1] == '-') return 0;
    if (c == '/' && j + 1 < len && line[j+1] == '/') return 0;
    if (c == '=' && j + 1 < len && line[j+1] == '=') return j + 2;
    if ((c == '~' || c == '!') && j + 1 < len && line[j+1] == '=') return j + 2;
    if ((c == '<' || c == '>') && j + 1 < len && line[j+1] == '=') return j + 2;
    if (c == '>' && j + 2 < len && line[j+1] == '>' && line[j+2] == '>') return j + 3;
    if (c == '<' && j + 1 < len && line[j+1] == '<') return j + 2;
    if (c == '>' && j + 1 < len && line[j+1] == '>') return j + 2;
    if (c == '.' && j + 1 < len && line[j+1] == '.') {
        /* `..=` is a compound assign, not a concat operator */
        if (j + 2 < len && line[j+2] == '=') return 0;
        return j + 2;
    }
    if (c == '^' && j + 1 < len && line[j+1] == '^') return j + 2;
    if (c == '=' || c == '~' || c == '!') return 0; /* assignment / lone */
    if (c == '<' || c == '>' || c == '+' || c == '-' || c == '*' || c == '/' ||
        c == '%' || c == '^' || c == '&' || c == '|' || c == '\\') {
        /* `x=`-style compound ops are assignments, not binops */
        if (j + 1 < len && line[j+1] == '=') return 0;
        return j + 1;
    }
    return 0;
}

/* Extend a short-form condition past `after` (just past the close paren)
   through binop+operand chains. Returns the new condition end (== after if
   no extension applies). */
static size_t extend_condition(const char *line, size_t after, size_t len) {
    size_t j = after;
    for (;;) {
        size_t op = scan_cond_binop(line, j, len);
        if (!op) break;
        size_t operand = scan_cond_operand(line, op, len);
        if (!operand) break;
        j = operand;
    }
    return j;
}

/* Scan a short-form if/while body starting at body_start.
 *
 * The body extends toward end-of-line (PICO-8's rule), EXCEPT that an
 * `else`/`elseif` nobody can claim ends it — it belongs to an enclosing if.
 * Claim order: nested short-ifs first (innermost/stack order), then — when
 * allow_own_else — our own single else stays inside the wrap. Block keywords
 * (`then`/`do`/`function`/`repeat` vs `end`/`until`) are tracked so elses
 * inside nested long-form blocks are ignored. Returns the body end
 * (exclusive). */
static size_t scan_short_body(const char *line, size_t body_start, size_t len,
                              bool allow_own_else) {
    int depth = 0;          /* () [] {} */
    int block_depth = 0;    /* then/do/function/repeat .. end/until */
    int pending = 0;        /* nested short-ifs that can claim an else */
    bool own_else = false;
    bool suppress_then = false; /* an elseif's then must not re-open a block */
    size_t body_end = body_start;
    while (body_end < len) {
        char be = line[body_end];
        if (be == '(' || be == '[' || be == '{') { depth++; body_end++; continue; }
        if (be == ')' || be == ']' || be == '}') {
            if (depth == 0) break;
            depth--; body_end++; continue;
        }
        if (be == '"' || be == '\'') { body_end = skip_string(line, body_end, len); continue; }
        if (be == '-' && body_end + 1 < len && line[body_end+1] == '-') break;
        if (be == '/' && body_end + 1 < len && line[body_end+1] == '/') break;
        if (be == '\n') break;
        if (depth == 0 && is_ident_start_char(be) &&
            (body_end == body_start || !is_ident_start_char(line[body_end-1]))) {
            if (match_keyword(line, body_end, len, "then") ||
                match_keyword(line, body_end, len, "do")) {
                if (suppress_then) suppress_then = false;
                else block_depth++;
                body_end += (line[body_end] == 't') ? 4 : 2;
                continue;
            }
            if (match_keyword(line, body_end, len, "function")) {
                block_depth++; body_end += 8; continue;
            }
            if (match_keyword(line, body_end, len, "repeat")) {
                block_depth++; body_end += 6; continue;
            }
            if (match_keyword(line, body_end, len, "end")) {
                if (block_depth > 0) block_depth--;
                body_end += 3; continue;
            }
            if (match_keyword(line, body_end, len, "until")) {
                if (block_depth > 0) block_depth--;
                body_end += 5; continue;
            }
            if (match_keyword(line, body_end, len, "elseif")) {
                if (block_depth == 0) {
                    if (pending > 0) pending--;
                    else if (allow_own_else && !own_else) own_else = true;
                    else break;
                }
                suppress_then = true;
                body_end += 6; continue;
            }
            if (match_keyword(line, body_end, len, "else")) {
                if (block_depth == 0) {
                    if (pending > 0) pending--;
                    else if (allow_own_else && !own_else) own_else = true;
                    else break;
                }
                body_end += 4; continue;
            }
            /* Nested short-form if( — claims one future else */
            if (match_keyword(line, body_end, len, "if")) {
                size_t k2 = skip_ws(line, body_end + 2, len);
                if (k2 < len && line[k2] == '(') {
                    size_t c2 = find_close_paren(line, k2, len);
                    if (c2 < len) {
                        size_t e2 = extend_condition(line, c2 + 1, len);
                        size_t a2 = skip_ws(line, e2, len);
                        if (a2 < len &&
                            !match_keyword(line, a2, len, "then") &&
                            !match_keyword(line, a2, len, "do")) {
                            pending++;
                            body_end = a2;
                            continue;
                        }
                    }
                }
                body_end += 2; continue;
            }
        }
        body_end++;
    }
    return body_end;
}

/* Try to detect short-form: `if (cond) stmt` or `while (cond) stmt`.
   Returns true if it was a short-form and was emitted. */
static bool try_short_form(buf_t *out, const char *line, size_t len,
                           const char *keyword, const char *block_word, const char *block_end,
                           bool *in_long, int *long_level) {
    size_t i = skip_ws(line, 0, len);
    if (!match_keyword(line, i, len, keyword)) return false;

    size_t after_kw = i + strlen(keyword);
    size_t paren_start = skip_ws(line, after_kw, len);
    if (paren_start >= len || line[paren_start] != '(') return false;

    size_t paren_end = find_close_paren(line, paren_start, len);
    if (paren_end >= len) return false;

    /* Check what follows the close paren */
    size_t after_paren = skip_ws(line, paren_end + 1, len);

    /* If followed by 'then' (for if) or 'do' (for while), it's standard Lua.
       BUT: PICO-8 uses 'do' after 'if' as a block form meaning 'then'.
       Handle that: if keyword is "if" and followed by "do", rewrite "do" → "then"
       and do NOT append "end" (the source already has its own end). */
    if (match_keyword(line, after_paren, len, block_word))
        return false;

    /* PICO-8: "if (cond) do" → rewrite to "if cond then" (keep existing end) */
    if (strcmp(keyword, "if") == 0 && match_keyword(line, after_paren, len, "do")) {
        buf_append(out, line, i);
        buf_puts(out, "if ");
        buf_t cond_buf;
        if (!buf_init(&cond_buf, paren_end - paren_start + 16)) return false;
        transform_line_content(&cond_buf, line + paren_start + 1,
                               paren_end - paren_start - 1, in_long, long_level);
        buf_append(out, cond_buf.data, cond_buf.len);
        tlsf_free(s_tlsf, cond_buf.data);
        buf_puts(out, " then");
        /* Copy anything after 'do' on the same line */
        size_t after_do = after_paren + 2;
        if (after_do < len) {
            buf_append(out, line + after_do, len - after_do);
        }
        return true;
    }

    /* The condition may continue past the close paren through binary-op
       chains: `if (a==1) and b music"10"` (cond `(a==1) and b`). */
    size_t cond_end = paren_end + 1;          /* exclusive */
    bool cond_extended = false;
    {
        size_t ext = extend_condition(line, paren_end + 1, len);
        if (ext > paren_end + 1) {
            cond_end = ext;
            cond_extended = true;
            after_paren = skip_ws(line, ext, len);
            /* Re-check for the standard block word / do after the
               extended condition */
            if (match_keyword(line, after_paren, len, block_word))
                return false;            /* valid Lua as-is */
            if (strcmp(keyword, "if") == 0 &&
                match_keyword(line, after_paren, len, "do")) {
                /* `if (a)and b do` → `if (a)and b then` (block form) */
                buf_append(out, line, i);
                buf_puts(out, "if");
                buf_t cb;
                if (!buf_init(&cb, cond_end - after_kw + 16)) return false;
                transform_line_content(&cb, line + after_kw,
                                       cond_end - after_kw, in_long, long_level);
                buf_append(out, cb.data, cb.len);
                tlsf_free(s_tlsf, cb.data);
                buf_puts(out, " then");
                size_t after_do = after_paren + 2;
                if (after_do < len)
                    buf_append(out, line + after_do, len - after_do);
                return true;
            }
        }
    }

    if (!cond_extended) {
        /* Reject if followed by expression-continuation operators the
           extension scanner couldn't resolve into a full condition. */
        if (match_keyword(line, after_paren, len, "or") ||
            match_keyword(line, after_paren, len, "and"))
            return false;
        if (after_paren < len) {
            char nc = line[after_paren];
            if (nc == '<' || nc == '>' || nc == '=' || nc == '~' || nc == '!' ||
                nc == '+' || nc == '*' || nc == '/' || nc == '%' || nc == '^' ||
                nc == '\\' || nc == '&' || nc == '|' ||
                (nc == '.' && after_paren + 1 < len && line[after_paren + 1] == '.'))
                return false;
            /* Minus: reject only if it looks like a binary operator */
            if (nc == '-' && after_paren + 1 < len && line[after_paren + 1] != '-')
                return false;
        }
    }

    /* It's short-form. There must be something after the condition (the statement). */
    if (after_paren >= len) return false;

    /* Only a comment after the condition? Then the statement (and likely
       `then`) is on a FOLLOWING line — a multi-line if, not a short form
       (mouse_required: `if (cond) -- comment` ⏎ `or (...) then`). */
    if (after_paren + 1 < len &&
        ((line[after_paren] == '-' && line[after_paren+1] == '-') ||
         (line[after_paren] == '/' && line[after_paren+1] == '/')))
        return false;

    /* Emit leading whitespace + keyword */
    buf_append(out, line, i);
    buf_puts(out, keyword);

    /* Transform condition (handles != etc.). Plain `(c)` strips the parens;
       an extended condition keeps the original text verbatim. */
    buf_t cond_buf;
    if (!buf_init(&cond_buf, cond_end - after_kw + 16)) return false;
    if (cond_extended) {
        transform_line_content(&cond_buf, line + after_kw,
                               cond_end - after_kw, in_long, long_level);
        buf_append(out, cond_buf.data, cond_buf.len);
    } else {
        buf_putc(out, ' ');
        transform_line_content(&cond_buf, line + paren_start + 1,
                               paren_end - paren_start - 1, in_long, long_level);
        buf_append(out, cond_buf.data, cond_buf.len);
    }
    tlsf_free(s_tlsf, cond_buf.data);

    buf_putc(out, ' ');
    buf_puts(out, block_word);
    buf_putc(out, ' ');

    /* The body runs toward EOL but stops before a trailing comment and
       before an else that belongs to an enclosing if (scan_short_body). */
    size_t stmt_start = after_paren;
    size_t body_end = scan_short_body(line, stmt_start, len,
                                      strcmp(keyword, "if") == 0);

    /* Transform statement code (up to body end) */
    buf_t stmt_buf;
    if (!buf_init(&stmt_buf, len - stmt_start + 16)) return false;
    transform_line_content(&stmt_buf, line + stmt_start,
                           body_end - stmt_start, in_long, long_level);
    buf_append(out, stmt_buf.data, stmt_buf.len);
    tlsf_free(s_tlsf, stmt_buf.data);

    if (*in_long) {
        /* Body opened a multi-line long string (`if(a)x=[[…`): the closing
         * `end` must follow the string close, not sit inside the string. */
        s_pending_end++;
        return true;
    }

    buf_putc(out, ' ');
    buf_puts(out, block_end);

    /* Process the remainder (trailing comment, or an else belonging to an
       enclosing if) through the normal pipeline. */
    if (body_end < len) {
        buf_putc(out, ' ');
        transform_line_content(out, line + body_end, len - body_end,
                               in_long, long_level);
    }
    return true;
}

/* --- Compound assignment expansion --- */

/*
 * Scan backwards from pos to find the LHS of a compound assignment.
 * The LHS can be: identifier, table[expr], table.field, or chains thereof.
 * Returns the start index of the LHS, or pos if not found.
 */
static size_t find_lhs_start(const char *line, size_t pos) {
    if (pos == 0) return pos;
    size_t i = pos;

    /* Walk backwards over whitespace */
    while (i > 0 && (line[i-1] == ' ' || line[i-1] == '\t')) i--;
    if (i == 0) return pos;

    /* Walk backwards over the LHS expression */
    while (i > 0) {
        /* Check for ] — need to find matching [ */
        if (line[i-1] == ']') {
            int depth = 1;
            i--;
            while (i > 0 && depth > 0) {
                i--;
                if (line[i] == ']') depth++;
                else if (line[i] == '[') depth--;
            }
            /* Now at '[', continue to see what's before it */
            continue;
        }

        /* Identifier or dot.field */
        if (is_ident_char(line[i-1])) {
            size_t seg_end = i;
            while (i > 0 && is_ident_char(line[i-1])) i--;
            /* A segment can't start with a digit: those digits belong to a
             * preceding number literal jammed against the real LHS
             * (`...+.8d*=k` → LHS is `d`, not `.8d`). Trim them and stop. */
            if (line[i] >= '0' && line[i] <= '9') {
                while (i < seg_end && line[i] >= '0' && line[i] <= '9') i++;
                break;
            }
            /* Check for dot before identifier (t.field) */
            if (i > 0 && line[i-1] == '.') {
                i--;
                continue;
            }
            break;
        }

        break;
    }

    return i;
}

/* --- Scan for compound assignment operator outside strings/comments --- */

/*
 * Find the first compound assignment operator (+=, -=, *=, /=, %=, ..=)
 * that is NOT inside a string literal or comment. Returns the index of the
 * operator character (e.g., '+' in '+='), or len if not found.
 * Sets *op_str to the operator string and *op_total_len to the total
 * operator+equals length (2 for +=, 3 for ..=).
 */
static size_t find_compound_op(const char *line, size_t len,
                               const char **op_str, size_t *op_total_len) {
    size_t i = 0;
    while (i < len) {
        char c = line[i];

        /* Skip string literals */
        if (c == '"' || c == '\'') {
            i = skip_string(line, i, len);
            continue;
        }

        /* Skip long strings */
        if (c == '[') {
            int lvl = long_bracket_level(line, i, len);
            if (lvl >= 0) {
                i = skip_long_bracket(line, i + lvl + 2, len, lvl);
                continue;
            }
        }

        /* Stop at Lua comments */
        if (c == '-' && i + 1 < len && line[i+1] == '-')
            break;

        /* Stop at PICO-8 // comments */
        if (c == '/' && i + 1 < len && line[i+1] == '/')
            break;

        /* Check for 3-char compound ops: ..=  ^^=  >>>=  <<=  >>= */
        if (c == '.' && i + 2 < len && line[i+1] == '.' && line[i+2] == '=') {
            *op_str = "..";
            *op_total_len = 3;
            return i;
        }
        if (c == '^' && i + 2 < len && line[i+1] == '^' && line[i+2] == '=') {
            *op_str = "~";   /* PICO-8 ^^ XOR → Lua 5.4 ~ */
            *op_total_len = 3;
            return i;
        }
        /* 4-char: >>>= (logical right shift assignment) */
        if (c == '>' && i + 3 < len && line[i+1] == '>' && line[i+2] == '>' && line[i+3] == '=') {
            *op_str = ">>";  /* PICO-8 >>> → Lua 5.4 >> */
            *op_total_len = 4;
            return i;
        }
        /* 3-char: <<= >>= */
        if (c == '<' && i + 2 < len && line[i+1] == '<' && line[i+2] == '=') {
            *op_str = "<<";
            *op_total_len = 3;
            return i;
        }
        if (c == '>' && i + 2 < len && line[i+1] == '>' && line[i+2] == '=') {
            *op_str = ">>";
            *op_total_len = 3;
            return i;
        }

        /* Check single-char compound ops: += -= *= /= %= \= |= &= ^= */
        if (i + 1 < len && line[i+1] == '=') {
            if (c == '+' || c == '-' || c == '*' || c == '/' || c == '%' ||
                c == '\\' || c == '|' || c == '&' || c == '^') {
                if (c == '\\')
                    *op_str = "//";  /* PICO-8 \ → Lua 5.4 // */
                else
                    *op_str = (c == '+') ? "+" :
                              (c == '-') ? "-" :
                              (c == '*') ? "*" :
                              (c == '/') ? "/" :
                              (c == '%') ? "%" :
                              (c == '|') ? "|" :
                              (c == '&') ? "&" : "^";
                *op_total_len = 2;
                return i;
            }
        }

        i++;
    }
    return len;
}

/*
 * Find the end of the RHS expression for a compound assignment.
 * Stops at depth 0 on: bare Lua keywords that can't appear inside an
 * expression (end/then/else/elseif/do/if/return/for/while/repeat/until/
 * break/goto/local), or a spaced new assignment / new function-call
 * statement. Returns the index where the RHS ends (exclusive).
 */
static size_t find_rhs_end(const char *line, size_t start, size_t len) {
    size_t i = start;
    int depth = 0; /* paren/bracket/brace depth */
    while (i < len) {
        char c = line[i];

        /* Skip string literals */
        if (c == '"' || c == '\'') {
            i = skip_string(line, i, len);
            continue;
        }
        /* Skip long strings */
        if (c == '[') {
            int lvl = long_bracket_level(line, i, len);
            if (lvl >= 0) { i = skip_long_bracket(line, i + lvl + 2, len, lvl); continue; }
        }
        /* Stop at comments */
        if (c == '-' && i + 1 < len && line[i+1] == '-') break;
        if (c == '/' && i + 1 < len && line[i+1] == '/') break;

        /* A `;` statement separator always ends the RHS */
        if (c == ';' && depth == 0) break;

        /* Track depth (parens, brackets, braces) */
        if (c == '(' || c == '[' || c == '{') { depth++; i++; continue; }
        if (c == ')' || c == ']' || c == '}') { if (depth > 0) depth--; i++; continue; }

        if (depth == 0) {
            /* At an ident-token boundary, check whether the upcoming
               token starts a new statement that can't continue this
               expression.  A boundary is where the previous char is
               not a letter / underscore — so digit→letter counts
               (PICO-8 minification jams "1if", "10n.e+=1", etc.). */
            /* Never at i == start: an empty RHS is never the right parse
             * (`x..=t[n]"s"` is a string-call ON the RHS value, not a new
             * statement). */
            bool ident_boundary =
                i > start && is_ident_start_char(c) &&
                !is_ident_start_char(line[i-1]);
            if (ident_boundary) {
                /* Bare statement-only keywords end the RHS.
                   ('function' is excluded — anonymous-function
                   expressions are valid RHS.) */
                if (match_keyword(line, i, len, "end") ||
                    match_keyword(line, i, len, "then") ||
                    match_keyword(line, i, len, "else") ||
                    match_keyword(line, i, len, "elseif") ||
                    match_keyword(line, i, len, "do") ||
                    match_keyword(line, i, len, "if") ||
                    match_keyword(line, i, len, "return") ||
                    match_keyword(line, i, len, "for") ||
                    match_keyword(line, i, len, "while") ||
                    match_keyword(line, i, len, "repeat") ||
                    match_keyword(line, i, len, "until") ||
                    match_keyword(line, i, len, "break") ||
                    match_keyword(line, i, len, "goto") ||
                    match_keyword(line, i, len, "local")) {
                    break;
                }

                /* Look ahead for a new statement pattern:
                     - ident-chain (`,` ident-chain)* `=` ... (multi-assign)
                     - ident-chain `+=` etc                   (compound assign)
                     - ident-chain `(` / `:`                  (bare call)
                   Function-call detection requires a value before the
                   boundary so `x += a or b(c)` keeps `b(c)` as a
                   continuing operand. */
                size_t j = i;
                for (;;) {
                    if (!(j < len && is_ident_start_char(line[j]))) break;
                    while (j < len && is_ident_char(line[j])) j++;
                    while (j < len) {
                        if (line[j] == '.' && j + 1 < len && is_ident_char(line[j+1])
                            && !(line[j+1] >= '0' && line[j+1] <= '9')) {
                            j++;
                            while (j < len && is_ident_char(line[j])) j++;
                        } else if (line[j] == '[') {
                            int lvl = long_bracket_level(line, j, len);
                            if (lvl >= 0) break;
                            int d = 1; j++;
                            while (j < len && d > 0) {
                                if (line[j] == '"' || line[j] == '\'') { j = skip_string(line, j, len); continue; }
                                if (line[j] == '[') d++;
                                else if (line[j] == ']') d--;
                                if (d > 0) j++;
                            }
                            if (j < len) j++;
                        } else break;
                    }
                    /* Only a `,` extends the target list (multi-assign).
                       A jammed adjacent ident (`t[n]o+=1`) is NOT part of
                       this chain — `t[n]` is a continuing operand and `o`
                       gets its own boundary check on a later iteration. */
                    size_t k = j;
                    while (k < len && (line[k] == ' ' || line[k] == '\t')) k++;
                    if (k < len && line[k] == ',') {
                        k++;
                        while (k < len && (line[k] == ' ' || line[k] == '\t')) k++;
                        if (k < len && is_ident_start_char(line[k])) {
                            j = k;
                            continue;
                        }
                    }
                    break;
                }
                while (j < len && (line[j] == ' ' || line[j] == '\t')) j++;
                if (j < len && line[j] == '=' && (j + 1 >= len || line[j+1] != '=')) {
                    break;
                }
                if (j + 1 < len && line[j+1] == '=' &&
                    (line[j] == '+' || line[j] == '-' || line[j] == '*' ||
                     line[j] == '/' || line[j] == '%')) {
                    break;
                }
                if (j + 2 < len && line[j] == '.' && line[j+1] == '.' && line[j+2] == '=') {
                    break;
                }
                if (j < len && (line[j] == '(' || line[j] == ':' ||
                                line[j] == '"' || line[j] == '\'') &&
                    is_value_before(line, i)) {
                    /* Bare call statement: `f(...)`, `o:m(...)`, or a
                       paren-less string call `sfx"8"` (libryinth). */
                    break;
                }
            }
        }

        i++;
    }
    /* Trim trailing whitespace from RHS */
    while (i > start && (line[i-1] == ' ' || line[i-1] == '\t')) i--;
    return i;
}

/*
 * Find where a line comment starts (-- or //) outside of string literals.
 * Returns the index of the comment start, or len if no comment found.
 */
static size_t find_comment_start(const char *line, size_t len) {
    size_t i = 0;
    while (i < len) {
        char c = line[i];
        if (c == '"' || c == '\'') { i = skip_string(line, i, len); continue; }
        if (c == '[') {
            int lvl = long_bracket_level(line, i, len);
            if (lvl >= 0) { i = skip_long_bracket(line, i + lvl + 2, len, lvl); continue; }
        }
        if (c == '-' && i + 1 < len && line[i+1] == '-') return i;
        if (c == '/' && i + 1 < len && line[i+1] == '/') return i;
        i++;
    }
    return len;
}

/*
 * Check whether the character at line[pos] is preceded (ignoring whitespace)
 * by a "value" token — identifier, digit, close paren/bracket, or close quote.
 * Used to disambiguate PICO-8 % (peek2 vs modulo).
 */
static bool is_value_before(const char *line, size_t pos) {
    while (pos > 0 && (line[pos-1] == ' ' || line[pos-1] == '\t')) pos--;
    if (pos == 0) return false;
    char prev = line[pos - 1];
    if (prev == ')' || prev == ']' || prev == '"' || prev == '\'') return true;
    if (prev >= '0' && prev <= '9') return true;
    if (!is_ident_char(prev)) return false;
    /* Previous char is ident — check if it's a keyword (keywords aren't values) */
    size_t end = pos;
    while (pos > 0 && is_ident_char(line[pos-1])) pos--;
    size_t wlen = end - pos;
    const char *w = line + pos;
    if ((wlen == 6 && memcmp(w, "return", 6) == 0) ||
        (wlen == 3 && memcmp(w, "and", 3) == 0) ||
        (wlen == 2 && memcmp(w, "or", 2) == 0) ||
        (wlen == 3 && memcmp(w, "not", 3) == 0) ||
        (wlen == 4 && memcmp(w, "then", 4) == 0) ||
        (wlen == 2 && memcmp(w, "do", 2) == 0) ||
        (wlen == 4 && memcmp(w, "else", 4) == 0) ||
        (wlen == 6 && memcmp(w, "elseif", 6) == 0) ||
        (wlen == 5 && memcmp(w, "local", 5) == 0) ||
        (wlen == 2 && memcmp(w, "in", 2) == 0) ||
        (wlen == 5 && memcmp(w, "until", 5) == 0) ||
        (wlen == 6 && memcmp(w, "repeat", 6) == 0) ||
        (wlen == 8 && memcmp(w, "function", 8) == 0))
        return false;
    return true;
}

/*
 * Find where a PICO-8 peek operand ends (@expr, %expr, $expr).
 * Operand: parenthesized expression, identifier (with . chains), or number.
 */
static size_t peek_operand_end(const char *line, size_t start, size_t len) {
    size_t i = start;
    if (i >= len) return start;

    /* Parenthesized expression */
    if (line[i] == '(') {
        size_t close = find_close_paren(line, i, len);
        return (close < len) ? close + 1 : len;
    }

    /* Hex number: 0x... */
    if (line[i] == '0' && i + 1 < len && (line[i+1] == 'x' || line[i+1] == 'X')) {
        i += 2;
        while (i < len && ((line[i] >= '0' && line[i] <= '9') ||
                           (line[i] >= 'a' && line[i] <= 'f') ||
                           (line[i] >= 'A' && line[i] <= 'F') ||
                           line[i] == '.')) i++;
        return i;
    }

    /* Decimal number */
    if (line[i] >= '0' && line[i] <= '9') {
        while (i < len && ((line[i] >= '0' && line[i] <= '9') || line[i] == '.')) i++;
        return i;
    }

    /* Identifier (with . member access chains) */
    if (is_ident_char(line[i])) {
        while (i < len && is_ident_char(line[i])) i++;
        while (i < len && line[i] == '.' && i + 1 < len && is_ident_char(line[i+1])) {
            i++;
            while (i < len && is_ident_char(line[i])) i++;
        }
        return i;
    }

    return start;
}

/* Forward declaration — transform_chars calls itself recursively for peek operands */
static bool transform_chars(buf_t *out, const char *line, size_t len,
                            bool *in_long, int *long_level);

/*
 * Emit a PICO-8 peek call: peek(operand), peek2(operand), or peek4(operand).
 * Advances *pi past the operand.
 */
static void emit_peek_call(buf_t *out, const char *func,
                           const char *line, size_t *pi, size_t len,
                           bool *in_long, int *long_level) {
    size_t i = *pi;
    /* Separate from a preceding keyword/ident: `return@a` must become
     * `return peek(a)`, not `returnpeek(a)`. */
    if (out->len > 0 && is_ident_char(out->data[out->len-1]))
        buf_putc(out, ' ');
    buf_puts(out, func);
    buf_putc(out, '(');

    if (i < len && line[i] == '(') {
        /* Parenthesized: strip outer parens, transform content */
        size_t close = find_close_paren(line, i, len);
        if (close < len) {
            transform_chars(out, line + i + 1, close - i - 1, in_long, long_level);
            *pi = close + 1;
        } else {
            transform_chars(out, line + i, len - i, in_long, long_level);
            *pi = len;
        }
    } else {
        /* Identifier or number — find extent and transform */
        size_t end = peek_operand_end(line, i, len);
        transform_chars(out, line + i, end - i, in_long, long_level);
        *pi = end;
    }

    buf_putc(out, ')');
}

/* --- Character-by-character transform helper ---
 * Handles: string escapes, long strings, comments (-- and //),
 * != → ~=, >>> → >>, ^^ → ~, \ → //, @/%/$ peek operators,
 * P8SCII, binary literals.
 * Returns true if a long string/comment was opened (sets in_long/long_level).
 */
static bool transform_chars(buf_t *out, const char *line, size_t len,
                            bool *in_long, int *long_level) {
    size_t i = 0;
    while (i < len) {
        char c = line[i];

        /* String literals — copy with \^ escape conversion */
        if (c == '"' || c == '\'') {
            char q = c;
            buf_putc(out, c);
            i++;
            while (i < len) {
                if (line[i] == '\\' && i + 1 < len) {
                    if (line[i+1] == '^' && i + 2 < len) {
                        /* \^X → Lua numeric escape for P8SCII control code */
                        char hex = line[i+2];
                        int val = -1;
                        if (hex >= '0' && hex <= '9') val = hex - '0';
                        else if (hex >= 'a' && hex <= 'f') val = hex - 'a' + 10;
                        else if (hex >= 'A' && hex <= 'F') val = hex - 'A' + 10;
                        if (val >= 0) {
                            char esc[5];
                            snprintf(esc, sizeof(esc), "\\%d", val);
                            buf_puts(out, esc);
                            i += 3;
                            continue;
                        }
                        /* Other \^X → two-byte P8SCII command (byte 127 + char). */
                        buf_puts(out, "\\127");
                        buf_putc(out, hex);
                        i += 3;
                        continue;
                    }
                    /* Lua-standard escapes — pass through verbatim. */
                    char esc_char = line[i+1];
                    if (esc_char == 'a' || esc_char == 'b' || esc_char == 'f' ||
                        esc_char == 'n' || esc_char == 'r' || esc_char == 't' ||
                        esc_char == 'v' || esc_char == '\\' || esc_char == '"' ||
                        esc_char == '\'' || esc_char == 'x' || esc_char == 'z' ||
                        esc_char == 'u' || esc_char == '\n' ||
                        (esc_char >= '0' && esc_char <= '9')) {
                        buf_putc(out, line[i]);
                        buf_putc(out, line[i+1]);
                        i += 2;
                        continue;
                    }
                    /* PICO-8 P8SCII direct escapes: \#, \*, \-, \+, \|, \., \/
                     * etc. Wrap as byte 127 + literal char so Lua accepts it
                     * and the runtime P8SCII handler still sees the command. */
                    buf_puts(out, "\\127");
                    buf_putc(out, esc_char);
                    i += 2;
                    continue;
                }
                if (line[i] == q) {
                    buf_putc(out, line[i]);
                    i++;
                    break;
                }
                if (line[i] == '\n') break; /* unterminated */
                buf_putc(out, line[i]);
                i++;
            }
            continue;
        }

        /* Long strings [=*[ */
        if (c == '[') {
            int lvl = long_bracket_level(line, i, len);
            if (lvl >= 0) {
                size_t bracket_content = i + lvl + 2;
                size_t end = skip_long_bracket(line, bracket_content, len, lvl);
                if (end == (size_t)-1) {
                    *in_long = true;
                    *long_level = lvl;
                    buf_append(out, line + i, len - i);
                    return true;
                }
                buf_append(out, line + i, end - i);
                i = end;
                continue;
            }
        }

        /* Lua -- line comment or --[=*[ long comment: copy rest of line */
        if (c == '-' && i + 1 < len && line[i+1] == '-') {
            if (i + 2 < len) {
                int lvl = long_bracket_level(line, i + 2, len);
                if (lvl >= 0) {
                    size_t bracket_content = i + 2 + lvl + 2;
                    size_t end = skip_long_bracket(line, bracket_content, len, lvl);
                    if (end == (size_t)-1) {
                        *in_long = true;
                        *long_level = lvl;
                        buf_append(out, line + i, len - i);
                        return true;
                    }
                    buf_append(out, line + i, end - i);
                    i = end;
                    continue;
                }
            }
            buf_append(out, line + i, len - i);
            return true;
        }

        /* PICO-8 // line comment → -- */
        if (c == '/' && i + 1 < len && line[i+1] == '/') {
            buf_puts(out, "--");
            buf_append(out, line + i + 2, len - i - 2);
            return true;
        }

        /* != → ~= */
        if (c == '!' && i + 1 < len && line[i+1] == '=') {
            buf_puts(out, "~=");
            i += 2;
            continue;
        }

        /* P8SCII: multi-byte UTF-8 characters → _PG_XXXX identifiers */
        if ((unsigned char)c >= 0xC0) {
            uint32_t cp = 0;
            int nbytes = 0;
            if ((c & 0xE0) == 0xC0)      { cp = c & 0x1F; nbytes = 2; }
            else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; nbytes = 3; }
            else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; nbytes = 4; }
            else { buf_putc(out, c); i++; continue; }

            int valid = 1;
            for (int j = 1; j < nbytes; j++) {
                if (i + j >= len || ((unsigned char)line[i+j] & 0xC0) != 0x80) {
                    valid = 0; break;
                }
                cp = (cp << 6) | ((unsigned char)line[i+j] & 0x3F);
            }
            if (!valid) { buf_putc(out, c); i++; continue; }
            i += nbytes;

            /* Skip variation selector U+FE0F following this character */
            if (cp != 0xFE0F && i + 2 < len &&
                (unsigned char)line[i] == 0xEF &&
                (unsigned char)line[i+1] == 0xB8 &&
                (unsigned char)line[i+2] == 0x8F) {
                i += 3;
            }

            /* Drop standalone variation selector */
            if (cp == 0xFE0F) continue;

            char idbuf[16];
            snprintf(idbuf, sizeof(idbuf), "_PG_%X", (unsigned)cp);
            buf_puts(out, idbuf);
            continue;
        }

        /* Single-byte P8SCII glyph chars (ROM-encoded carts store glyphs as
         * one byte 0x80-0x99) → the SAME _PG_XXXX identifier the UTF-8 path
         * produces for .p8 text carts, so predefined button/fill-pattern
         * constants (_PG_2B05=⬅️ etc.) resolve for both encodings. Bytes
         * without a canonical glyph become _PG_Sxx (consistent per cart). */
        if ((unsigned char)c >= 0x80) {
            /* P8SCII 0x80..0x99: █ ▒ 🐱 ⬇️ ░ ✽ ● ♥ ☉ 웃 ⌂ ⬅️ 😐 ♪ 🅾️ ◆ … ➡️ ★ ⧗ ⬆️ ˇ ∧ ❎ ▤ ▥ */
            static const uint32_t p8_glyph_cp[26] = {
                0x2588, 0x2592, 0x1F431, 0x2B07, 0x2591, 0x273D, 0x25CF, 0x2665,
                0x2609, 0xC6C3, 0x2302, 0x2B05, 0x1F610, 0x266A, 0x1F17E, 0x25C6,
                0x2026, 0x27A1, 0x2605, 0x29D7, 0x2B06, 0x02C7, 0x2227, 0x274E,
                0x25A4, 0x25A5
            };
            unsigned char uc = (unsigned char)c;
            char idbuf[16];
            if (uc <= 0x99)
                snprintf(idbuf, sizeof(idbuf), "_PG_%X", (unsigned)p8_glyph_cp[uc - 0x80]);
            else
                snprintf(idbuf, sizeof(idbuf), "_PG_S%02X", (unsigned)uc);
            /* No separator: a glyph fuses with adjacent ident chars exactly
             * as in PICO-8 (`x‘` and `‘‹` are single identifiers there, and
             * number→glyph boundaries get a space from the number scanner). */
            buf_puts(out, idbuf);
            i++;
            continue;
        }

        /* 0b binary literals → numeric conversion */
        if (c == '0' && i + 2 < len &&
            (line[i+1] == 'b' || line[i+1] == 'B') &&
            (line[i+2] == '0' || line[i+2] == '1')) {
            /* Not part of an existing identifier */
            if (i > 0 && is_ident_char(line[i-1])) {
                buf_putc(out, c); i++; continue;
            }
            i += 2; /* skip '0b' */
            uint32_t int_val = 0;
            while (i < len && (line[i] == '0' || line[i] == '1')) {
                int_val = (int_val << 1) | (unsigned)(line[i] - '0');
                i++;
            }
            if (i < len && line[i] == '.' &&
                i + 1 < len && (line[i+1] == '0' || line[i+1] == '1')) {
                i++; /* skip '.' */
                double frac = 0.0;
                double weight = 0.5;
                while (i < len && (line[i] == '0' || line[i] == '1')) {
                    if (line[i] == '1') frac += weight;
                    weight *= 0.5;
                    i++;
                }
                char nbuf[32];
                snprintf(nbuf, sizeof(nbuf), "%.10g", (double)int_val + frac);
                buf_puts(out, nbuf);
            } else {
                char nbuf[16];
                snprintf(nbuf, sizeof(nbuf), "0x%x", (unsigned)int_val);
                buf_puts(out, nbuf);
            }
            continue;
        }

        /* Numeric literal: scan past it, then insert a space if the next char
         * is an identifier-start. PICO-8 allows `2or`, `8end`, `0g` etc. as
         * digit-then-identifier; Lua's lexer rejects them as malformed
         * numbers. Hex, decimal, and scientific notation are all handled
         * here (binary 0b is intercepted above). */
        if (((c >= '0' && c <= '9') ||
             (c == '.' && i + 1 < len && line[i+1] >= '0' && line[i+1] <= '9' &&
              (i == 0 || line[i-1] != '.'))) &&
            (i == 0 || !is_ident_char(line[i-1]))) {
            size_t num_start = i;
            if (c == '0' && i + 1 < len && (line[i+1] == 'x' || line[i+1] == 'X')) {
                i += 2;
                while (i < len && ((line[i] >= '0' && line[i] <= '9') ||
                                   (line[i] >= 'a' && line[i] <= 'f') ||
                                   (line[i] >= 'A' && line[i] <= 'F') ||
                                   line[i] == '.')) i++;
            } else {
                while (i < len && line[i] >= '0' && line[i] <= '9') i++;
                if (i < len && line[i] == '.') {
                    i++;
                    while (i < len && line[i] >= '0' && line[i] <= '9') i++;
                }
                if (i < len && (line[i] == 'e' || line[i] == 'E')) {
                    size_t saved = i;
                    i++;
                    if (i < len && (line[i] == '+' || line[i] == '-')) i++;
                    if (i < len && line[i] >= '0' && line[i] <= '9') {
                        while (i < len && line[i] >= '0' && line[i] <= '9') i++;
                    } else {
                        i = saved;
                    }
                }
            }
            buf_append(out, line + num_start, i - num_start);
            if (i < len && is_ident_char(line[i]) && (line[i] < '0' || line[i] > '9')) {
                buf_putc(out, ' ');
            }
            continue;
        }

        /* PICO-8 >>> logical right shift → >> (Lua 5.4) */
        if (c == '>' && i + 2 < len && line[i+1] == '>' && line[i+2] == '>') {
            buf_puts(out, ">>");
            i += 3;
            continue;
        }

        /* PICO-8 ^^ XOR → ~ (Lua 5.4 bitwise XOR) */
        if (c == '^' && i + 1 < len && line[i+1] == '^') {
            buf_putc(out, '~');
            i += 2;
            continue;
        }

        /* PICO-8 \ integer division → // (Lua 5.4) */
        if (c == '\\') {
            buf_puts(out, "//");
            i++;
            continue;
        }

        /* Mid-line short-form `if(cond) stmt` → `if cond then stmt end` and
         * `while(cond) stmt` → `while cond do stmt end`.
         * The line-level try_short_form only matches when the keyword is the
         * FIRST token; this catches usages like `cls()if(x)y()`,
         * `for ... do if(h==x)return v`, and `local n=0while(c)n+=1` common
         * in minified PICO-8 carts. The keyword must be at a boundary
         * (prev byte non-ident or BOL). */
        /* Boundary: prev byte is not an ident-start char — digit→letter
         * counts so jams like `0while(c)...` and `1if(c)...` match. */
        bool ml_kw_boundary = (i == 0 || !is_ident_start_char(line[i-1]));
        bool ml_if = (c == 'i' && ml_kw_boundary &&
                      match_keyword(line, i, len, "if"));
        bool ml_while = (c == 'w' && ml_kw_boundary &&
                         match_keyword(line, i, len, "while"));
        if (ml_if || ml_while) {
            size_t kw_end = i + (ml_if ? 2 : 5);
            size_t p_open = skip_ws(line, kw_end, len);
            if (p_open < len && line[p_open] == '(') {
                size_t p_close = find_close_paren(line, p_open, len);
                if (p_close < len) {
                    size_t cond_end = p_close + 1;   /* exclusive */
                    size_t after = skip_ws(line, cond_end, len);
                    bool cond_extended = false;
                    bool is_short = (after < len);
                    /* Standard Lua forms pass through untouched */
                    if (is_short && (match_keyword(line, after, len, "then") ||
                                     (ml_while && match_keyword(line, after, len, "do"))))
                        is_short = false;
                    /* `if (c) do` block form → rewrite do→then; the rest of
                     * the line goes through transform_line_content so any
                     * compound assigns there expand (the block's own `end`
                     * follows later, possibly on another line). */
                    if (is_short && ml_if && match_keyword(line, after, len, "do")) {
                        buf_puts(out, "if ");
                        transform_chars(out, line + p_open + 1, p_close - p_open - 1,
                                        in_long, long_level);
                        buf_puts(out, " then");
                        size_t rest = after + 2;
                        if (rest < len) {
                            buf_putc(out, ' ');
                            transform_line_content(out, line + rest, len - rest,
                                                   in_long, long_level);
                        }
                        return false;
                    }
                    /* The condition may continue past the close paren:
                     * `if(a or b)and c>0 stmt` (lootslime, bobobepubi). */
                    if (is_short) {
                        size_t ext = extend_condition(line, cond_end, len);
                        if (ext > cond_end) {
                            cond_extended = true;
                            cond_end = ext;
                            after = skip_ws(line, ext, len);
                            if (after >= len) {
                                is_short = false;   /* multi-line — post-pass */
                            } else if (match_keyword(line, after, len, "then") ||
                                       (ml_while && match_keyword(line, after, len, "do"))) {
                                is_short = false;   /* valid Lua as-is */
                            } else if (ml_if && match_keyword(line, after, len, "do")) {
                                buf_puts(out, "if");
                                transform_chars(out, line + kw_end, cond_end - kw_end,
                                                in_long, long_level);
                                buf_puts(out, " then");
                                size_t rest = after + 2;
                                if (rest < len) {
                                    buf_putc(out, ' ');
                                    transform_line_content(out, line + rest, len - rest,
                                                           in_long, long_level);
                                }
                                return false;
                            }
                        }
                    }
                    if (is_short && !cond_extended) {
                        /* Reject continuations the extension scanner couldn't
                         * resolve — the parens are a sub-expression. */
                        if (match_keyword(line, after, len, "and") ||
                            match_keyword(line, after, len, "or")) is_short = false;
                        if (is_short) {
                            char nc = line[after];
                            if (nc == '<' || nc == '>' || nc == '=' || nc == '~' ||
                                nc == '!' || nc == '+' || nc == '*' || nc == '/' ||
                                nc == '%' || nc == '^' || nc == ')' || nc == ',' ||
                                nc == '\\' || nc == '&' || nc == '|' ||
                                (nc == '.' && after + 1 < len && line[after + 1] == '.')) is_short = false;
                            if (nc == '-' && after + 1 < len && line[after + 1] != '-') is_short = false;
                        }
                    }
                    if (is_short) {
                        size_t body_start = after;
                        size_t body_end = scan_short_body(line, body_start, len, ml_if);
                        if (body_end > body_start) {
                            if (cond_extended) {
                                buf_puts(out, ml_if ? "if" : "while");
                                transform_chars(out, line + kw_end, cond_end - kw_end,
                                                in_long, long_level);
                            } else {
                                buf_puts(out, ml_if ? "if " : "while ");
                                transform_chars(out, line + p_open + 1, p_close - p_open - 1,
                                                in_long, long_level);
                            }
                            buf_puts(out, ml_if ? " then " : " do ");
                            /* Run the body through transform_line_content so
                             * compound-assigns and other line-level transforms
                             * inside the body get expanded. */
                            transform_line_content(out, line + body_start, body_end - body_start,
                                                   in_long, long_level);
                            if (*in_long) {
                                /* Body opened a multi-line long string — the
                                 * `end` follows the string close instead. */
                                s_pending_end++;
                                return true;
                            }
                            buf_puts(out, " end");
                            i = body_end;
                            continue;
                        }
                    }
                }
            }
        }

        /* PICO-8 `?args` as inline statement → `print(args)`.
         * The line-start `?` handler in transform_line_content catches the
         * common case; this catches mid-line uses like `cls()?"x"` or
         * `local w = ?text,0,0`. We scan forward to the end of the current
         * statement (newline, `;`, or a block-closing keyword at depth 0)
         * and wrap the run in print(...). */
        if (c == '?') {
            size_t aj = i + 1;
            if (aj < len && line[aj] == ' ') aj++;
            int depth = 0;
            size_t end = aj;
            while (end < len) {
                char e = line[end];
                if (e == '(' || e == '[' || e == '{') { depth++; end++; continue; }
                if (e == ')' || e == ']' || e == '}') {
                    if (depth == 0) break;
                    depth--; end++; continue;
                }
                if (e == '"' || e == '\'') { end = skip_string(line, end, len); continue; }
                if (e == '-' && end + 1 < len && line[end+1] == '-') { break; }
                if (e == '/' && end + 1 < len && line[end+1] == '/') { break; }
                if (e == ';' || e == '\n') break;
                if (depth == 0 && (match_keyword(line, end, len, "end") ||
                                    match_keyword(line, end, len, "else") ||
                                    match_keyword(line, end, len, "elseif") ||
                                    match_keyword(line, end, len, "until") ||
                                    match_keyword(line, end, len, "then") ||
                                    match_keyword(line, end, len, "do"))) break;
                end++;
            }
            /* Separate from a preceding token (`played[e]=4?e,0,0` must not
             * fuse into `4print(...)` — a malformed number to Lua's lexer). */
            if (out->len > 0 && is_ident_char(out->data[out->len-1]))
                buf_putc(out, ' ');
            buf_puts(out, "print(");
            transform_chars(out, line + aj, end - aj, in_long, long_level);
            buf_putc(out, ')');
            i = end;
            continue;
        }

        /* PICO-8 @expr → peek(expr) */
        if (c == '@') {
            i++;
            emit_peek_call(out, "peek", line, &i, len, in_long, long_level);
            continue;
        }

        /* PICO-8 $expr → peek4(expr) */
        if (c == '$') {
            i++;
            emit_peek_call(out, "peek4", line, &i, len, in_long, long_level);
            continue;
        }

        /* PICO-8 %expr → peek2(expr) when unary; modulo when binary */
        if (c == '%' && !is_value_before(line, i)) {
            i++;
            emit_peek_call(out, "peek2", line, &i, len, in_long, long_level);
            continue;
        }

        /* Default: copy character */
        buf_putc(out, c);
        i++;
    }

    return false;
}

/* --- Main line content transform --- */

static bool transform_line_content(buf_t *out, const char *line, size_t len,
                                   bool *in_long, int *long_level) {
    /* First: check for ?expr at start of line → print(expr) */
    {
        size_t i = skip_ws(line, 0, len);
        if (i < len && line[i] == '?') {
            buf_append(out, line, i); /* preserve leading whitespace */
            buf_puts(out, "print(");
            size_t expr_start = i + 1;
            /* skip optional whitespace after ? */
            if (expr_start < len && line[expr_start] == ' ') expr_start++;
            /* Find trailing comment and exclude it from the print() arg */
            size_t comment_pos = find_comment_start(line + expr_start, len - expr_start);
            size_t expr_len = comment_pos;
            /* Trim trailing whitespace from expression */
            while (expr_len > 0 && (line[expr_start + expr_len - 1] == ' ' ||
                                     line[expr_start + expr_len - 1] == '\t'))
                expr_len--;
            /* Run the expression through char-level transforms so string
             * escapes (\^X), != , peek ops etc. inside the print() arg get
             * the same treatment as on a normal line. */
            transform_chars(out, line + expr_start, expr_len, in_long, long_level);
            buf_puts(out, ")");
            /* Append the comment (transformed) if present */
            if (comment_pos < len - expr_start) {
                buf_putc(out, ' ');
                size_t cpos = expr_start + comment_pos;
                if (line[cpos] == '/' && cpos + 1 < len && line[cpos+1] == '/') {
                    buf_puts(out, "--");
                    buf_append(out, line + cpos + 2, len - cpos - 2);
                } else {
                    buf_append(out, line + cpos, len - cpos);
                }
            }
            return true;
        }
    }

    /* Check for short-form if/while */
    if (try_short_form(out, line, len, "if", "then", "end", in_long, long_level))
        return true;
    if (try_short_form(out, line, len, "while", "do", "end", in_long, long_level))
        return true;

    /* Check for compound assignment (line-level, before char-by-char) */
    {
        const char *op_str;
        size_t op_total_len;
        size_t op_pos = find_compound_op(line, len, &op_str, &op_total_len);
        if (op_pos < len) {
            size_t lhs_start = find_lhs_start(line, op_pos);
            /* If the compound assignment is the body of a mid-line short-form
             * `if(cond)` or `while(cond)`, defer to transform_chars so the
             * mid-line handler wraps it as `if cond then BODY end` /
             * `while cond do BODY end`. Heuristic: scan the prefix for an
             * `if(`/`while(` that closes before the LHS, with no `then`/`do`
             * between the `)` and the LHS (which would mean a complete form). */
            bool inside_short_form_if = false;
            {
                size_t s = 0;
                while (s < lhs_start) {
                    size_t kw_len = 0;
                    if (line[s] == '"' || line[s] == '\'') { s = skip_string(line, s, len); continue; }
                    if (line[s] == '-' && s + 1 < len && line[s+1] == '-') break;
                    if (s == 0 || !is_ident_start_char(line[s-1])) {
                        if (line[s] == 'i' && match_keyword(line, s, len, "if")) kw_len = 2;
                        else if (line[s] == 'w' && match_keyword(line, s, len, "while")) kw_len = 5;
                    }
                    if (kw_len > 0) {
                        size_t k = s + kw_len;
                        while (k < len && (line[k] == ' ' || line[k] == '\t')) k++;
                        if (k < len && line[k] == '(') {
                            size_t cl = find_close_paren(line, k, len);
                            if (cl < lhs_start) {
                                size_t a = cl + 1;
                                while (a < lhs_start && (line[a] == ' ' || line[a] == '\t')) a++;
                                if (a >= lhs_start ||
                                    (!match_keyword(line, a, len, "then") &&
                                     !match_keyword(line, a, len, "do"))) {
                                    inside_short_form_if = true;
                                    break;
                                }
                            }
                        }
                    }
                    s++;
                }
            }
            if (inside_short_form_if) {
                /* Skip line-level compound-assign; transform_chars handles it. */
                if (transform_chars(out, line, len, in_long, long_level))
                    return true;
                return true;
            }
            if (lhs_start < op_pos) {
                /* LHS: line[lhs_start..op_pos), trimmed of trailing whitespace */
                size_t lhs_end = op_pos;
                while (lhs_end > lhs_start && (line[lhs_end-1] == ' ' || line[lhs_end-1] == '\t'))
                    lhs_end--;

                /* RHS: from after operator to boundary (keyword, new assignment, comment) */
                size_t rhs_start = op_pos + op_total_len;
                while (rhs_start < len && (line[rhs_start] == ' ' || line[rhs_start] == '\t'))
                    rhs_start++;
                size_t rhs_end = find_rhs_end(line, rhs_start, len);

                /* Emit: [prefix] LHS = LHS op (RHS)
                 * The LHS goes through transform_chars too: a table index can
                 * carry PICO-8 operators needing conversion (`bt[(i-1)\16+1]`). */
                transform_chars(out, line, lhs_start, in_long, long_level); /* prefix before LHS */
                /* If the prefix ends in an ident char (e.g. a number literal
                 * the LHS was jammed against: `...+.8d*=k`), separate them so
                 * the Lua lexer doesn't read `.8d` as one malformed number. */
                if (out->len > 0 && is_ident_char(out->data[out->len-1]))
                    buf_putc(out, ' ');
                transform_chars(out, line + lhs_start, lhs_end - lhs_start,
                                in_long, long_level);                     /* LHS */
                buf_puts(out, " = ");
                transform_chars(out, line + lhs_start, lhs_end - lhs_start,
                                in_long, long_level);                     /* LHS */
                buf_putc(out, ' ');
                buf_puts(out, op_str);
                buf_puts(out, " (");
                transform_chars(out, line + rhs_start, rhs_end - rhs_start, in_long, long_level); /* RHS */
                buf_puts(out, ")");

                /* Process remainder of line (may contain more statements, keywords) */
                if (rhs_end < len) {
                    /* Skip leading whitespace — we already broke at it */
                    size_t rem = rhs_end;
                    while (rem < len && (line[rem] == ' ' || line[rem] == '\t')) rem++;
                    if (rem < len) {
                        buf_putc(out, ' ');
                        return transform_line_content(out, line + rem, len - rem,
                                                      in_long, long_level);
                    }
                }
                return true;
            }
        }
    }

    /* Character-by-character transform for the rest */
    if (transform_chars(out, line, len, in_long, long_level))
        return true; /* long string/comment opened */

    return true;
}
