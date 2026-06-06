/*
 * test_p8_preprocess.c — Host-side test for PICO-8 preprocessor
 * Build: gcc -o test_p8_preprocess test_p8_preprocess.c p8_preprocess.c tlsf/tlsf.c -I.
 * Run:   ./test_p8_preprocess
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "p8_preprocess.h"

/* Provide a fake TLSF backed by standard malloc for host testing */
#include "tlsf/tlsf.h"

static char heap_mem[4 * 1024 * 1024]; /* 4MB test heap */

static int tests_run = 0;
static int tests_passed = 0;

static void test(const char *name, const char *input, const char *expected) {
    tests_run++;
    size_t out_len;
    char *result = p8_preprocess(input, strlen(input), &out_len);
    if (!result) {
        printf("FAIL [%s]: p8_preprocess returned NULL\n", name);
        return;
    }

    /* Trim trailing newline from result for comparison (preprocessor adds \n per line) */
    /* The expected string should match the output including added newlines */
    if (strcmp(result, expected) == 0) {
        tests_passed++;
        printf("PASS [%s]\n", name);
    } else {
        printf("FAIL [%s]\n", name);
        printf("  input:    |%s|\n", input);
        printf("  expected: |%s|\n", expected);
        printf("  got:      |%s|\n", result);
    }

    /* Can't easily free TLSF memory in this test since we don't expose tlsf handle,
       but it doesn't matter for a test. The pool is large enough. */
}

