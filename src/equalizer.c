#include "equalizer.h"

#include <math.h>
#include <pthread.h>
#include <string.h>

#define EQ_PI 3.14159265358979323846
#define EQ_Q 1.1

typedef struct {
    double b0;
    double b1;
    double b2;
    double a1;
    double a2;
    double z1[EQ_MAX_CHANNELS];
    double z2[EQ_MAX_CHANNELS];
} Biquad;

static const float band_frequencies[EQ_BANDS] = {
    31.0f, 62.0f, 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f};

static const char* const band_labels[EQ_BANDS] = {
    "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"};

static const char* const preset_names[] = {
    "Flat", "Rock", "Pop", "Jazz", "Classical", "Bass Boost", "Vocal", "Electronic"};
#define EQ_PRESET_COUNT ((int)(sizeof(preset_names) / sizeof(preset_names[0])))

static const float preset_gains[][EQ_BANDS] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {5, 4, 2, -1, -2, 0, 2, 4, 5, 5},
    {-1, 0, 2, 4, 4, 2, 0, -1, -1, 0},
    {3, 2, 1, 2, -1, -1, 0, 1, 2, 3},
    {4, 3, 2, 1, -1, -1, 0, 2, 3, 4},
    {8, 7, 5, 3, 1, 0, 0, 0, 0, 0},
    {-2, -1, 0, 2, 4, 5, 4, 2, 0, -1},
    {4, 3, 1, 0, -2, 2, 1, 3, 4, 5},
};

static pthread_mutex_t eq_mutex = PTHREAD_MUTEX_INITIALIZER;

static int eq_enabled = 1;
static int eq_sample_rate = 44100;
static int eq_channels = 2;
static int eq_preset = 0;
static int eq_bypass = 1;
static float eq_gains[EQ_BANDS];
static Biquad eq_filters[EQ_BANDS];

static void eq_set_unity(Biquad* filter) {
    filter->b0 = 1.0;
    filter->b1 = 0.0;
    filter->b2 = 0.0;
    filter->a1 = 0.0;
    filter->a2 = 0.0;
}

static void eq_recompute_locked(void) {
    eq_bypass = 1;

    for (int band = 0; band < EQ_BANDS; band++) {
        Biquad* filter = &eq_filters[band];
        float gain = eq_gains[band];
        double frequency = band_frequencies[band];
        double nyquist = (double)eq_sample_rate * 0.5;

        if (fabsf(gain) < 0.05f || frequency >= nyquist * 0.95) {
            eq_set_unity(filter);
            continue;
        }

        double amplitude = pow(10.0, (double)gain / 40.0);
        double omega = 2.0 * EQ_PI * frequency / (double)eq_sample_rate;
        double alpha = sin(omega) / (2.0 * EQ_Q);
        double cosine = cos(omega);
        double a0 = 1.0 + alpha / amplitude;

        filter->b0 = (1.0 + alpha * amplitude) / a0;
        filter->b1 = (-2.0 * cosine) / a0;
        filter->b2 = (1.0 - alpha * amplitude) / a0;
        filter->a1 = (-2.0 * cosine) / a0;
        filter->a2 = (1.0 - alpha / amplitude) / a0;

        eq_bypass = 0;
    }
}

static void eq_reset_locked(void) {
    for (int band = 0; band < EQ_BANDS; band++) {
        memset(eq_filters[band].z1, 0, sizeof(eq_filters[band].z1));
        memset(eq_filters[band].z2, 0, sizeof(eq_filters[band].z2));
    }
}

void eq_init(void) {
    pthread_mutex_lock(&eq_mutex);

    eq_enabled = 1;
    eq_sample_rate = 44100;
    eq_channels = 2;
    eq_preset = 0;

    for (int band = 0; band < EQ_BANDS; band++) {
        eq_gains[band] = preset_gains[0][band];
    }

    eq_recompute_locked();
    eq_reset_locked();

    pthread_mutex_unlock(&eq_mutex);
}

void eq_set_sample_rate(int sample_rate, int channels) {
    if (sample_rate <= 0) {
        sample_rate = 44100;
    }
    if (channels < 1) {
        channels = 1;
    }
    if (channels > EQ_MAX_CHANNELS) {
        channels = EQ_MAX_CHANNELS;
    }

    pthread_mutex_lock(&eq_mutex);

    if (eq_sample_rate != sample_rate || eq_channels != channels) {
        eq_sample_rate = sample_rate;
        eq_channels = channels;
        eq_recompute_locked();
    }
    eq_reset_locked();

    pthread_mutex_unlock(&eq_mutex);
}

