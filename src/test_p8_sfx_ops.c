/* Build: gcc -o build_test_p8_sfx_ops.exe src/test_p8_sfx_ops.c src/p8_sfx_ops.c src/p8_rom.c -I src -I . */
#include <stdio.h>
#include <string.h>
#include "p8_sfx_ops.h"
#include "p8_rom.h"

static int tests_run = 0, tests_passed = 0;
static void check(const char *name, int ok) {
    tests_run++;
    if (ok) { tests_passed++; printf("PASS [%s]\n", name); }
    else            printf("FAIL [%s]\n", name);
}

static uint8_t mem[P8_ROM_SIZE];

int main(void) {
    /* --- note round-trip at field boundaries --- */
    memset(mem, 0, sizeof(mem));
    p8_note n = { .pitch = 63, .wave = 7, .volume = 7, .effect = 7, .custom = true };
    sfx_note_set(mem, 0, 0, n);
    p8_note r = sfx_note_get(mem, 0, 0);
    check("note-max-fields", r.pitch == 63 && r.wave == 7 && r.volume == 7 &&
                             r.effect == 7 && r.custom == true);
    check("note-raw-word", mem[0x3200] == 0xFF && mem[0x3201] == 0xFF);

    n = (p8_note){ .pitch = 0x24, .wave = 2, .volume = 5, .effect = 3, .custom = false };
    sfx_note_set(mem, 8, 1, n);
    int base = 0x3200 + 8 * 68 + 1 * 2;
    check("note-word-known", mem[base] == 0x48 && mem[base + 1] == 0x75);
    r = sfx_note_get(mem, 8, 1);
    check("note-known-roundtrip", r.pitch == 0x24 && r.wave == 2 &&
                                  r.volume == 5 && r.effect == 3 && !r.custom);

    n = (p8_note){ .pitch = 255, .wave = 255, .volume = 255, .effect = 255, .custom = true };
    sfx_note_set(mem, 0, 2, n);
    r = sfx_note_get(mem, 0, 2);
    check("note-masking", r.pitch == 63 && r.wave == 7 && r.volume == 7 && r.effect == 7);

    /* --- header bytes --- */
    sfx_speed_set(mem, 5, 16);
    sfx_loop_start_set(mem, 5, 4);
    sfx_loop_end_set(mem, 5, 12);
    check("hdr-roundtrip", sfx_speed_get(mem, 5) == 16 &&
                           sfx_loop_start_get(mem, 5) == 4 &&
                           sfx_loop_end_get(mem, 5) == 12);
    check("hdr-raw", mem[0x3200 + 5*68 + 65] == 16 &&
                     mem[0x3200 + 5*68 + 66] == 4 &&
                     mem[0x3200 + 5*68 + 67] == 12);

    /* --- serializer cross-check: ops-built record vs known text --- */
    memset(mem, 0, sizeof(mem));
    sfx_speed_set(mem, 0, 0x10);
    sfx_note_set(mem, 0, 0, (p8_note){ .pitch = 0x24, .wave = 2, .volume = 5, .effect = 3 });
    static char out[12000];
    size_t len = p8_rom_serialize_sfx(out, mem);
    check("xcheck-size", len == 10816);
    check("xcheck-header", strncmp(out, "00100000", 8) == 0);
    check("xcheck-note0", strncmp(out + 8, "24253", 5) == 0);

    /* --- music patterns --- */
    memset(mem, 0, sizeof(mem));
    music_sfx_set(mem, 0, 0, 5);
    music_enabled_set(mem, 0, 0, true);
    music_sfx_set(mem, 0, 1, 6);  music_enabled_set(mem, 0, 1, true);
    music_sfx_set(mem, 0, 2, 7);  music_enabled_set(mem, 0, 2, true);
    music_sfx_set(mem, 0, 3, 8);  music_enabled_set(mem, 0, 3, true);
    music_flag_set(mem, 0, 0, true);
    check("music-values", music_sfx_get(mem, 0, 0) == 5 &&
                          music_enabled_get(mem, 0, 0) &&
                          music_flag_get(mem, 0, 0) &&
                          !music_flag_get(mem, 0, 1));
    check("music-raw", mem[0x3100] == 0x85 && mem[0x3101] == 0x06 &&
                       mem[0x3102] == 0x07 && mem[0x3103] == 0x08);
    music_enabled_set(mem, 0, 3, false);
    check("music-disable", !music_enabled_get(mem, 0, 3) &&
                           music_sfx_get(mem, 0, 3) == 8 &&
                           (mem[0x3103] & 0x40));
    music_flag_set(mem, 0, 0, false);
    check("music-flag-clear", mem[0x3100] == 0x05);

    mem[0x3100] = 0x85; mem[0x3101] = 0x06; mem[0x3102] = 0x07; mem[0x3103] = 0x08;
    len = p8_rom_serialize_music(out, mem);
    check("xcheck-music-size", len == 768);
    check("xcheck-music-line0", strncmp(out, "01 05060708", 11) == 0);

    printf("\n=== Results: %d/%d passed ===\n", tests_passed, tests_run);
    return tests_passed == tests_run ? 0 : 1;
}
