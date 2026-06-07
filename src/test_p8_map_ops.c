/* Build: gcc -o build_test_p8_map_ops.exe src/test_p8_map_ops.c src/p8_map_ops.c src/p8_rom.c -I src -I . */
#include <stdio.h>
#include <string.h>
#include "p8_map_ops.h"
#include "p8_rom.h"

static int run = 0, ok = 0;
static void check(const char *n, int c) { run++; if (c){ok++; printf("PASS [%s]\n", n);} else printf("FAIL [%s]\n", n); }

static uint8_t mem[P8_ROM_SIZE];

int main(void) {
    check("addr-row0",  map_addr(0,0)  == 0x2000);
    check("addr-r0c5",  map_addr(5,0)  == 0x2005);
    check("addr-row31", map_addr(0,31) == 0x2000 + 31*128);
    check("addr-row32", map_addr(0,32) == 0x1000);
    check("addr-row63", map_addr(0,63) == 0x1000 + 31*128);
    check("addr-oob",   map_addr(128,0) == -1 && map_addr(0,64) == -1 && map_addr(-1,0) == -1);

    memset(mem, 0, sizeof(mem));
    map_set(mem, 3, 0, 0xAB);
    map_set(mem, 0, 32, 0x9C);
    check("set-lo", mem[0x2003] == 0xAB && map_get(mem,3,0) == 0xAB);
    check("set-hi", mem[0x1000] == 0x9C && map_get(mem,0,32) == 0x9C);
    map_set(mem, 200, 0, 5);
    check("set-oob-noop", map_get(mem,200,0) == 0);
    map_set(mem, 1, 0, 0x1FF);
    check("set-mask", map_get(mem,1,0) == 0xFF);

    memset(mem, 0, sizeof(mem));
    map_set(mem, 0, 0, 0xAB);
    map_set(mem, 1, 0, 0x07);
    static char out[9000];
    size_t len = p8_rom_serialize_map(out, mem);
    check("xcheck-size", len == 8224);
    check("xcheck-line0", strncmp(out, "ab07", 4) == 0);

    memset(mem, 0, sizeof(mem));
    map_set(mem,0,0,9); map_set(mem,4,0,9);
    map_fill(mem, 2, 0, 5);
    check("fill-run", map_get(mem,1,0)==5 && map_get(mem,2,0)==5 && map_get(mem,3,0)==5);
    check("fill-stops", map_get(mem,0,0)==9 && map_get(mem,4,0)==9);
    check("fill-noop-same", (map_fill(mem,2,0,5), map_get(mem,2,0)==5));

    memset(mem, 0, sizeof(mem));
    for (int i=0;i<6;i++) map_set(mem, i, 31, 0x10+i);
    uint8_t buf[6];
    map_read_region(mem, 0, 31, 6, 1, buf);
    check("region-read", buf[0]==0x10 && buf[5]==0x15);
    map_write_region(mem, 0, 32, 6, 1, buf);
    check("region-write", map_get(mem,0,32)==0x10 && map_get(mem,5,32)==0x15);
    check("region-write-hi-raw", mem[0x1000]==0x10 && mem[0x1005]==0x15);

    printf("\n=== Results: %d/%d passed ===\n", ok, run);
    return ok == run ? 0 : 1;
}
