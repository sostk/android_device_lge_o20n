/*
 * Sound of the TV's own outputs (speakers, optical, headphones, also two at once) and of a soundbar on HDMI 2 (ARC or eARC). LG's sound chip mixes and plays, Android only fills ALSA card 0, device 6 (webOS plays its
 * apps there too) and connects that device to one of them with the same mixer controls as webOS:
 * linux/alsa-ext/alsa-ext-sndout.h in the kernel source describes them.
 *
 * The sound of an HDMI input goes from the plug through the chip's own decoder to the same output, Android never has it: so
 * tone.h does nothing to it, LG's sound modes and the volume of the TV's own outputs do. For a soundbar Android's volume comes
 * extra (from inputs/). alsa-ext-adec.h describes those controls.
 *
 * The first sound takes about 3 seconds longer, the driver then loads the chip's firmware. When the path is ready, the
 * property vendor.o20n.sound tells init to switch the amplifiers on.
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#define LOG_TAG "audio_hw_o20n"

#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <cutils/properties.h>
#include <cutils/str_parms.h>
#include <hardware/audio.h>
#include <hardware/hardware.h>
#include <log/log.h>
#include <system/audio.h>
#include <tinyalsa/asoundlib.h>

#include "../hdmi/sockets.h"
#include "lgse.h"
#include "tone.h"

#define CARD 0
#define DEVICE 6
#define RATE 48000
#define PERIOD 1024 /* frames, 4096 bytes: the driver's biggest */
#define PERIODS 4
#define RETRY_SECONDS 5

#define SPEAKERS 0x01
#define OPTICAL 0x02
#define HEADPHONES 0x10
#define ARC 0x20 /* eARC too, "Sndout EARC OnOff" chooses */
#define FROM_PCM 0x10 /* the port is then the number of the ALSA device */
#define GAIN_0DB 0x800000
#define FROM_DECODER 0x01
#define DECODER 0
#define DECODER_HDMI(port) (4 + (port)) /* the chip's ports, from 1 */
#define FORMAT_PCM 0x01 /* the numbers of "Ahdmi Port AudioMode" are the same as those of "Adec Codec" */
#define FORMAT_MPEG 0x20 /* after it come DTS, which the chip can't decode, and "no sound" */
#define INPUT_KEY "o20n_input" /* from inputs/: HDMI port or 0, volume in hundredths of a dB below full or -1, soundbar's best format */
#define SOUNDBAR_STEREO 0
#define SOUNDBAR_AC3 1 /* Dolby Digital */
#define SOUNDBAR_EAC3 2 /* and Dolby Digital Plus */
#define OUTPUT_KEY "o20n_output" /* from tuning/: which of LOCAL play when Android says "speaker", dB the headphones are turned down */
#define OUTPUT_PROPERTY "persist.vendor.o20n.output"
#define LOCAL (SPEAKERS | OPTICAL | HEADPHONES)
#define HEADPHONES_DB 12 /* until somebody chooses */
#define DIGITAL_KEY "o20n_digital" /* from tuning/: what optical, ARC and eARC get of Dolby from HDMI devices */
#define DIGITAL_PROPERTY "persist.vendor.o20n.digital"
#define DIGITAL_AUTO 0 /* the best the soundbar knows, mixed with Android's sounds */
#define DIGITAL_PCM 1
#define DIGITAL_THROUGH 2 /* as it comes, whatever is connected */
#define DOLBY_KEY "o20n_hdmi_dolby" /* from tuning/: a bit for each HDMI port that may send Dolby, hdmi/service.cpp tells the devices */
#define DOLBY_PROPERTY "persist.vendor.o20n.hdmi_dolby"
#define SHAPE_KEY "o20n_shape" /* from tuning/, only passed on: a system app can't write vendor properties. hwcomposer/Shape.h checks it */
#define SHAPE_PROPERTY "persist.vendor.o20n.shape"
#define PICTURE_KEY "o20n_picture" /* the same, for hwcomposer/PictureTables.h */
#define PICTURE_PROPERTY "persist.vendor.o20n.picture"
#define PICTURE_DOLBY_KEY "o20n_picture_dolby"
#define PICTURE_DOLBY_PROPERTY "persist.vendor.o20n.picture_dolby"
#define INPUT_LOOK_NS 80000000LL /* after a change of the sample rate the driver says "no sound" for 140 ms */
#define TONE_KEY "o20n_tone" /* AudioManager.setParameters() from tuning/ */
#define TONE_PROPERTY "persist.vendor.o20n.tone"
#define MODE_KEY "o20n_sound_mode" /* from tuning/, see lgse.h */
#define MODE_PROPERTY "persist.vendor.o20n.sound_mode"
#define LGSE_PROPERTY "persist.vendor.o20n.lgsound" /* 0: without LG's sound modes */
#define VOLUME_KEY "o20n_volume" /* from tuning/, 0 to 100: Android leaves the volume of the TV's own outputs to the chip */
#define VOLUME_PROPERTY "vendor.o20n.volume" /* for a restart of the sound service */
#define VOLUME_START 10 /* webOS's */
#define CURVE_KEY "o20n_volume_control" /* from tuning/, webOS's name of it: low, medium or high, for the speakers */
#define CURVE_PROPERTY "persist.vendor.o20n.volume_control"

struct o20n_input {
    int port, volume, soundbar; /* wanted */
    int on; /* the port that plays, 0: none */
    int format, set_volume, set_soundbar, set_digital;
    int64_t look_at;
    struct mixer* mixer; /* open as long as a port is wanted */
};

