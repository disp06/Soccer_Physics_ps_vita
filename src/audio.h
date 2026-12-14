#pragma once
int  audio_load(const char *name);
void audio_assign(int src, int clip, bool loop);
void audio_set_music_source(int src);
void audio_set_master(float music, float sfx);
void audio_play(int src, float vol, float pitch, double delay = 0);
void audio_set_volume(int src, float vol);
float audio_get_volume(int src);
void audio_stop(int src);
bool audio_is_playing(int src);
