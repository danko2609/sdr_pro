RNNoise 0.1.1 from https://github.com/xiph/rnnoise (tag v0.1.1), BSD licence, see COPYING.
Only the files the noise suppressor itself needs are here, unchanged except for `rnn.c`: its
matrix loops run in memory order, which gives the same results several times faster on a
small ARM core.