struct o20n_audio {
    struct audio_hw_device device;
    pthread_mutex_t lock;
    audio_devices_t wanted;
    audio_devices_t connected; /* AUDIO_DEVICE_NONE until the first sound */
    int output; /* the chip's bits of it, 0: none */
    int local; /* of LOCAL */
    int headphones_db; /* below full */
    int digital;
    struct o20n_out* out;
    struct o20n_input input;
    pthread_mutex_t tone_lock; /* not the big one: a write holds that until there is room */
    struct tone_settings tone;
    struct lgse_mode mode; /* wanted, tone_lock too */
    bool engine; /* tone_lock too: only the speakers play, LG's sound engine does the auto volume and its equalizer */
    bool lgse; /* switched on */
    struct lgse_tables tables;
    int wakes; /* real standbys, see out_start() */
    bool loaded; /* the chip has the tables of "now" */
    uint8_t now[LGSE_CONTROLS][LGSE_BLOCK];
    int volume; /* 0 to 100 */
    int curve; /* enum lgse_curve */
};

struct o20n_out {
    struct audio_stream_out stream;
    struct o20n_audio* dev;
    struct pcm* pcm; /* NULL in standby */
    int64_t retry_at;
    int64_t silent_until; /* without a sound device: when the last sound would have ended */
    uint64_t written; /* frames, survives standby */
    struct tone tone;
    int16_t toned[PERIOD * 2];
};

static int64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000000LL + t.tv_nsec;
}

static int set_control(struct mixer_ctl* ctl, const char* name, const void* values, size_t count) {
    if (mixer_ctl_set_array(ctl, values, count) >= 0) return 0;
    /* still open from before the sound service was restarted */
    if (errno == EALREADY) return 0;
    int err = errno ? -errno : -EIO;
    ALOGE("control \"%s\": %s", name, strerror(-err));
    return err;
}

static int set(struct mixer* mixer, const char* name, const void* values, size_t count) {
    struct mixer_ctl* ctl = mixer_get_ctl_by_name(mixer, name);
    if (ctl) return set_control(ctl, name, values, count);
    ALOGE("no control \"%s\"", name);
    return -ENODEV;
}
#define SET(name, ...) (ret = ret ? ret : set(mixer, name, (const long[]){__VA_ARGS__}, sizeof((const long[]){__VA_ARGS__}) / sizeof(long)))

/* value: which one of the control's numbers */
static int get(struct mixer* mixer, const char* name, unsigned int value) {
    struct mixer_ctl* ctl = mixer_get_ctl_by_name(mixer, name);
    return ctl ? mixer_ctl_get_value(ctl, value) : -ENODEV;
}

static int output_of(const struct o20n_audio* dev, audio_devices_t device) {
    if (device == AUDIO_DEVICE_OUT_HDMI_ARC || device == AUDIO_DEVICE_OUT_HDMI_EARC) return ARC;
    return dev->local;
}

/* Optical, ARC and eARC: stereo, or Dolby from the decoder. webOS sends 7 and 12 for "Pass Through". */
static int digital_format(struct mixer* mixer, int output, int digital, int soundbar) {
    int ret = 0, optical = 1, arc = 1;
    if (digital == DIGITAL_AUTO) {
        optical = 2; /* nobody can ask what is connected there: Dolby Digital, like webOS */
        arc = soundbar == SOUNDBAR_EAC3 ? 4 : soundbar == SOUNDBAR_AC3 ? 2 : 1;
    } else if (digital == DIGITAL_THROUGH) {
        optical = 7;
        arc = soundbar == SOUNDBAR_EAC3 ? 14 : 12;
    }
    if (!(output & OPTICAL)) optical = 1;
    if (!(output & ARC)) arc = 1;
    if (optical != 1 || arc != 1) SET("Sndout MainAudio Output", FROM_DECODER, DECODER);
    SET("Sndout Spdif OutputType", optical, arc);
    /* the first number: 0 does the same as ARC, 2 takes the others, which are PCM and everything mixed */
    SET("Sndout EARC Outputtype", arc == 1 ? 2 : 0, 1, 0, 0, 1);
    return ret;
}

/* the same control for each of the outputs */
static int each(struct mixer* mixer, const char* name, int outputs, int input, int port) {
    int ret = 0, first = 0;
    for (int o = 1; o <= ARC; o <<= 1) {
        if (!(outputs & o)) continue;
        ret = 0;
        SET(name, o, input, port);
        if (!first) first = ret;
    }
    return first;
}

/* The volume of the TV's own outputs. The speakers get it in the sound engine, after everything else, like in webOS. */
static int own_volume(struct o20n_audio* dev, struct mixer* mixer, int outputs) {
    uint32_t gain = lgse_gain(&dev->tables, LGSE_MEDIUM, dev->volume);
    const uint32_t speakers[2] = {lgse_gain(&dev->tables, dev->curve, dev->volume), dev->volume};
    double part = gain ? pow(10, lgse_db(gain) / 20) : 0;
    int ret = 0;
    if (outputs & SPEAKERS) ret = set(mixer, "LGSE Var Fn009", speakers, sizeof(speakers));
    if (outputs & OPTICAL) SET("Gain Output", OPTICAL, lround(GAIN_0DB * part));
    if (outputs & HEADPHONES) SET("Gain Output", HEADPHONES, lround(GAIN_0DB * part * pow(10, dev->headphones_db / -20.0)));
    return ret;
}

static void input_stop(struct mixer* mixer, int output) {
    int ret = 0;
    if (output & (ARC | OPTICAL)) {
        digital_format(mixer, output, DIGITAL_PCM, SOUNDBAR_STEREO);
        SET("Sndout MainAudio Output", FROM_PCM, DEVICE), ret = 0;
    }
    /* each one, whatever the one before it said */
    SET("Mute Input", FROM_DECODER, DECODER, 1), ret = 0;
    each(mixer, "Sndout Disconnect", output, FROM_DECODER, DECODER);
    SET("Adec Stop", DECODER), ret = 0;
    SET("Adec Disconnect", DECODER), ret = 0;
    SET("Adec Close", DECODER);
}

