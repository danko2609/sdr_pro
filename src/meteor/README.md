# Meteor-M LRPT demodulator and decoder

Weather pictures from the Meteor-M satellites. Two libraries by dbdexter-dev, both under the
MIT licence (see `demod/LICENSE` and `decode/LICENSE`):

- `demod/`: [meteor_demod](https://github.com/dbdexter-dev/meteor_demod) at bf8f6eb, the DSP part only
  (`demod.c` and `dsp/`).
- `decode/`: [meteor_decode](https://github.com/dbdexter-dev/meteor_decode) at e7ca456, without its
  command line and image writers.

`shim.c` is SDR Pro's own: a plain C interface for the C++ app, with the packet handling from
meteor_decode's `main.c`.

One change from upstream: `decode/math/int.c` returns early for very small numbers, because
`__builtin_clz(0)` is undefined and on x86 led to a division by zero.
