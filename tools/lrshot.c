/*
 * lrshot.c -- headless libretro front end: loads a libretro core (Genesis Plus GX), runs a cartridge for a number of
 * frames with the pad input of a script (option -i) and, for each chosen frame, writes the screen as binary PPM, the
 * SVP DRAM and the 68000 work RAM.  Project svp-starship, Mike Wolak, EPROM Foundry Inc.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * With an SVP cartridge the core's global svp_t (core/cart_hw/svp/svp.h: iram_rom[0x20000], dram[0x20000], host-order
 * 16-bit words) is read through dlsym("svp"), and PREFIX_NNNN.dram receives the 128 KB DRAM as big-endian words.
 * PREFIX_NNNN.ram receives the 64 KB 68000 work RAM as retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM) holds it
 * (host-order 16-bit words in Genesis Plus GX).
 *
 * Input script (-i): comma-separated entries FIRST-LAST:KEYS, frames FIRST..LAST (counted from 1) with the keys of
 * KEYS held on pad 1: U D L R (D-pad), A B C, S (Start).  Audio (-a): the samples of the run as a 16-bit stereo WAV
 * file at the core's sample rate (retro_get_system_av_info).
 * Pixel formats: RETRO_PIXEL_FORMAT_RGB565 and XRGB8888 (the core selects one through the environment call).
 * Core options: none are set; the core's defaults apply.
 */
#define _POSIX_C_SOURCE 200809L
#include <dlfcn.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "libretro.h"
#include "cli.h"

static unsigned pixfmt = RETRO_PIXEL_FORMAT_0RGB1555;
static const void *last_fb; static unsigned last_w, last_h; static size_t last_pitch;
static uint8_t *copy; static size_t copy_sz;

static void log_cb(enum retro_log_level l, const char *fmt, ...)
{
    va_list ap; if (l < RETRO_LOG_WARN) return;
    va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap);
}

static bool env_cb(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: pixfmt = *(const unsigned *)data; return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)data = "."; return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)data)->log = log_cb; return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
    default: return false;
    }
}

static void video_cb(const void *d, unsigned w, unsigned h, size_t pitch)
{
    if (!d) return;
    if (copy_sz < pitch * h) { copy_sz = pitch * h; copy = realloc(copy, copy_sz); }
    memcpy(copy, d, pitch * h);
    last_fb = copy; last_w = w; last_h = h; last_pitch = pitch;
}
static FILE *wav; static uint32_t wav_frames;
static void audio_cb(int16_t l, int16_t r) { int16_t s[2] = { l, r }; if (wav) { fwrite(s, 2, 2, wav); wav_frames++; } }
static size_t audio_batch_cb(const int16_t *d, size_t n) { if (wav) { fwrite(d, 4, n, wav); wav_frames += (uint32_t)n; } return n; }
static void poll_cb(void) {}
static const char *script; static long cur_frame;
/* 1 when key id (RETRO_DEVICE_ID_JOYPAD_*) is held on pad 1 in the current frame by the script */
static int16_t input_cb(unsigned p, unsigned d, unsigned i, unsigned id)
{
    const char *s = script; (void)i;
    if (!s || p != 0 || d != RETRO_DEVICE_JOYPAD) return 0;
    while (*s) {
        char *e; long a = strtol(s, &e, 10), b = a; const char *k;
        if (*e == '-') b = strtol(e + 1, &e, 10);
        if (*e != ':') return 0;
        for (k = e + 1; *k && *k != ','; k++)
            if (cur_frame >= a && cur_frame <= b) {
                unsigned want = *k == 'U' ? RETRO_DEVICE_ID_JOYPAD_UP : *k == 'D' ? RETRO_DEVICE_ID_JOYPAD_DOWN :
                                *k == 'L' ? RETRO_DEVICE_ID_JOYPAD_LEFT : *k == 'R' ? RETRO_DEVICE_ID_JOYPAD_RIGHT :
                                *k == 'A' ? RETRO_DEVICE_ID_JOYPAD_Y : *k == 'B' ? RETRO_DEVICE_ID_JOYPAD_B :
                                *k == 'C' ? RETRO_DEVICE_ID_JOYPAD_A : *k == 'S' ? RETRO_DEVICE_ID_JOYPAD_START : 99u;
                if (want == id) return 1;
            }
        s = *k ? k + 1 : k;
    }
    return 0;
}