static int input_volume(struct mixer* mixer, int volume) {
    int ret = 0;
    if (volume >= 0) SET("Gain Input", FROM_DECODER, DECODER, lround(GAIN_0DB * pow(10, volume / -2000.0)));
    SET("Mute Input", FROM_DECODER, DECODER, volume < 0);
    return ret;
}

static int input_start(struct mixer* mixer, int port, int format, int volume, int output, int digital, int soundbar) {
    int ret = 0;
    SET("Adec Open", DECODER);
    if (ret) return ret;
    SET("Adec Connect", DECODER, DECODER_HDMI(chip_port(port)));
    SET("Adec Codec", DECODER, format);
    /* the volume first: nothing may be loud for a moment */
    if (!ret) ret = input_volume(mixer, volume);
    if (!ret) ret = each(mixer, "Sndout Connect", output, FROM_DECODER, DECODER);
    if (!ret && output & (ARC | OPTICAL) && format != FORMAT_PCM) ret = digital_format(mixer, output, digital, soundbar);
    SET("Adec Start", DECODER);
    if (ret) input_stop(mixer, output);
    return ret;
}

static void input_off(struct o20n_audio* dev) {
    struct o20n_input* in = &dev->input;
    if (in->on && in->mixer) {
        input_stop(in->mixer, dev->output);
        ALOGI("HDMI %d: sound off", in->on);
    }
    in->on = 0;
}

/* Follows what the app wants and what the device at the plug sends. Only while Android's own sound runs. */
static void input_look(struct o20n_audio* dev) {
    struct o20n_input* in = &dev->input;
    char name[] = "Ahdmi Port0 AudioMode";
    int format;
    bool good;

    if (!in->port) {
        input_off(dev);
        if (in->mixer) mixer_close(in->mixer);
        in->mixer = NULL;
        return;
    }
    if (now_ns() < in->look_at) return;
    in->look_at = now_ns() + INPUT_LOOK_NS;
    if (!in->mixer) in->mixer = mixer_open(CARD);
    if (!in->mixer) return;
    name[10] = '0' + chip_port(in->port) - 1;
    format = get(in->mixer, name, 0);
    good = format >= FORMAT_PCM && format <= FORMAT_MPEG;
    if (in->on && (in->on != in->port || in->format != format || in->set_soundbar != in->soundbar || in->set_digital != dev->digital)) input_off(dev);
    if (!in->on && good) {
        if (input_start(in->mixer, in->port, format, in->volume, dev->output, dev->digital, in->soundbar)) {
            in->look_at = now_ns() + RETRY_SECONDS * 1000000000LL;
            return;
        }
        in->on = in->port;
        in->format = format;
        in->set_soundbar = in->soundbar;
        in->set_digital = dev->digital;
        in->set_volume = in->volume;
        ALOGI("HDMI %d: sound on, format 0x%x", in->on, format);
    }
    if (in->on && in->set_volume != in->volume && !input_volume(in->mixer, in->volume)) in->set_volume = in->volume;
}

/* the nth control of that name */
static struct mixer_ctl* control(struct mixer* mixer, const char* name, int n) {
    for (unsigned int i = 0; i < mixer_get_num_ctls(mixer); i++) {
        struct mixer_ctl* ctl = mixer_get_ctl(mixer, i);
        if (ctl && !strcmp(mixer_ctl_get_name(ctl), name) && !n--) return ctl;
    }
    return NULL;
}

/* LG's tables for the mode, only what the chip doesn't have yet. Nothing is sent unless every table has its control in the
 * right size. */
static int lgse_load(struct o20n_audio* dev, struct mixer* mixer, const struct lgse_mode* mode) {
    const struct lgse_tables* t = &dev->tables;
    struct mixer_ctl* ctl[LGSE_CONTROLS];
    uint8_t value[LGSE_BLOCK];
    int ret = 0, sent = 0;

    for (int i = 0; i < t->controls; i++) {
        ctl[i] = control(mixer, t->control[i].name, t->control[i].block);
        if (ctl[i] && mixer_ctl_get_num_values(ctl[i]) == t->control[i].values) continue;
        ALOGE("\"%s\" block %d doesn't fit", t->control[i].name, t->control[i].block);
        return -ENODEV;
    }
    for (int i = 0; i < t->controls && !ret; i++) {
        const struct lgse_control* c = &t->control[i];
        lgse_value(t, mode, i, value);
        if (dev->loaded && !memcmp(value, dev->now[i], lgse_size(c))) continue;
        if (c->is_int) {
            long numbers[LGSE_BLOCK / sizeof(int32_t)];
            for (int n = 0; n < c->values; n++) numbers[n] = ((int32_t*)value)[n];
            ret = set_control(ctl[i], c->name, numbers, c->values);
        } else {
            ret = set_control(ctl[i], c->name, value, c->values);
        }
        if (!ret) memcpy(dev->now[i], value, lgse_size(c));
        sent++;
    }
    dev->loaded = !ret;
    if (ret) ALOGE("LG's sound mode %s not loaded", mode->name);
    else if (sent) ALOGI("LG's sound mode %s, %d controls", mode->name, sent);
    return ret;
}

/* After the output or the mode changed; dev->output says what plays. If LG's tables fail, tone.h does what it can. */
static void sound_mode(struct o20n_audio* dev, struct mixer* mixer) {
    struct lgse_mode mode;

    pthread_mutex_lock(&dev->tone_lock);
    mode = dev->mode;
    pthread_mutex_unlock(&dev->tone_lock);
    if (dev->lgse && dev->output & SPEAKERS && lgse_load(dev, mixer, &mode)) dev->lgse = false; /* until the next start */
    pthread_mutex_lock(&dev->tone_lock);
    /* together with optical or headphones, which have no sound engine, tone.h does it for all */
    dev->engine = dev->lgse && dev->output == SPEAKERS;
    pthread_mutex_unlock(&dev->tone_lock);
}

