/* Copyright (c) 2008-2011 Octasic Inc.
                 2012-2017 Jean-Marc Valin */
/*
   Redistribution and use in source and binary forms, with or without
   modification, are permitted provided that the following conditions
   are met:

   - Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.

   - Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.

   THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
   ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
   LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
   A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE FOUNDATION OR
   CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
   EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
   PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
   PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
   LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
   NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
   SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include <math.h>
#include "opus_types.h"
#include "common.h"
#include "arch.h"
#include "tansig_table.h"
#include "rnn.h"
#include "rnn_data.h"
#include <stdio.h>

static OPUS_INLINE float tansig_approx(float x)
{
    int i;
    float y, dy;
    float sign=1;
    /* Tests are reversed to catch NaNs */
    if (!(x<8))
        return 1;
    if (!(x>-8))
        return -1;
#ifndef FIXED_POINT
    /* Another check in case of -ffast-math */
    if (celt_isnan(x))
       return 0;
#endif
    if (x<0)
    {
       x=-x;
       sign=-1;
    }
    i = (int)floor(.5f+25*x);
    x -= .04f*i;
    y = tansig_table[i];
    dy = 1-y*y;
    y = y + x*dy*(1 - y*x);
    return sign*y;
}

static OPUS_INLINE float sigmoid_approx(float x)
{
   return .5 + .5*tansig_approx(.5*x);
}

static OPUS_INLINE float relu(float x)
{
   return x < 0 ? 0 : x;
}

/* SDR Pro: the sums are built one input at a time, over all neurons, so the weights are read in
   the order they lie in memory and the compiler can use vector instructions. Same result. */
static void add_weighted(float *sum, const rnn_weight *w, int stride, const float *x, int n_in, int n_out)
{
   int i, j;
   for (j=0;j<n_in;j++)
   {
      const float v = x[j];
      const rnn_weight *row = w + j*stride;
      for (i=0;i<n_out;i++)
         sum[i] += row[i]*v;
   }
}

static void activate(float *x, int n, int activation, float scale)
{
   int i;
   if (activation == ACTIVATION_SIGMOID) {
      for (i=0;i<n;i++) x[i] = sigmoid_approx(scale*x[i]);
   } else if (activation == ACTIVATION_TANH) {
      for (i=0;i<n;i++) x[i] = tansig_approx(scale*x[i]);
   } else {
      for (i=0;i<n;i++) x[i] = relu(scale*x[i]);
   }
}

static void compute_dense(const DenseLayer *layer, float *output, const float *input)
{
   int i;
   const int N = layer->nb_neurons;
   float sum[MAX_NEURONS];
   for (i=0;i<N;i++) sum[i] = layer->bias[i];
   add_weighted(sum, layer->input_weights, N, input, layer->nb_inputs, N);
   activate(sum, N, layer->activation, WEIGHTS_SCALE);
   for (i=0;i<N;i++) output[i] = sum[i];
}

static void compute_gru(const GRULayer *gru, float *state, const float *input)
{
   int i;
   const int M = gru->nb_inputs, N = gru->nb_neurons, stride = 3*N;
   float z[MAX_NEURONS], r[MAX_NEURONS], h[MAX_NEURONS], kept[MAX_NEURONS];
   for (i=0;i<N;i++)
   {
      z[i] = gru->bias[i];
      r[i] = gru->bias[N + i];
      h[i] = gru->bias[2*N + i];
   }
   /* Update gate, reset gate, output. */
   add_weighted(z, gru->input_weights, stride, input, M, N);
   add_weighted(z, gru->recurrent_weights, stride, state, N, N);
   activate(z, N, ACTIVATION_SIGMOID, WEIGHTS_SCALE);
   add_weighted(r, gru->input_weights + N, stride, input, M, N);
   add_weighted(r, gru->recurrent_weights + N, stride, state, N, N);
   activate(r, N, ACTIVATION_SIGMOID, WEIGHTS_SCALE);
   for (i=0;i<N;i++) kept[i] = state[i]*r[i];
   add_weighted(h, gru->input_weights + 2*N, stride, input, M, N);
   add_weighted(h, gru->recurrent_weights + 2*N, stride, kept, N, N);
   activate(h, N, gru->activation, WEIGHTS_SCALE);
   for (i=0;i<N;i++)
      state[i] = z[i]*state[i] + (1-z[i])*h[i];
}

#define INPUT_SIZE 42

void compute_rnn(RNNState *rnn, float *gains, float *vad, const float *input) {
  int i;
  float dense_out[MAX_NEURONS];
  float noise_input[MAX_NEURONS*3];
  float denoise_input[MAX_NEURONS*3];
  compute_dense(rnn->model->input_dense, dense_out, input);
  compute_gru(rnn->model->vad_gru, rnn->vad_gru_state, dense_out);
  compute_dense(rnn->model->vad_output, vad, rnn->vad_gru_state);
  for (i=0;i<rnn->model->input_dense_size;i++) noise_input[i] = dense_out[i];
  for (i=0;i<rnn->model->vad_gru_size;i++) noise_input[i+rnn->model->input_dense_size] = rnn->vad_gru_state[i];
  for (i=0;i<INPUT_SIZE;i++) noise_input[i+rnn->model->input_dense_size+rnn->model->vad_gru_size] = input[i];
  compute_gru(rnn->model->noise_gru, rnn->noise_gru_state, noise_input);

  for (i=0;i<rnn->model->vad_gru_size;i++) denoise_input[i] = rnn->vad_gru_state[i];
  for (i=0;i<rnn->model->noise_gru_size;i++) denoise_input[i+rnn->model->vad_gru_size] = rnn->noise_gru_state[i];
  for (i=0;i<INPUT_SIZE;i++) denoise_input[i+rnn->model->vad_gru_size+rnn->model->noise_gru_size] = input[i];
  compute_gru(rnn->model->denoise_gru, rnn->denoise_gru_state, denoise_input);
  compute_dense(rnn->model->denoise_output, gains, rnn->denoise_gru_state);
}