int main(void) {
    /* Init TLSF with our test heap */
    tlsf_t tlsf = tlsf_create_with_pool(heap_mem, sizeof(heap_mem));
    if (!tlsf) {
        fprintf(stderr, "Failed to create TLSF pool\n");
        return 1;
    }
    p8_preprocess_init(tlsf);

    printf("=== PICO-8 Preprocessor Tests ===\n\n");

    /* 1. != -> ~= */
    test("not-equal",
         "if x != 0 then y=1 end",
         "if x ~= 0 then y=1 end\n");

    /* 2. // comments -> -- */
    test("line-comment",
         "x = 1 // this is a comment",
         "x = 1 -- this is a comment\n");

    /* 3. Compound assignment += */
    test("plus-equals",
         "x += 1",
         "x = x + (1)\n");

    test("minus-equals",
         "score -= 10",
         "score = score - (10)\n");

    test("multiply-equals",
         "x *= 2",
         "x = x * (2)\n");

    test("divide-equals",
         "x /= 4",
         "x = x / (4)\n");

    test("modulo-equals",
         "x %= 3",
         "x = x % (3)\n");

    test("concat-equals",
         "s ..= \"hello\"",
         "s = s .. (\"hello\")\n");

    /* Compound with table LHS */
    test("table-plus-equals",
         "t[i] += 1",
         "t[i] = t[i] + (1)\n");

    test("dotfield-plus-equals",
         "obj.x += 5",
         "obj.x = obj.x + (5)\n");

    /* 4. ?expr -> print(expr) */
    test("print-shorthand",
         "?\"hello world\"",
         "print(\"hello world\")\n");

    test("print-shorthand-expr",
         "?x+1",
         "print(x+1)\n");

    test("print-shorthand-with-comment",
         "?\"hello\"..x  // expect 14",
         "print(\"hello\"..x) -- expect 14\n");

    test("print-shorthand-with-lua-comment",
         "?x+1  -- a comment",
         "print(x+1) -- a comment\n");

    /* 5. Short-form if */
    test("short-if",
         "if (x>0) print(x)",
         "if x>0 then print(x) end\n");

    /* Standard if should pass through */
    test("normal-if",
         "if x>0 then print(x) end",
         "if x>0 then print(x) end\n");

    /* Short-form if with != in condition */
    test("short-if-neq",
         "if (x != 0) print(x)",
         "if x ~= 0 then print(x) end\n");

    /* 6. Short-form while */
    test("short-while",
         "while (btn(0)) x+=1",
         "while btn(0) do x = x + (1) end\n");

    /* 7. Backslash line continuation */
    test("line-continuation",
         "x = 1 +\\\n2 + 3",
         "x = 1 + 2 + 3\n");

    /* String preservation */
    test("string-preserve-neq",
         "x = \"a != b\"",
         "x = \"a != b\"\n");

    test("string-preserve-comment",
         "x = \"a // b\"",
         "x = \"a // b\"\n");

    /* Long string preservation */
    test("long-string",
         "x = [[hello != world]]",
         "x = [[hello != world]]\n");

    /* Multi-line long string */
    test("multiline-long-string",
         "x = [[hello\n!= world]]",
         "x = [[hello\n!= world]]\n");

    /* -- comment should pass through */
    test("lua-comment-passthrough",
         "-- this is a lua comment",
         "-- this is a lua comment\n");

    /* Mixed != and // on same line */
    test("mixed-neq-comment",
         "if x != 0 then y=1 end // check",
         "if x ~= 0 then y=1 end -- check\n");

    /* Leading whitespace preserved */
    test("indent-preserved",
         "  x += 1",
         "  x = x + (1)\n");

    /* Passthrough for normal Lua */
    test("passthrough",
         "for i=1,10 do print(i) end",
         "for i=1,10 do print(i) end\n");

    /* --- P8SCII glyph conversion --- */

    /* ❎ (U+274E) = UTF-8 E2 9D 8E → _PG_274E */
    test("p8scii-btn-x",
         "btn(\xe2\x9d\x8e)",
         "btn(_PG_274E)\n");

    /* ⬅️ (U+2B05 + U+FE0F) = UTF-8 E2 AC 85 EF B8 8F → _PG_2B05 */
    test("p8scii-arrow-left",
         "btn(\xe2\xac\x85\xef\xb8\x8f)",
         "btn(_PG_2B05)\n");

    /* 🅾️ (U+1F17E + U+FE0F) = UTF-8 F0 9F 85 BE EF B8 8F → _PG_1F17E */
    test("p8scii-btn-o",
         "btn(\xf0\x9f\x85\xbe\xef\xb8\x8f)",
         "btn(_PG_1F17E)\n");

    /* ░ (U+2591) = UTF-8 E2 96 91 → _PG_2591 */
    test("p8scii-fillp",
         "fillp(\xe2\x96\x91)",
         "fillp(_PG_2591)\n");

    /* P8SCII in string should be preserved (not converted) */
    test("p8scii-in-string",
         "print(\"press \xe2\x9d\x8e to jump\")",
         "print(\"press \xe2\x9d\x8e to jump\")\n");

    /* --- 0b binary literal conversion --- */

    test("binary-literal",
         "x = 0b1010",
         "x = 0xa\n");

    test("binary-literal-long",
         "x = 0b0101101001011010",
         "x = 0x5a5a\n");

    test("binary-literal-frac",
         "x = 0b1010.1",
         "x = 10.5\n");

    /* 0b inside string — should NOT convert */
    test("binary-in-string",
         "x = \"0b1010\"",
         "x = \"0b1010\"\n");

    /* --- Compound assignment RHS boundary tests --- */

    /* RHS should stop at bare 'end' keyword */
    test("compound-rhs-end",
         "then pl.x += pl.dx end",
         "then pl.x = pl.x + (pl.dx) end\n");

    /* RHS should stop at new assignment on same line */
    test("compound-rhs-new-assign",
         "dx-= ac d=-1",
         "dx = dx - (ac) d=-1\n");

    /* RHS should stop at 'then' keyword */
    test("compound-rhs-then",
         "x += 1 then",
         "x = x + (1) then\n");

    /* wander.p8 line 34: short-form if with compound + new assignment */
    test("wander-line34",
         "if (btn(\xe2\xac\x85\xef\xb8\x8f)) dx-= ac d=-1",
         "if btn(_PG_2B05) then dx = dx - (ac) d=-1 end\n");

    /* wander.p8 line 35 */
    test("wander-line35",
         "if (btn(\xe2\x9e\xa1\xef\xb8\x8f)) dx+= ac d= 1",
         "if btn(_PG_27A1) then dx = dx + (ac) d= 1 end\n");

    /* --- Short-form if with 'or'/'and' continuation --- */

    /* if (cond) or ... should NOT be treated as short-form */
    test("if-or-continuation",
         "if (x>1) or",
         "if (x>1) or\n");

    test("if-and-continuation",
         "if (x>1) and",
         "if (x>1) and\n");

    /* Short-form if with compound assignment in body + end */
    test("short-if-compound-end",
         "if (c) x+=1 end",
         "if c then x = x + (1) end end\n");

    /* Short-form if with trailing comment — end must go BEFORE comment */
    test("short-if-trailing-comment",
         "if (j==2) hx -=.5 --hy-=.7",
         "if j==2 then hx = hx - (.5) end --hy-=.7\n");

    test("short-if-trailing-p8-comment",
         "if (j==3) hx +=.5 //hy-=.7",
         "if j==3 then hx = hx + (.5) end --hy-=.7\n");

    /* --- P8SCII \^ escape in strings --- */

    /* \^c color escape → Lua numeric escape */
    test("p8scii-caret-color",
         "x = \"\\^1hello\"",
         "x = \"\\1hello\"\n");

    test("p8scii-caret-hex",
         "x = \"\\^ahello\"",
         "x = \"\\10hello\"\n");

    test("p8scii-caret-zero",
         "x = \"\\^0test\"",
         "x = \"\\0test\"\n");

    /* \^g-\^z → two-byte P8SCII command (byte 127 prefix + command char) */
    test("p8scii-caret-command-z",
         "x = \"\\^zhello\"",
         "x = \"\\127zhello\"\n");

    test("p8scii-caret-command-h",
         "x = \"\\^hhello\"",
         "x = \"\\127hhello\"\n");

    /* \^- and \^+ cursor commands */
    test("p8scii-caret-dash",
         "x = \"\\^-hello\"",
         "x = \"\\127-hello\"\n");

    test("p8scii-caret-plus",
         "x = \"\\^+hello\"",
         "x = \"\\127+hello\"\n");

    /* \^ with unknown char — should NOT be converted */
    test("p8scii-caret-unknown",
         "x = \"\\^(hello\"",
         "x = \"\\^(hello\"\n");

    /* --- != in prefix of compound assignment (celeste2.p8 bug) --- */

    /* The core bug: != in prefix before += was not converted to ~= */
    test("neq-in-compound-prefix",
         "if level_index != 8 then frames += 1 end",
         "if level_index ~= 8 then frames = frames + (1) end\n");

    /* Binary literal in RHS of compound assignment */
    test("binary-in-compound-rhs",
         "a += 0b1010",
         "a = a + (0xa)\n");

    /* P8-style comment in remainder after compound assignment */
    test("p8comment-after-compound",
         "x += 1 // comment",
         "x = x + (1) -- comment\n");

    /* No prefix, just plain compound — still works */
    test("compound-no-prefix",
         "y -= 1",
         "y = y - (1)\n");

    /* RHS should stop at spaced assignment: "seconds += 1 frames = 0" */
    test("compound-rhs-spaced-assign",
         "if frames == 30 then seconds += 1 frames = 0 end",
         "if frames == 30 then seconds = seconds + (1) frames = 0 end\n");

    /* --- RHS should stop at statement-starter keywords --- */

    test("compound-rhs-if",
         "self.t -= 1 if(self.t==0) y()",
         "self.t = self.t - (1) if self.t==0 then y() end\n");

    test("compound-rhs-return",
         "self.cooldown -= 1 return",
         "self.cooldown = self.cooldown - (1) return\n");

    test("compound-rhs-for",
         "x += 1 for i=1,4 do f() end",
         "x = x + (1) for i=1,4 do f() end\n");

    test("compound-rhs-while",
         "x += 1 while c do f() end",
         "x = x + (1) while c do f() end\n");

    test("compound-rhs-local",
         "x += 1 local y = 2",
         "x = x + (1) local y = 2\n");

    test("compound-rhs-break",
         "x += 1 break",
         "x = x + (1) break\n");

    /* --- Dotted/indexed identifier in spaced-assign lookahead --- */

    test("compound-rhs-dotted-assign",
         "n.m /= 10 n.e += 1",
         "n.m = n.m / (10) n.e = n.e + (1)\n");

    test("compound-rhs-dotted-plain-assign",
         "x += 1 self.t = 5",
         "x = x + (1) self.t = 5\n");

    /* --- Bare function-call statement after RHS --- */

    test("compound-rhs-funcall",
         "x += dir f(y)",
         "x = x + (dir) f(y)\n");

    test("compound-rhs-method-call",
         "x += 1 obj:method()",
         "x = x + (1) obj:method()\n");

    /* `or f(x)` must still be a single operand chain, not split */
    test("compound-rhs-or-funcall",
         "x += a or b(c)",
         "x = x + (a or b(c))\n");

    /* Minified keyword-against-digit: "self.t-=1if(...)" must stop RHS at 'if' */
    test("compound-rhs-digit-keyword-if",
         "self.t-=1if x then y() end",
         "self.t = self.t - (1) if x then y() end\n");

    test("compound-rhs-digit-keyword-do",
         "x-=1 while c do f() end",
         "x = x - (1) while c do f() end\n");

    /* Minified digit-against-ident-assignment: "n.m/=10n.e+=1" must split */
    test("compound-rhs-digit-ident-assign",
         "while c do n.m/=10n.e+=1 end",
         "while c do n.m = n.m / (10) n.e = n.e + (1) end\n");

    /* Multi-target assignment after RHS: "i+=1 v,l[i]=l[i],v" must split */
    test("compound-rhs-multi-target",
         "while c do i+=1 v,l[i]=l[i],v end",
         "while c do i = i + (1) v,l[i]=l[i],v end\n");

    /* Multi-target assignment jammed against digit */
    test("compound-rhs-multi-target-jammed",
         "while c do i+=1v,l[i]=l[i],v end",
         "while c do i = i + (1) v,l[i]=l[i],v end\n");

    /* LHS jammed against a preceding number literal (tinyrally):
       `...*.17+.8d*=k` — the LHS is `d`, not `.8d`, and a space must
       separate the `.8` from the `d` in the output. */
    test("compound-lhs-number-jam",
         "k=a\\5*.17+.8d*=k u*=k",
         "k=a//5*.17+.8 d = d * (k) u = u * (k)\n");

    /* Dot-led number jammed against an identifier (plain assignment path):
       `.5d` must split into `.5 d`. */
    test("dot-led-number-ident-jam",
         "while c do x=.5d=2 end",
         "while c do x=.5 d=2 end\n");

    /* Concat followed by a digit must NOT be treated as a dot-led number. */
    test("concat-number-untouched",
         "x=a..8",
         "x=a..8\n");

    /* A `;` statement separator ends the RHS (bihupifema, pocket_blokuz). */
    test("compound-rhs-semicolon",
         "x+=1;f()",
         "x = x + (1) ;f()\n");

    /* A long string whose `]]` lands exactly at end-of-line must NOT leave
       the preprocessor in in_long mode (walkeramiga: `imgdata=[[...]]`). */
    test("long-string-close-at-eol",
         "imgdata=[[0011]]\nx+=1",
         "imgdata=[[0011]]\nx = x + (1)\n");

    /* Mid-line `?` print shorthand jammed against a number (gumarusiye:
       `played[e]=4?e,0,0`) must emit a separating space, not `4print(...)`. */
    test("print-shorthand-after-number",
         "played[e]=4?e,0,0",
         "played[e]=4 print(e,0,0)\n");

    /* Mid-line `?` jammed against `do` (pilatro: `do?x`) — `doprint` fuses
       into one identifier without the space. */
    test("print-shorthand-after-do",
         "while c do?x end",
         "while c do print(x )end\n");

    /* Mid-line short-form while (gumarusiye:
       `local n=0while(getwet(...)>.5and ...)n+=1`). */
    test("midline-short-while",
         "local n=0while(getwet(x)>.5and not t(y))n+=1",
         "local n=0 while getwet(x)>.5 and not t(y) do n = n + (1) end\n");

    /* Short-form if with else clause (pilatro_v1): the else belongs to the
       short if, so it must stay inside the then…end wrap — previously the
       body stopped at `else` and emitted `end` before it (`endelse`). */
    test("midline-short-if-else",
         "cls()if(a)x=1 else x=2",
         "cls()if a then x=1 else x=2 end\n");

    /* Compound bitwise OR / AND assignment (PICO-8 |= and &=). */
    test("bor-assign",
         "flags|=4",
         "flags = flags | (4)\n");

    test("band-assign",
         "flags&=mask",
         "flags = flags & (mask)\n");

    /* `@` peek jammed against `return` (hotel_for_sale, forlornshores):
       must not fuse into `returnpeek(...)`. */
    test("peek-after-return",
         "function f(n)return@n end",
         "function f(n)return peek(n) end\n");

    /* `\` after `if(...)` close paren is an expression continuation, not a
       short-form body (soulbound: `if(e.x+4)\\8==sn.x then`). */
    test("if-paren-intdiv-continuation",
         "if(e.x+4)\\8==sn.x then f() end",
         "if(e.x+4)//8==sn.x then f() end\n");

    /* Compound-assign LHS with PICO-8 ops inside the index (tameyedija):
       the `\\` in the LHS must convert too. */
    test("compound-lhs-intdiv-index",
         "bt[(i-1)\\16+1]|=shl(1,(i-1)%16)",
         "bt[(i-1)//16+1] = bt[(i-1)//16+1] | (shl(1,(i-1)%16))\n");

    /* Single-byte P8SCII glyphs (ROM carts): 0x91=➡️ 0x8B=⬅️ map to the same
       _PG_XXXX globals as the UTF-8 path (button constants). */
    test("rom-glyph-button-idents",
         "x+=axis(\x91,\x8b)",
         "x = x + (axis(_PG_27A1,_PG_2B05))\n");

    /* Glyph as compound-assign LHS. */
    test("rom-glyph-lhs",
         "\x94+=1",
         "_PG_2B06 = _PG_2B06 + (1)\n");

    /* Consecutive glyphs fuse into ONE identifier, as in PICO-8. */
    test("rom-glyph-multi-ident",
         "\x91\x8b=2",
         "_PG_27A1_PG_2B05=2\n");

    /* Glyph bytes inside strings stay raw (P8SCII rendering needs them). */
    test("rom-glyph-in-string",
         "print(\"\x91ok\")",
         "print(\"\x91ok\")\n");

    /* if-do post-pass: keyword inside an identifier (`p.onend`) or string
       ("return") must not derail the scan (cattlecrisis). */
    test("if-do-keyword-in-ident-and-string",
         "if p.onend==\"return\"do\nf()\nend",
         "if p.onend==\"return\"then\nf()\nend\n");

    /* Compound assignment with the RHS on the next line (pico_ball). */
    test("compound-rhs-next-line",
         "peephole += \n0.05",
         "peephole = peephole + (0.05)\n");

    /* ^= power-assign */
    test("pow-assign",
         "x^=2",
         "x = x ^ (2)\n");

    /* RHS operand chain jammed against the NEXT compound statement
       (mossmoss: `e+=d and 0or t[n]o+=…`) — `t[n]` is part of the RHS;
       the new statement starts at `o`. */
    test("compound-rhs-jammed-index-operand",
         "e+=d and 0or t[n]o+=d and t[n]or 0",
         "e = e + (d and 0 or t[n]) o = o + (d and t[n]or 0)\n");

    /* Short-if condition continuing past the close paren (bobobepubi):
       `if (a) and b stmt` — condition is `(a) and b`, body `stmt`. */
    test("short-if-cond-extension",
         "if (counters.bgm==1) and bgm_start music\"10\"",
         "if (counters.bgm==1) and bgm_start then music\"10\" end\n");

    /* Mid-line extended condition + `do` block form + compound in the rest
       (lootslime). */
    test("midline-if-cond-extension-do",
         "ep()if(l.hit_left or l.hit_right)and l.vely>0do l.vely+=.1if(l.vely>1.5)l.vely=1.5",
         "ep()if(l.hit_left or l.hit_right)and l.vely>0 then  l.vely = l.vely + (.1) if l.vely>1.5 then l.vely=1.5 end\n");

    /* Else-binding: each nested short-if claims one else in stack order;
       the unclaimed else ends the inner body (pavilion). */
    test("nested-short-if-else-binding",
         "cls()if(a)if(b)x=1 else y=1 else z=1",
         "cls()if a then if b then x=1 else y=1  end else z=1 end\n");

    test("pavilion-block-if-nested-else",
         "n.t+=n.i if n.K==0do if(n.nt)if(L<0)a(function()nt(3)end)else nf()else n.a=false",
         "n.t = n.t + (n.i) if n.K==0 then if n.nt then if L<0 then a(function()nt(3)end)else nf() end else n.a=false end\n");

    /* Short-if body opening a MULTI-LINE long string (of_honey): the `end`
       must follow the string close, not sit inside the string. */
    test("short-if-multiline-longstring-body",
         "if(a==2)e.d=[[queen\nroom.\n]]\nf()",
         "if a==2 then e.d=[[queen\nroom.\n]] end\nf()\n");

    /* String-call statement ends the RHS (libryinth: `s..=n sfx"8"`). */
    test("compound-rhs-string-call",
         "s..=n sfx\"8\"",
         "s = s .. (n) sfx\"8\"\n");

    /* A comment directly after `if (cond)` means the statement and `then`
       are on a FOLLOWING line — multi-line if, NOT a short form
       (mouse_required). */
    test("if-paren-comment-multiline-cond",
         "if (a and b(x)) -- box\nor (c and d) then\nreturn true\nend",
         "if (a and b(x)) -- box\nor (c and d) then\nreturn true\nend\n");

    /* …and the deferred end is injected at the first NEWLINE OUTSIDE
       STRINGS (PICO-8's rule): carried through `]]elseif…d[[` reopenings,
       then placed at EOL after any trailing code — `]]end yield()` gets the
       injected end AFTER yield(), keeping yield inside the wrapped while
       (of_honey lines 69-95). */
    test("short-while-longstring-elseif-chain",
         "function f()\nwhile(c)x=1 if n<6do e.b=d[[a\n]]elseif n<12do e.b=d[[c\n]]end yield()\nend",
         "function f()\nwhile c do x=1 if n<6 then e.b=d[[a\n]]elseif n<12 then e.b=d[[c\n]]end yield() end\nend\n");

    /* --- `if EXPR do` → `if EXPR then` post-pass --- */

    test("if-do-simple",
         "if x do f() end",
         "if x then f() end\n");

    /* Short-form-if also handles `if (x) do …` directly (collapses to
       `if x then … end` without the parens). */
    test("if-paren-only-do",
         "if (x) do f() end",
         "if x then f() end\n");

    /* The bug from pilatro: parens are sub-expression, condition continues
       past the close-paren with > 0, then 'do' instead of 'then'. */
    test("if-paren-subexpr-do",
         "if (r[i] or 0) > 0 do f() end",
         "if (r[i] or 0) > 0 then f() end\n");

    test("if-minified-do",
         "if(x)>0do f() end",
         "if(x)>0 then f() end\n");

    test("elseif-do",
         "if x then a() elseif y do b() end",
         "if x then a() elseif y then b() end\n");

    /* Regression: an `if(cond)stmt-with-compound-assign` line gets handled
       by the line-level compound-assign path (not short-form-if), so no
       `then` gets inserted. The post-pass MUST NOT grab a downstream
       `for ... do`'s `do` as if it belonged to the if. */
    test("if-do-postpass-respects-for-boundary",
         "nN()if(j>0)j-=1 return\nfor n in all(u) do f() end",
         "nN()if j>0 then j = j - (1) return end\nfor n in all(u) do f() end\n");

    /* Inline short-form if with compound-assign in body must become
       `if cond then x = x op (y) end`, not `if(cond)x = x op (y)`. */
    test("inline-if-with-compound-assign",
         "cls()if(j>0)j-=1",
         "cls()if j>0 then j = j - (1) end\n");

    /* --- PICO-8 operator conversions --- */

    /* >>> logical right shift → >> */
    test("lshr-operator",
         "x = a >>> b",
         "x = a >> b\n");

    /* ^^ XOR → ~ */
    test("xor-operator",
         "x = a ^^ b",
         "x = a ~ b\n");

    /* \ integer division → // */
    test("intdiv-operator",
         "y += x\\w",
         "y = y + (x//w)\n");

    /* @expr → peek(expr) */
    test("peek-ident",
         "x = @addr",
         "x = peek(addr)\n");

    /* @(expr) → peek(expr) */
    test("peek-paren",
         "x = @(addr + 1)",
         "x = peek(addr + 1)\n");

    /* @0x5f28 → peek(0x5f28) */
    test("peek-hex",
         "x = @0x5f28",
         "x = peek(0x5f28)\n");

    /* %expr → peek2(expr) when unary */
    test("peek2-ident",
         "x = %src",
         "x = peek2(src)\n");

    /* % as modulo when binary */
    test("modulo-binary",
         "x = a % b",
         "x = a % b\n");

    /* $expr → peek4(expr) */
    test("peek4-ident",
         "x = $addr",
         "x = peek4(addr)\n");

    /* Combined: cache += %src >>> 16 */
    test("compound-peek2-lshr",
         "cache+=%src>>>16",
         "cache = cache + (peek2(src)>>16)\n");

    /* \= compound assignment */
    test("intdiv-assign",
         "x \\= 2",
         "x = x // (2)\n");

    /* ^^= compound assignment */
    test("xor-assign",
         "x ^^= 0xff",
         "x = x ~ (0xff)\n");

    printf("\n=== Results: %d/%d passed ===\n", tests_passed, tests_run);
    return tests_passed == tests_run ? 0 : 1;
}