/* The chip must be running, that is, the ALSA device has been opened. */
static int connect_output(struct o20n_audio* dev) {
    int output = output_of(dev, dev->wanted), ret = 0;
    struct mixer* mixer;

    if (dev->connected == dev->wanted && dev->output == output) return 0;
    input_off(dev); /* input_look() connects it to the new output */
    mixer = mixer_open(CARD);
    if (!mixer) {
        ALOGE("no mixer");
        return -ENODEV;
    }
    /* all of them: after a restart of the sound service another one may still be on */
    SET("Mute Output", SPEAKERS, 1);
    SET("Mute Output", OPTICAL, 1);
    SET("Mute Output", HEADPHONES, 1);
    SET("Mute Output", ARC, 1);
    /* the same for the sound of an HDMI input */
    if (dev->connected == AUDIO_DEVICE_NONE && get(mixer, "Adec Open", DECODER * 2 + 1) > 0) {
        input_stop(mixer, SPEAKERS);
        each(mixer, "Sndout Disconnect", ARC | OPTICAL | HEADPHONES, FROM_DECODER, DECODER);
    }
    int old = dev->output & ~output;
    if (old & ARC) SET("Sndout ARC OnOff", 0);
    if (old & OPTICAL) SET("Sndout Optic LightOnOff", 0);
    for (int o = 1; o <= ARC; o <<= 1) {
        if (!(old & o)) continue;
        SET("Sndout Disconnect", o, FROM_PCM, DEVICE);
        SET("Sndout Close", o);
    }
    dev->connected = AUDIO_DEVICE_NONE;
    dev->output = 0;
    SET("Gain Input", FROM_PCM, DEVICE, GAIN_0DB);
    for (int o = 1; o <= ARC; o <<= 1) {
        if (!(output & o)) continue;
        SET("Gain Output", o, o == HEADPHONES || o == OPTICAL ? 0 : GAIN_0DB);
        SET("Sndout Open", o);
        SET("Sndout Connect", o, FROM_PCM, DEVICE);
    }
    if (!ret && output & (ARC | OPTICAL)) ret = digital_format(mixer, output, DIGITAL_PCM, SOUNDBAR_STEREO);
    if (output & ARC) {
        SET("Sndout ARC OnOff", dev->wanted == AUDIO_DEVICE_OUT_HDMI_ARC); /* the wire of plain ARC */
        SET("Sndout EARC OnOff", dev->wanted == AUDIO_DEVICE_OUT_HDMI_EARC);
    }
    if (output & OPTICAL) SET("Sndout Optic LightOnOff", 1);
    if (!ret) {
        dev->output = output;
        sound_mode(dev, mixer);
        ret = own_volume(dev, mixer, output);
        dev->output = 0;
    }
    for (int o = 1; o <= ARC; o <<= 1)
        if (output & o) SET("Mute Output", o, 0);
    if (ret) {
        mixer_close(mixer);
        return ret;
    }

    dev->connected = dev->wanted;
    dev->output = output;
    mixer_close(mixer);
    ALOGI("connected to%s%s%s%s", output & SPEAKERS ? " the speakers" : "", output & OPTICAL ? " optical" : "",
          output & HEADPHONES ? " the headphones" : "",
          !(output & ARC) ? "" : dev->wanted == AUDIO_DEVICE_OUT_HDMI_EARC ? " eARC" : " ARC");
    if (output & SPEAKERS) property_set("vendor.o20n.sound", "ready");
    return 0;
}

static void out_stop(struct o20n_out* out) {
    input_off(out->dev);
    if (out->pcm) pcm_close(out->pcm);
    out->pcm = NULL;
}

static int out_start(struct o20n_out* out) {
    struct pcm_config config = {
        .channels = 2,
        .rate = RATE,
        .period_size = PERIOD,
        .period_count = PERIODS,
        .format = PCM_FORMAT_S16_LE,
        .start_threshold = PERIOD * 2,
    };
    int ret;

    if (now_ns() < out->retry_at) return -EAGAIN;
    tone_clear(&out->tone);
    out->pcm = pcm_open(CARD, DEVICE, PCM_OUT | PCM_MONOTONIC, &config);
    if (!out->pcm || !pcm_is_ready(out->pcm)) {
        ALOGE("can't open the sound device: %s", out->pcm ? pcm_get_error(out->pcm) : "no memory");
        ret = -ENODEV;
    } else {
        /* a real standby, the chip has forgotten everything. From hwcomposer */
        int wakes = property_get_int32("vendor.o20n.wakes", 0);
        if (wakes != out->dev->wakes) {
            out->dev->wakes = wakes;
            out->dev->connected = AUDIO_DEVICE_NONE;
            out->dev->loaded = false;
        }
        ret = connect_output(out->dev);
    }
    if (ret) {
        out_stop(out);
        out->retry_at = now_ns() + RETRY_SECONDS * 1000000000LL;
    }
    return ret;
}

/* The sound settings, then to the chip */
static int out_play(struct o20n_out* out, const int16_t* sound, size_t frames) {
    struct tone_settings wanted;

    pthread_mutex_lock(&out->dev->tone_lock);
    wanted = out->dev->tone;
    if (out->dev->engine) {
        bool eq = false;
        for (int i = 0; i < LGSE_BANDS; i++) eq |= out->dev->mode.eq[i] != 0;
        if (eq) memset(wanted.db, 0, sizeof(wanted.db));
        wanted.night = 0;
    }
    pthread_mutex_unlock(&out->dev->tone_lock);
    if (memcmp(&wanted, &out->tone.now, sizeof(wanted))) tone_set(&out->tone, &wanted);
    while (frames) {
        size_t n = frames < PERIOD ? frames : PERIOD;
        tone_run(&out->tone, sound, out->toned, n);
        if (pcm_write(out->pcm, out->toned, n * 4)) return -EIO;
        sound += n * 2;
        frames -= n;
    }
    return 0;
}

