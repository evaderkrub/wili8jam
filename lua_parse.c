/* lua_parse.c ? parse a Lua file (binary-safe) and report the first error */
#include <stdio.h>
#include <stdlib.h>
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: lua_parse <file>\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", argv[1]); return 2; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = (char*)malloc(n);
    fread(buf, 1, n, f);
    fclose(f);
    lua_State *L = luaL_newstate();
    int r = luaL_loadbuffer(L, buf, n, argv[1]);
    if (r != LUA_OK) {
        printf("PARSE-ERROR: %s\n", lua_tostring(L, -1));
        return 1;
    }
    printf("OK\n");
    return 0;
}
