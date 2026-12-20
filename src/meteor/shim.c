/* A plain interface to meteor_demod and meteor_decode for SDR Pro, which is C++ and can't include
 * their headers (C99 complex numbers, packed structures). The packet handling follows
 * meteor_decode's own main.c. */
#define _GNU_SOURCE
#include <complex.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "shim.h"
#include "demod/demod.h"
#include "demod/dsp/agc.h"
#include "demod/dsp/pll.h"
#include "decode/channel.h"
#include "decode/decode.h"
#include "decode/parser/mcu_parser.h"
#include "decode/protocol/mpdu.h"

#define CHANNELS 3

static int _oqpsk, _symrate, _demod_on;
static Channel _ch[CHANNELS];
static int _ch_on;
static uint64_t _first_time, _last_time;
static int _first, _packets;
static Mpdu _mpdu;

void meteor_demod_start(int samplerate, int symrate, int oqpsk, float freq_max_hz)
{
	if (_demod_on) demod_deinit();
	_oqpsk = oqpsk;
	_symrate = symrate;
	demod_init(PLL_BW, SYM_BW, samplerate, symrate, INTERP_FACTOR, RRC_ORDER, oqpsk, freq_max_hz * 2 * M_PI / symrate);
	_demod_on = 1;
}

int meteor_demod_push(const float *iq, int n, int8_t *out)
{
	int i, k = 0;
	for (i = 0; i < n; i++) {
		float complex s = iq[2 * i] + I * iq[2 * i + 1];
		if (_oqpsk ? demod_oqpsk(&s) : demod_qpsk(&s)) {
			float re = crealf(s) / 2, im = cimagf(s) / 2;
			out[k++] = (int8_t)(re > 127 ? 127 : re < -127 ? -127 : re);
			out[k++] = (int8_t)(im > 127 ? 127 : im < -127 ? -127 : im);
		}
	}
	return pll_did_lock_once() ? k : 0;
}

int meteor_demod_locked(void) { return pll_get_locked(); }

float meteor_demod_carrier(void) { return pll_get_freq() * _symrate / (2 * M_PI) * (_oqpsk ? 2 : 1); }

static int preferred_channel(int apid)
{
	switch (apid) {
		case 64: return 2;
		case 65: return 1;
		case 66: return 0;
		case 67: return 1;
		case 68: return 0;
		case 69: return 2;
		default: return 0;
	}
}

static void process_mpdu(Mpdu *mpdu)
{
	unsigned int seq, apid, lines_lost;
	static uint8_t strip[MCU_PER_MPDU][8][8];
	uint64_t time;
	int i;

	seq = mpdu_seq(mpdu);
	apid = mpdu_apid(mpdu);
	time = mpdu_raw_time(mpdu);
	if (_first) _first_time = time;
	/* After a reboot the satellite's clock can jump backwards: leave those packets out */
	if (time < _first_time && _first_time - time < US_PER_DAY / 2) return;
	_last_time = time;
	_first = 0;
	if (apid < 64 || apid > 69) return;

	for (i = 0; i < CHANNELS && _ch[i].apid != (int)apid; i++);
	if (i == CHANNELS) {
		i = preferred_channel(apid);
		if (_ch[i].apid < 0) {
			_ch[i].apid = apid;
		} else {
			for (i = 0; i < CHANNELS && _ch[i].apid >= 0; i++);
			if (i == CHANNELS) return;
			_ch[i].apid = apid;
		}
	}
	avhrr_decode(strip, &mpdu->data.mcu.avhrr, mpdu_len(mpdu));
	if (_ch[i].mpdu_seq < 0) {
		lines_lost = (_last_time - _first_time) / MPDU_US_PER_LINE;
		_ch[i].mpdu_seq = (seq - MPDU_PER_PERIOD * lines_lost - 1 + MPDU_MAX_SEQ) % MPDU_MAX_SEQ;
	}
	channel_append_strip(&_ch[i], (const uint8_t (*)[8][8])strip, mpdu->data.mcu.avhrr.seq, seq);
	_packets++;
}

void meteor_decode_start(int diffcoded, int interleaved)
{
	int i;
	meteor_decode_stop();
	for (i = 0; i < CHANNELS; i++) channel_init(&_ch[i], -1);
	_ch_on = 1;
	_first = 1;
	_packets = 0;
	_first_time = _last_time = 0;
	decode_init(diffcoded, interleaved);
}

void meteor_decode_stop(void)
{
	int i;
	if (!_ch_on) return;
	for (i = 0; i < CHANNELS; i++) channel_close(&_ch[i]);
	_ch_on = 0;
}

int meteor_decode_step(int (*read)(int8_t *dst, size_t len))
{
	DecoderState s = decode_soft_cadu(&_mpdu, read);
	if (s == MPDU_READY) process_mpdu(&_mpdu);
	return s == EOF_REACHED ? METEOR_EOF : s == MPDU_READY ? METEOR_PACKET : s == STATS_ONLY ? METEOR_FRAME_BAD : METEOR_BUSY;
}

int meteor_viterbi(void) { return decode_get_vit(); }
int meteor_rs(void) { return decode_get_rs(); }
int meteor_packets(void) { return _packets; }
unsigned meteor_frame_seq(void) { return decode_get_vcdu_seq(); }

int meteor_lines(void)
{
	unsigned long most = 0;
	int i;
	for (i = 0; i < CHANNELS; i++)
		if (_ch[i].offset > most) most = _ch[i].offset;
	return (int)(most / (MCU_PER_LINE * 8));
}

int meteor_channel_apid(int i) { return _ch_on ? _ch[i].apid : -1; }

const uint8_t *meteor_channel_pixels(int i, unsigned long *len)
{
	*len = _ch_on ? _ch[i].offset : 0;
	return _ch_on ? _ch[i].pixels : NULL;
}

const char *meteor_time(void) { return _last_time ? mpdu_time(_last_time) : ""; }