/* Takes as long as the sound would, also over many calls: the time between them counts too */
static void out_pretend(struct o20n_out* out, size_t frames) {
    int64_t now = now_ns();
    struct timespec t;

    if (out->silent_until < now - 200000000LL) out->silent_until = now;
    out->silent_until += frames * 1000000000LL / RATE;
    t.tv_sec = out->silent_until / 1000000000LL;
    t.tv_nsec = out->silent_until % 1000000000LL;
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) == EINTR) {}
}

static ssize_t out_write(struct audio_stream_out* stream, const void* buffer, size_t bytes) {
    struct o20n_out* out = (struct o20n_out*)stream;
    size_t frames = bytes / audio_stream_out_frame_size(stream);
    int ret = 0;

    pthread_mutex_lock(&out->dev->lock);
    if (!out->pcm) ret = out_start(out);
    if (!ret && out_play(out, buffer, frames)) {
        ALOGE("write: %s", pcm_get_error(out->pcm));
        out_stop(out);
        ret = -EIO;
    }
    if (!ret) input_look(out->dev);
    out->written += frames;
    pthread_mutex_unlock(&out->dev->lock);
    /* no sound, but Android's clock has to go on: videos follow it */
    if (ret) out_pretend(out, frames);
    return bytes;
}

static int out_standby(struct audio_stream* stream) {
    struct o20n_out* out = (struct o20n_out*)stream;
    pthread_mutex_lock(&out->dev->lock);
    out_stop(out);
    pthread_mutex_unlock(&out->dev->lock);
    return 0;
}

static int out_get_presentation_position(const struct audio_stream_out* stream, uint64_t* frames, struct timespec* timestamp) {
    struct o20n_out* out = (struct o20n_out*)stream;
    unsigned int avail;
    int ret = -ENODATA;

    pthread_mutex_lock(&out->dev->lock);
    if (out->pcm && !pcm_get_htimestamp(out->pcm, &avail, timestamp)) {
        unsigned int size = pcm_get_buffer_size(out->pcm), waiting = avail < size ? size - avail : 0;
        if (out->written >= waiting) {
            *frames = out->written - waiting;
            ret = 0;
        }
    }
    pthread_mutex_unlock(&out->dev->lock);
    return ret;
}

static int out_get_render_position(const struct audio_stream_out* stream, uint32_t* frames) {
    struct timespec t;
    uint64_t position;
    int ret = out_get_presentation_position(stream, &position, &t);
    *frames = ret ? 0 : (uint32_t)position;
    return ret;
}

static uint32_t out_get_sample_rate(const struct audio_stream* stream) { return RATE; }
static int out_set_sample_rate(struct audio_stream* stream, uint32_t rate) { return rate == RATE ? 0 : -ENOSYS; }
static size_t out_get_buffer_size(const struct audio_stream* stream) {
    return PERIOD * audio_stream_out_frame_size((const struct audio_stream_out*)stream);
}
static audio_channel_mask_t out_get_channels(const struct audio_stream* stream) { return AUDIO_CHANNEL_OUT_STEREO; }
static audio_format_t out_get_format(const struct audio_stream* stream) { return AUDIO_FORMAT_PCM_16_BIT; }
static int out_set_format(struct audio_stream* stream, audio_format_t format) {
    return format == AUDIO_FORMAT_PCM_16_BIT ? 0 : -ENOSYS;
}
static int out_dump(const struct audio_stream* stream, int fd) { return 0; }
/* Android moves the sound to another output */
static void out_route(struct o20n_out* out, audio_devices_t device) {
    out->dev->wanted = device;
    /* in standby the next sound does it; after an error the sound tries again by itself */
    if (out->pcm && connect_output(out->dev)) {
        out_stop(out);
        out->retry_at = now_ns() + RETRY_SECONDS * 1000000000LL;
    }
}
static int out_set_parameters(struct audio_stream* stream, const char* kvpairs) {
    struct o20n_out* out = (struct o20n_out*)stream;
    struct str_parms* parms = str_parms_create_str(kvpairs);
    int device;

    if (!parms) return -ENOMEM;
    if (str_parms_get_int(parms, AUDIO_PARAMETER_STREAM_ROUTING, &device) >= 0 && device) {
        pthread_mutex_lock(&out->dev->lock);
        out_route(out, (audio_devices_t)device);
        pthread_mutex_unlock(&out->dev->lock);
    }
    str_parms_destroy(parms);
    return 0;
}
static char* out_get_parameters(const struct audio_stream* stream, const char* keys) { return strdup(""); }
static int out_effect(const struct audio_stream* stream, effect_handle_t effect) { return 0; }
static uint32_t out_get_latency(const struct audio_stream_out* stream) { return PERIOD * PERIODS * 1000 / RATE; }
/* Android does the volume itself */
static int out_set_volume(struct audio_stream_out* stream, float left, float right) { return -ENOSYS; }
static int out_get_next_write_timestamp(const struct audio_stream_out* stream, int64_t* timestamp) { return -EINVAL; }

