// src/fw2/audio_fw2.c — Phase-3 silent audio seam for FreeWili 2.
// The engine's sfx()/music() run through portable p8_sfx.c; actual sound output
// (NAU88C10 + I2S) lands in Phase 6. These satisfy the audio.h seam so the engine
// links and the game loop's audio_pause/resume + the `audio` Lua module work.
#include "audio.h"
#include "lua.h"
#include "lauxlib.h"

bool audio_init(void) { return true; }
void audio_tone(int channel, float freq, int duration_ms, int waveform) {
    (void)channel; (void)freq; (void)duration_ms; (void)waveform;
}
void audio_stop(int channel) { (void)channel; }
void audio_volume(int level) { (void)level; }
void audio_pause(void) {}
void audio_resume(void) {}

static const luaL_Reg audiolib[] = { { NULL, NULL } };
int luaopen_audio(lua_State *L) {
    luaL_newlib(L, audiolib);
    return 1;
}