static void wav_header(FILE *f, unsigned rate, uint32_t n)
{
    uint32_t data = n * 4u, v[11];
    unsigned char h[44]; unsigned i;
    v[0] = 0x46464952u; v[1] = 36u + data; v[2] = 0x45564157u; v[3] = 0x20746D66u; v[4] = 16u;
    v[5] = 1u | 2u << 16; v[6] = rate; v[7] = rate * 4u; v[8] = 4u | 16u << 16; v[9] = 0x61746164u; v[10] = data;
    for (i = 0; i < 11u; i++) { h[4 * i] = (unsigned char)v[i]; h[4 * i + 1] = (unsigned char)(v[i] >> 8);
        h[4 * i + 2] = (unsigned char)(v[i] >> 16); h[4 * i + 3] = (unsigned char)(v[i] >> 24); }
    fseek(f, 0, SEEK_SET); fwrite(h, 1, 44, f);
}

static void write_dram(void *h, const char *name)
{
    unsigned char **pp = (unsigned char **)dlsym(h, "svp"); FILE *f; unsigned i;
    if (!pp || !*pp) return;
    f = fopen(name, "wb"); if (!f) return;
    for (i = 0; i < 0x20000; i += 2) {
        uint16_t w; memcpy(&w, *pp + 0x20000 + i, 2);
        fputc(w >> 8, f); fputc(w & 0xff, f);
    }
    fclose(f);
}

static void *(*get_mem)(unsigned); static size_t (*get_mem_size)(unsigned);
static void write_ram(const char *name)                 /* 68000 work RAM as the core holds it (host order) */
{
    FILE *f; void *p = get_mem ? get_mem(RETRO_MEMORY_SYSTEM_RAM) : NULL; size_t n = get_mem_size ? get_mem_size(RETRO_MEMORY_SYSTEM_RAM) : 0;
    if (!p || !n) return;
    f = fopen(name, "wb"); if (!f) return;
    fwrite(p, 1, n, f); fclose(f);
}