static int adev_open_output_stream(struct audio_hw_device* device, audio_io_handle_t handle, audio_devices_t devices,
                                   audio_output_flags_t flags, struct audio_config* config, struct audio_stream_out** stream_out,
                                   const char* address) {
    struct o20n_audio* dev = (struct o20n_audio*)device;
    struct o20n_out* out;
    int ret = 0;

    *stream_out = NULL;
    if ((config->sample_rate && config->sample_rate != RATE) ||
        (config->channel_mask != AUDIO_CHANNEL_NONE && config->channel_mask != AUDIO_CHANNEL_OUT_STEREO) ||
        (config->format != AUDIO_FORMAT_DEFAULT && config->format != AUDIO_FORMAT_PCM_16_BIT))
        ret = -EINVAL;
    /* also the answer to a wrong request: Android tries again with these */
    config->sample_rate = RATE;
    config->channel_mask = AUDIO_CHANNEL_OUT_STEREO;
    config->format = AUDIO_FORMAT_PCM_16_BIT;
    if (ret) return ret;

    out = calloc(1, sizeof(*out));
    if (!out) return -ENOMEM;
    out->dev = dev;
    out->stream.common.get_sample_rate = out_get_sample_rate;
    out->stream.common.set_sample_rate = out_set_sample_rate;
    out->stream.common.get_buffer_size = out_get_buffer_size;
    out->stream.common.get_channels = out_get_channels;
    out->stream.common.get_format = out_get_format;
    out->stream.common.set_format = out_set_format;
    out->stream.common.standby = out_standby;
    out->stream.common.dump = out_dump;
    out->stream.common.set_parameters = out_set_parameters;
    out->stream.common.get_parameters = out_get_parameters;
    out->stream.common.add_audio_effect = out_effect;
    out->stream.common.remove_audio_effect = out_effect;
    out->stream.get_latency = out_get_latency;
    out->stream.set_volume = out_set_volume;
    out->stream.write = out_write;
    out->stream.get_render_position = out_get_render_position;
    out->stream.get_next_write_timestamp = out_get_next_write_timestamp;
    out->stream.get_presentation_position = out_get_presentation_position;

    pthread_mutex_lock(&dev->lock);
    if (dev->out) ret = -EBUSY;
    else {
        dev->out = out;
        dev->wanted = devices;
    }
    pthread_mutex_unlock(&dev->lock);
    if (ret) {
        free(out);
        return ret;
    }
    *stream_out = &out->stream;
    return 0;
}

static void adev_close_output_stream(struct audio_hw_device* device, struct audio_stream_out* stream) {
    struct o20n_audio* dev = (struct o20n_audio*)device;
    out_standby(&stream->common);
    pthread_mutex_lock(&dev->lock);
    dev->out = NULL;
    pthread_mutex_unlock(&dev->lock);
    free(stream);
}

static int adev_init_check(const struct audio_hw_device* device) { return 0; }
static int adev_set_voice_volume(struct audio_hw_device* device, float volume) { return -ENOSYS; }
static int adev_set_master_volume(struct audio_hw_device* device, float volume) { return -ENOSYS; }
static int adev_get_master_volume(struct audio_hw_device* device, float* volume) { return -ENOSYS; }
static int adev_set_master_mute(struct audio_hw_device* device, bool muted) { return -ENOSYS; }
static int adev_get_master_mute(struct audio_hw_device* device, bool* muted) { return -ENOSYS; }
static int adev_set_mode(struct audio_hw_device* device, audio_mode_t mode) { return 0; }
static int adev_set_mic_mute(struct audio_hw_device* device, bool state) { return -ENOSYS; }
static int adev_get_mic_mute(const struct audio_hw_device* device, bool* state) { return -ENOSYS; }
/* "outputs,dB" */
static bool output_parse(const char* text, int* local, int* db) {
    int l, d;
    char end;
    if (sscanf(text, "%d,%d%c", &l, &d, &end) != 2 || l <= 0 || l & ~LOCAL || d < 0 || d > 60) return false;
    *local = l;
    *db = d;
    return true;
}
static bool number_parse(const char* text, int max, int* n) {
    int i;
    char end;
    if (sscanf(text, "%d%c", &i, &end) != 1 || i < 0 || i > max) return false;
    *n = i;
    return true;
}

/* another output or volume of the headphones, at once if something plays */
static void output_changed(struct o20n_audio* dev, int old_db) {
    struct o20n_out* out = dev->out;
    if (!out || !out->pcm) return;
    if (dev->output & HEADPHONES && dev->headphones_db != old_db) {
        struct mixer* mixer = mixer_open(CARD);
        if (mixer) {
            own_volume(dev, mixer, HEADPHONES);
            mixer_close(mixer);
        }
    }
    if (connect_output(dev)) {
        out_stop(out);
        out->retry_at = now_ns() + RETRY_SECONDS * 1000000000LL;
    }
}

/* at once if something plays */
static void volume_changed(struct o20n_audio* dev) {
    struct mixer* mixer;
    if (!dev->out || !dev->out->pcm || !dev->output || !(mixer = mixer_open(CARD))) return;
    own_volume(dev, mixer, dev->output);
    mixer_close(mixer);
}

/* For the next start. Android sends every setting again when it starts, and writing one waits for the USB stick: once
 * that took more than 5 s, and Android ended the sound service. So only what is new is written. */
static void remember(const char* property, const char* text) {
    char now[PROPERTY_VALUE_MAX];
    property_get(property, now, "");
    if (strcmp(now, text)) property_set(property, text);
}

