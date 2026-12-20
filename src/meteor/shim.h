/* SDR Pro's plain interface to meteor_demod and meteor_decode (see shim.c). */
#ifndef meteor_shim_h
#define meteor_shim_h
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { METEOR_EOF, METEOR_BUSY, METEOR_PACKET, METEOR_FRAME_BAD };

/* freq_max_hz: how far off the carrier may be found, Doppler included. */
void meteor_demod_start(int samplerate, int symrate, int oqpsk, float freq_max_hz);
/* n complex samples as interleaved floats. Writes soft symbols (two bytes each) to out, which
 * needs room for 2*n bytes, and returns how many bytes; none until the carrier was found once. */
int meteor_demod_push(const float *iq, int n, int8_t *out);
int meteor_demod_locked(void);
float meteor_demod_carrier(void);

void meteor_decode_start(int diffcoded, int interleaved);
void meteor_decode_stop(void);
/* One step of decoding. read must fill len bytes and return nonzero, or return 0 to stop. */
int meteor_decode_step(int (*read)(int8_t *dst, size_t len));
int meteor_viterbi(void);
int meteor_rs(void);
int meteor_packets(void);
/* Counts up with each frame that passes error correction. */
unsigned meteor_frame_seq(void);
int meteor_lines(void);
int meteor_channel_apid(int i);
const uint8_t *meteor_channel_pixels(int i, unsigned long *len);
const char *meteor_time(void);

#ifdef __cplusplus
}
#endif
#endif