static void write_ppm(const char *name)
{
    FILE *f = fopen(name, "wb"); unsigned x, y;
    if (!f || !last_fb) { if (f) fclose(f); cli_error(3, "%s: no frame", name); }
    fprintf(f, "P6\n%u %u\n255\n", last_w, last_h);
    for (y = 0; y < last_h; y++) {
        const uint8_t *row = (const uint8_t *)last_fb + y * last_pitch;
        for (x = 0; x < last_w; x++) {
            uint8_t rgb[3];
            if (pixfmt == RETRO_PIXEL_FORMAT_XRGB8888) {
                uint32_t p = ((const uint32_t *)row)[x];
                rgb[0] = p >> 16; rgb[1] = p >> 8; rgb[2] = p;
            } else {
                uint16_t p = ((const uint16_t *)row)[x];
                if (pixfmt == RETRO_PIXEL_FORMAT_RGB565) { rgb[0] = (p >> 11) << 3; rgb[1] = ((p >> 5) & 63) << 2; rgb[2] = (p & 31) << 3; }
                else { rgb[0] = ((p >> 10) & 31) << 3; rgb[1] = ((p >> 5) & 31) << 3; rgb[2] = (p & 31) << 3; }
            }
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
}

static void help(void)
{
    printf("Usage: %s [OPTION]... CORE ROM FRAMES PREFIX N...\n", cli_prog);
    printf("Run the cartridge ROM in the libretro core CORE for FRAMES video frames with\n");
    printf("the input of option -i; after each frame N listed, write PREFIX_NNNN.ppm (screen),\n");
    printf("PREFIX_NNNN.dram (SVP DRAM, 128 KB) and PREFIX_NNNN.ram (68000 work RAM,\n");
    printf("64 KB).\n\n");
    printf("Options:\n");
    printf("  -i SCRIPT      pad 1 input: FIRST-LAST:KEYS,... (keys U D L R A B C S)\n");
    printf("  -a FILE        write the audio as a 16-bit stereo WAV file\n");
    printf("  -q             print nothing but errors\n");
    printf("  -h, --help     display this help and exit\n");
    printf("  -V, --version  output version information and exit\n\n");
    printf("Standard output receives one result line; diagnostics go to standard error.\n\n");
    printf("Exit status:\n");
    printf("  0  success\n  1  invalid command line\n  2  CORE or ROM cannot be loaded\n");
    printf("  3  no screen for a listed frame\n\n");
    printf("Report bugs to: mike@epromfoundry.com\n");
}

#define SYM(n) do { *(void **)&n = dlsym(h, #n); if (!n) cli_error(2, "%s: missing %s", core, #n); } while (0)
int main(int argc, char **argv)
{
    void *h; long frames, i; int k;
    void (*retro_set_environment)(retro_environment_t); void (*retro_set_video_refresh)(retro_video_refresh_t);
    void (*retro_set_audio_sample)(retro_audio_sample_t); void (*retro_set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (*retro_set_input_poll)(retro_input_poll_t); void (*retro_set_input_state)(retro_input_state_t);
    void (*retro_init)(void); bool (*retro_load_game)(const struct retro_game_info *); void (*retro_run)(void);
    void (*retro_deinit)(void); void (*retro_unload_game)(void);
    struct retro_game_info gi; FILE *f; static uint8_t rom[0x800000];
    const char *core, *romf, *prefix, *wavf = NULL; long n; int ch, quiet = 0, nshots = 0;
    cli_begin(argc, argv, "lrshot", help, "libretro.h: The RetroArch team, MIT licence.");
    opterr = 0;
    while ((ch = getopt(argc, argv, ":i:a:qhV")) != -1) {
        switch (ch) {
        case 'i': script = optarg; break;
        case 'a': wavf = optarg; break;
        case 'q': quiet = 1; break;
        case 'h': cli_help(); break;
        case 'V': cli_version(); break;
        case ':': cli_bad_option(optopt, 1); break;
        default: cli_bad_option(optopt, 0); break;
        }
    }
    if (argc - optind < 5) cli_usage(argc - optind ? "missing operand after '%s'" : "missing operand", argv[argc - 1]);
    core = argv[optind]; romf = argv[optind + 1]; prefix = argv[optind + 3];
    if (!cli_number(argv[optind + 2], &frames) || frames < 1) cli_usage("invalid frame count '%s'", argv[optind + 2]);
    for (k = optind + 4; k < argc; k++)
        if (!cli_number(argv[k], &n) || n < 1 || n > frames) cli_usage("invalid frame '%s'", argv[k]);
    h = dlopen(core, RTLD_NOW | RTLD_LOCAL);
    if (!h) cli_error(2, "%s", dlerror());
    SYM(retro_set_environment); SYM(retro_set_video_refresh); SYM(retro_set_audio_sample);
    SYM(retro_set_audio_sample_batch); SYM(retro_set_input_poll); SYM(retro_set_input_state);
    SYM(retro_init); SYM(retro_load_game); SYM(retro_run); SYM(retro_deinit); SYM(retro_unload_game);
    retro_set_environment(env_cb); retro_set_video_refresh(video_cb); retro_set_audio_sample(audio_cb);
    retro_set_audio_sample_batch(audio_batch_cb); retro_set_input_poll(poll_cb); retro_set_input_state(input_cb);
    *(void **)&get_mem = dlsym(h, "retro_get_memory_data"); *(void **)&get_mem_size = dlsym(h, "retro_get_memory_size");
    retro_init();
    f = fopen(romf, "rb"); if (!f) cli_error(2, "%s: %s", romf, strerror(errno));
    memset(&gi, 0, sizeof gi); gi.path = romf; gi.size = fread(rom, 1, sizeof rom, f); gi.data = rom; fclose(f);
    if (!retro_load_game(&gi)) cli_error(2, "%s: the core refused the image", romf);
    if (wavf) { wav = fopen(wavf, "wb"); if (!wav) cli_error(2, "%s: %s", wavf, strerror(errno)); fseek(wav, 44, SEEK_SET); }
    for (i = 1; i <= frames; i++) {
        cur_frame = i;
        retro_run();
        for (k = optind + 4; k < argc; k++) if (strtol(argv[k], 0, 0) == i) {
            char nm[512]; snprintf(nm, sizeof nm, "%s_%04ld.ppm", prefix, i); write_ppm(nm);
            snprintf(nm, sizeof nm, "%s_%04ld.dram", prefix, i); write_dram(h, nm);
            snprintf(nm, sizeof nm, "%s_%04ld.ram", prefix, i); write_ram(nm);
            nshots++;
        }
    }
    if (wav) {
        void (*av)(struct retro_system_av_info *); struct retro_system_av_info info;
        *(void **)&av = dlsym(h, "retro_get_system_av_info");
        memset(&info, 0, sizeof info); if (av) av(&info);
        wav_header(wav, info.timing.sample_rate > 0 ? (unsigned)(info.timing.sample_rate + 0.5) : 44100u, wav_frames);
        fclose(wav);
    }
    retro_unload_game(); retro_deinit();
    if (!quiet) printf("%s: %ld frames run, %d frames written\n", romf, frames, nshots);
    return 0;
}