static int adev_set_parameters(struct audio_hw_device* device, const char* kvpairs) {
    struct o20n_audio* dev = (struct o20n_audio*)device;
    struct str_parms* parms = str_parms_create_str(kvpairs);
    struct tone_settings tone;
    char text[PROPERTY_VALUE_MAX], end;
    int ret = 0, port, volume, soundbar, n;

    if (!parms) return -ENOMEM;
    if (str_parms_get_str(parms, TONE_KEY, text, sizeof(text)) >= 0) {
        if (tone_parse(text, &tone)) {
            pthread_mutex_lock(&dev->tone_lock);
            dev->tone = tone;
            pthread_mutex_unlock(&dev->tone_lock);
            remember(TONE_PROPERTY, text); /* for the next start */
        } else {
            ALOGE("wrong sound settings \"%s\"", text);
            ret = -EINVAL;
        }
    }
    if (str_parms_get_str(parms, MODE_KEY, text, sizeof(text)) >= 0) {
        struct lgse_mode mode;
        if (lgse_parse_mode(text, &mode)) {
            pthread_mutex_lock(&dev->lock);
            pthread_mutex_lock(&dev->tone_lock);
            dev->mode = mode;
            pthread_mutex_unlock(&dev->tone_lock);
            if (dev->out && dev->out->pcm && dev->output) {
                struct mixer* mixer = mixer_open(CARD);
                if (mixer) {
                    bool speakers = dev->lgse && dev->output & SPEAKERS;
                    if (speakers) set(mixer, "Mute Output", (const long[]){SPEAKERS, 1}, 2);
                    sound_mode(dev, mixer);
                    if (speakers) set(mixer, "Mute Output", (const long[]){SPEAKERS, 0}, 2);
                    mixer_close(mixer);
                }
            }
            pthread_mutex_unlock(&dev->lock);
            remember(MODE_PROPERTY, text);
        } else {
            ALOGE("wrong sound mode \"%s\"", text);
            ret = -EINVAL;
        }
    }
    if (str_parms_get_str(parms, CURVE_KEY, text, sizeof(text)) >= 0) {
        if (lgse_parse_curve(text, &n)) {
            pthread_mutex_lock(&dev->lock);
            if (n != dev->curve) {
                dev->curve = n;
                volume_changed(dev);
            }
            pthread_mutex_unlock(&dev->lock);
            remember(CURVE_PROPERTY, text);
        } else {
            ALOGE("wrong volume control \"%s\"", text);
            ret = -EINVAL;
        }
    }
    if (str_parms_get_str(parms, VOLUME_KEY, text, sizeof(text)) >= 0) {
        if (number_parse(text, LGSE_VOLUME_MAX, &n)) {
            pthread_mutex_lock(&dev->lock);
            dev->volume = n;
            volume_changed(dev);
            pthread_mutex_unlock(&dev->lock);
            remember(VOLUME_PROPERTY, text);
        } else {
            ret = -EINVAL;
        }
    }
    if (str_parms_get_str(parms, INPUT_KEY, text, sizeof(text)) >= 0) {
        if (sscanf(text, "%d,%d,%d%c", &port, &volume, &soundbar, &end) == 3 && port >= 0 && port <= 4 && volume >= -1 &&
            volume <= 9600 && soundbar >= SOUNDBAR_STEREO && soundbar <= SOUNDBAR_EAC3) {
            pthread_mutex_lock(&dev->lock);
            dev->input.port = port;
            dev->input.volume = volume;
            dev->input.soundbar = soundbar;
            dev->input.look_at = 0;
            if (dev->out && dev->out->pcm) input_look(dev);
            pthread_mutex_unlock(&dev->lock);
        } else {
            ALOGE("wrong input \"%s\"", text);
            ret = -EINVAL;
        }
    }
    if (str_parms_get_str(parms, OUTPUT_KEY, text, sizeof(text)) >= 0) {
        pthread_mutex_lock(&dev->lock);
        n = dev->headphones_db;
        if (output_parse(text, &dev->local, &dev->headphones_db)) {
            output_changed(dev, n);
            remember(OUTPUT_PROPERTY, text);
        } else {
            ret = -EINVAL;
        }
        pthread_mutex_unlock(&dev->lock);
    }
    if (str_parms_get_str(parms, DIGITAL_KEY, text, sizeof(text)) >= 0) {
        if (number_parse(text, DIGITAL_THROUGH, &n)) {
            pthread_mutex_lock(&dev->lock);
            dev->digital = n; /* input_look() sees it */
            pthread_mutex_unlock(&dev->lock);
            remember(DIGITAL_PROPERTY, text);
        } else {
            ret = -EINVAL;
        }
    }
    if (str_parms_get_str(parms, DOLBY_KEY, text, sizeof(text)) >= 0) {
        if (number_parse(text, 15, &n)) remember(DOLBY_PROPERTY, text);
        else ret = -EINVAL;
    }
    if (str_parms_get_str(parms, SHAPE_KEY, text, sizeof(text)) >= 0) {
        if (text[strspn(text, "abcdefghijklmnopqrstuvwxyz0123456789,-")]) ret = -EINVAL;
        else remember(SHAPE_PROPERTY, text);
    }
    if (str_parms_get_str(parms, PICTURE_KEY, text, sizeof(text)) >= 0) {
        if (text[strspn(text, "0123456789,-")]) ret = -EINVAL;
        else remember(PICTURE_PROPERTY, text);
    }
    if (str_parms_get_str(parms, PICTURE_DOLBY_KEY, text, sizeof(text)) >= 0) {
        if (text[strspn(text, "0123456789,-")]) ret = -EINVAL;
        else remember(PICTURE_DOLBY_PROPERTY, text);
    }
    str_parms_destroy(parms);
    return ret;
}
static char* adev_get_parameters(const struct audio_hw_device* device, const char* keys) { return strdup(""); }
static int adev_dump(const audio_hw_device_t* device, int fd) { return 0; }

/* no microphone yet */
static size_t adev_get_input_buffer_size(const struct audio_hw_device* device, const struct audio_config* config) { return 0; }
static int adev_open_input_stream(struct audio_hw_device* device, audio_io_handle_t handle, audio_devices_t devices,
                                  struct audio_config* config, struct audio_stream_in** stream_in, audio_input_flags_t flags,
                                  const char* address, audio_source_t source) {
    *stream_in = NULL;
    return -ENODEV;
}
static void adev_close_input_stream(struct audio_hw_device* device, struct audio_stream_in* stream) {}