void eq_reset(void) {
    pthread_mutex_lock(&eq_mutex);
    eq_reset_locked();
    pthread_mutex_unlock(&eq_mutex);
}

void eq_apply(short* buffer, long frames, int channels) {
    if (buffer == NULL || frames <= 0 || channels <= 0) {
        return;
    }

    pthread_mutex_lock(&eq_mutex);

    if (!eq_enabled || eq_bypass) {
        pthread_mutex_unlock(&eq_mutex);
        return;
    }

    int active_channels = channels < EQ_MAX_CHANNELS ? channels : EQ_MAX_CHANNELS;

    for (long frame = 0; frame < frames; frame++) {
        for (int channel = 0; channel < active_channels; channel++) {
            long index = frame * channels + channel;
            double sample = (double)buffer[index];

            for (int band = 0; band < EQ_BANDS; band++) {
                Biquad* filter = &eq_filters[band];
                double output = filter->b0 * sample + filter->z1[channel];

                filter->z1[channel] = filter->b1 * sample - filter->a1 * output + filter->z2[channel];
                filter->z2[channel] = filter->b2 * sample - filter->a2 * output;
                sample = output;
            }

            if (sample > 32767.0) {
                sample = 32767.0;
            }
            if (sample < -32768.0) {
                sample = -32768.0;
            }

            buffer[index] = (short)sample;
        }
    }

    pthread_mutex_unlock(&eq_mutex);
}

void eq_set_enabled(int enabled) {
    pthread_mutex_lock(&eq_mutex);
    eq_enabled = enabled ? 1 : 0;
    eq_reset_locked();
    pthread_mutex_unlock(&eq_mutex);
}

int eq_is_enabled(void) {
    int enabled;
    pthread_mutex_lock(&eq_mutex);
    enabled = eq_enabled;
    pthread_mutex_unlock(&eq_mutex);
    return enabled;
}

int eq_preset_count(void) {
    return EQ_PRESET_COUNT;
}

const char* eq_preset_name(int index) {
    if (index < 0 || index >= EQ_PRESET_COUNT) {
        return "Custom";
    }
    return preset_names[index];
}

int eq_preset_index(void) {
    int index;
    pthread_mutex_lock(&eq_mutex);
    index = eq_preset;
    pthread_mutex_unlock(&eq_mutex);
    return index;
}

void eq_apply_preset(int index) {
    if (index < 0 || index >= EQ_PRESET_COUNT) {
        return;
    }

    pthread_mutex_lock(&eq_mutex);

    for (int band = 0; band < EQ_BANDS; band++) {
        eq_gains[band] = preset_gains[index][band];
    }
    eq_preset = index;
    eq_recompute_locked();
    eq_reset_locked();

    pthread_mutex_unlock(&eq_mutex);
}

void eq_set_band_gain(int band, float gain) {
    if (band < 0 || band >= EQ_BANDS) {
        return;
    }

    if (gain < EQ_MIN_GAIN) {
        gain = EQ_MIN_GAIN;
    }
    if (gain > EQ_MAX_GAIN) {
        gain = EQ_MAX_GAIN;
    }

    pthread_mutex_lock(&eq_mutex);

    if (fabsf(eq_gains[band] - gain) < 0.01f) {
        pthread_mutex_unlock(&eq_mutex);
        return;
    }

    eq_gains[band] = gain;
    eq_preset = -1;
    eq_recompute_locked();
    eq_reset_locked();

    pthread_mutex_unlock(&eq_mutex);
}

float eq_get_band_gain(int band) {
    if (band < 0 || band >= EQ_BANDS) {
        return 0.0f;
    }

    float gain;
    pthread_mutex_lock(&eq_mutex);
    gain = eq_gains[band];
    pthread_mutex_unlock(&eq_mutex);
    return gain;
}

void eq_get_gains(float* out, int max_bands) {
    if (out == NULL || max_bands <= 0) {
        return;
    }

    pthread_mutex_lock(&eq_mutex);
    int count = max_bands < EQ_BANDS ? max_bands : EQ_BANDS;
    for (int band = 0; band < count; band++) {
        out[band] = eq_gains[band];
    }
    pthread_mutex_unlock(&eq_mutex);
}

const char* eq_band_label(int band) {
    if (band < 0 || band >= EQ_BANDS) {
        return "";
    }
    return band_labels[band];
}
