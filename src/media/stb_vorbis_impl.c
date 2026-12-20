/* stb_vorbis Ogg Vorbis decoder, compiled as C (it does not build cleanly as C++).
   Used by audio_player.cpp for GW2 sounds stored as Ogg Vorbis. */
#define STB_VORBIS_NO_STDIO
#define STB_VORBIS_NO_PUSHDATA_API
#include "stb_vorbis.c"

/* Castlemist's own: the pull decoder behind an opaque handle, so the caller decodes
   straight into its one bounded buffer. cm_vorbis_open refuses a buffer longer than
   INT_MAX instead of narrowing its length; NULL when it is no Vorbis stream.
   cm_vorbis_read decodes up to num_shorts interleaved samples (whole frames) and
   returns the frames decoded, 0 at the end. */
void *cm_vorbis_open(const unsigned char *mem, size_t len, int *channels, int *sample_rate)
{
   int error = 0;
   stb_vorbis *v;
   if (mem == NULL || len == 0 || len > 0x7fffffff) return NULL;
   v = stb_vorbis_open_memory(mem, (int) len, &error, NULL);
   if (v == NULL) return NULL;
   if (v->channels <= 0 || v->sample_rate == 0) { stb_vorbis_close(v); return NULL; }
   *channels = v->channels;
   *sample_rate = (int) v->sample_rate;
   return v;
}

int cm_vorbis_read(void *h, short *buffer, int num_shorts)
{
   stb_vorbis *v = (stb_vorbis *) h;
   if (v == NULL || num_shorts < v->channels) return 0;
   return stb_vorbis_get_samples_short_interleaved(v, v->channels, buffer, num_shorts);
}

void cm_vorbis_close(void *h)
{
   if (h != NULL) stb_vorbis_close((stb_vorbis *) h);
}