static int adev_close(hw_device_t* device) {
    pthread_mutex_destroy(&((struct o20n_audio*)device)->lock);
    pthread_mutex_destroy(&((struct o20n_audio*)device)->tone_lock);
    free(((struct o20n_audio*)device)->tables.file);
    free(device);
    return 0;
}

/* Newer Android moves the sound with these. Without them it refuses eARC: its number has more than one bit */
static int adev_create_audio_patch(struct audio_hw_device* device, unsigned int num_sources, const struct audio_port_config* sources,
                                   unsigned int num_sinks, const struct audio_port_config* sinks, audio_patch_handle_t* handle) {
    struct o20n_audio* dev = (struct o20n_audio*)device;
    audio_devices_t to = AUDIO_DEVICE_NONE;

    if (!sources || !sinks || !handle || num_sources != 1 || !num_sinks || sources[0].type != AUDIO_PORT_TYPE_MIX) return -EINVAL;
    for (unsigned int i = 0; i < num_sinks; i++) {
        if (sinks[i].type != AUDIO_PORT_TYPE_DEVICE) return -EINVAL;
        /* a soundbar wins, output_of() can't do it together with the TV's own outputs */
        if (to != AUDIO_DEVICE_OUT_HDMI_ARC && to != AUDIO_DEVICE_OUT_HDMI_EARC) to = sinks[i].ext.device.type;
    }
    if (to == AUDIO_DEVICE_NONE) return -EINVAL;
    pthread_mutex_lock(&dev->lock);
    if (dev->out) out_route(dev->out, to);
    pthread_mutex_unlock(&dev->lock);
    if (*handle == AUDIO_PATCH_HANDLE_NONE) *handle = 1; /* there is only this one sound */
    return 0;
}
static int adev_release_audio_patch(struct audio_hw_device* device, audio_patch_handle_t handle) { return 0; }
static int adev_get_audio_port(struct audio_hw_device* device, struct audio_port* port) { return -ENOSYS; }
static int adev_set_audio_port_config(struct audio_hw_device* device, const struct audio_port_config* config) { return -ENOSYS; }

static int adev_open(const hw_module_t* module, const char* name, hw_device_t** device) {
    struct o20n_audio* dev;
    char tone[PROPERTY_VALUE_MAX];

    if (strcmp(name, AUDIO_HARDWARE_INTERFACE)) return -EINVAL;
    dev = calloc(1, sizeof(*dev));
    if (!dev) return -ENOMEM;
    pthread_mutex_init(&dev->lock, NULL);
    pthread_mutex_init(&dev->tone_lock, NULL);
    if (property_get(TONE_PROPERTY, tone, "") > 0) tone_parse(tone, &dev->tone);
    if (property_get(MODE_PROPERTY, tone, "") <= 0 || !lgse_parse_mode(tone, &dev->mode)) strcpy(dev->mode.name, "standard");
    dev->lgse = lgse_read(LGSE_FILE, &dev->tables) && property_get_bool(LGSE_PROPERTY, true);
    if (!dev->tables.file) ALOGW("no " LGSE_FILE);
    dev->curve = LGSE_MEDIUM;
    if (property_get(CURVE_PROPERTY, tone, "") > 0) lgse_parse_curve(tone, &dev->curve);
    dev->volume = VOLUME_START;
    if (property_get(VOLUME_PROPERTY, tone, "") > 0) number_parse(tone, LGSE_VOLUME_MAX, &dev->volume);
    dev->local = SPEAKERS;
    dev->headphones_db = HEADPHONES_DB;
    if (property_get(OUTPUT_PROPERTY, tone, "") > 0) output_parse(tone, &dev->local, &dev->headphones_db);
    if (property_get(DIGITAL_PROPERTY, tone, "") > 0) number_parse(tone, DIGITAL_THROUGH, &dev->digital);
    dev->device.common.tag = HARDWARE_DEVICE_TAG;
    dev->device.common.version = AUDIO_DEVICE_API_VERSION_3_0;
    dev->device.common.module = (struct hw_module_t*)module;
    dev->device.common.close = adev_close;
    dev->device.init_check = adev_init_check;
    dev->device.set_voice_volume = adev_set_voice_volume;
    dev->device.set_master_volume = adev_set_master_volume;
    dev->device.get_master_volume = adev_get_master_volume;
    dev->device.set_master_mute = adev_set_master_mute;
    dev->device.get_master_mute = adev_get_master_mute;
    dev->device.set_mode = adev_set_mode;
    dev->device.set_mic_mute = adev_set_mic_mute;
    dev->device.get_mic_mute = adev_get_mic_mute;
    dev->device.set_parameters = adev_set_parameters;
    dev->device.get_parameters = adev_get_parameters;
    dev->device.get_input_buffer_size = adev_get_input_buffer_size;
    dev->device.open_output_stream = adev_open_output_stream;
    dev->device.close_output_stream = adev_close_output_stream;
    dev->device.open_input_stream = adev_open_input_stream;
    dev->device.close_input_stream = adev_close_input_stream;
    dev->device.dump = adev_dump;
    dev->device.create_audio_patch = adev_create_audio_patch;
    dev->device.release_audio_patch = adev_release_audio_patch;
    dev->device.get_audio_port = adev_get_audio_port;
    dev->device.set_audio_port_config = adev_set_audio_port_config;
    *device = &dev->device.common;
    return 0;
}

static struct hw_module_methods_t methods = {.open = adev_open};

struct audio_module HAL_MODULE_INFO_SYM = {
    .common = {
        .tag = HARDWARE_MODULE_TAG,
        .module_api_version = AUDIO_MODULE_API_VERSION_0_1,
        .hal_api_version = HARDWARE_HAL_API_VERSION,
        .id = AUDIO_HARDWARE_MODULE_ID,
        .name = "LG o20n audio",
        .author = "o20n",
        .methods = &methods,
    },
};
