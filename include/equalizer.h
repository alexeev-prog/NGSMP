#ifndef EQUALIZER_H
#define EQUALIZER_H

#define EQ_BANDS 10
#define EQ_MIN_GAIN (-12.0f)
#define EQ_MAX_GAIN 12.0f
#define EQ_MAX_CHANNELS 2

void eq_init(void);
void eq_set_sample_rate(int sample_rate, int channels);
void eq_reset(void);
void eq_apply(short* buffer, long frames, int channels);

void eq_set_enabled(int enabled);
int eq_is_enabled(void);

int eq_preset_count(void);
const char* eq_preset_name(int index);
int eq_preset_index(void);
void eq_apply_preset(int index);

void eq_set_band_gain(int band, float gain);
float eq_get_band_gain(int band);
void eq_get_gains(float* out, int max_bands);
const char* eq_band_label(int band);

#endif
