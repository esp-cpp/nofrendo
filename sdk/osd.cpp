// nofrendo's OS layer (osd.h) on the emulator SDK: ../port/video_audio.cpp
// and ../port/osd.c with the firmware's services from emu/sdk.hpp.
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "emu/sdk.hpp"

extern "C" {
#include <bitmap.h>
#include <event.h>
#include <log.h>
#include <nes.h>
#include <nes_pal.h>
#include <nesinput.h>
#include <noftypes.h>
#include <osd.h>
}

namespace sdk = emu::sdk;

#define DEFAULT_WIDTH 256
#define DEFAULT_HEIGHT NES_VISIBLE_HEIGHT

extern "C" int osd_installtimer(int frequency, void *func, int funcsize, void *counter, int countersize) { return 0; }

// -- audio: one frame of samples per frame (22050 / 60, mono, played as stereo)

static void (*audio_callback)(void *buffer, int length) = nullptr;

static constexpr int NES_AUDIO_SAMPLE_RATE = 22050;
static int num_samples = 0; // per frame, mono
static int16_t *audio_frame = nullptr;

extern "C" void do_audio_frame() {
  if (audio_callback == nullptr) {
    return;
  }
  audio_callback(audio_frame, num_samples);
  for (int i = num_samples - 1; i >= 0; i--) {
    audio_frame[2 * i] = audio_frame[2 * i + 1] = audio_frame[i];
  }
  sdk::audio::play(audio_frame, static_cast<uint32_t>(num_samples));
}

extern "C" void osd_setsound(void (*playfunc)(void *buffer, int length)) { audio_callback = playfunc; }

static void osd_stopsound(void) {
  sdk::memory::free(audio_frame);
  audio_frame = nullptr;
  audio_callback = nullptr;
}

static int osd_init_sound(void) {
  if (audio_frame == nullptr) {
    num_samples = NES_AUDIO_SAMPLE_RATE / NES_REFRESH_RATE;
    audio_frame = static_cast<int16_t *>(
        sdk::memory::alloc(num_samples * 2 * sizeof(int16_t), sdk::memory::Kind::Psram, 0));
  }
  audio_callback = nullptr;
  return 0;
}

extern "C" void osd_getsoundinfo(sndinfo_t *info) {
  info->sample_rate = NES_AUDIO_SAMPLE_RATE;
  info->bps = 16;
}

// -- video: the PPU draws 8-bit pixels, and a copy of them is pushed, with the
// palette. Two buffers take turns for that: the display may still read the one
// before.

static int init(int width, int height) { return 0; }
static void shutdown(void) {}
static int set_mode(int width, int height) { return 0; }
static void set_palette(rgb_t *pal);
static void clear(uint8 color) {}
static bitmap_t *lock_write(void);
static void free_write(int num_dirties, rect_t *dirty_rects);
static void custom_blit(const bitmap_t *bmp, int num_dirties, rect_t *dirty_rects);

static viddriver_t sdk_driver = {
    "emu-sdk",   init,       shutdown,
    set_mode,    set_palette, clear,
    lock_write,  free_write, (void (*)(bitmap_t *, int, rect_t *))custom_blit,
    false};

static bitmap_t *my_bitmap;

extern "C" void osd_getvideoinfo(vidinfo_t *info) {
  info->default_width = DEFAULT_WIDTH;
  info->default_height = DEFAULT_HEIGHT;
  info->driver = &sdk_driver;
}

extern "C" void osd_togglefullscreen(int code) {}

static uint16_t *my_palette = nullptr;

static void set_palette(rgb_t *pal) {
  my_palette = static_cast<uint16_t *>(_my_malloc(256 * sizeof(uint16_t)));
  for (int i = 0; i < 256; i++) {
    my_palette[i] = sdk::rgb565(pal[i].r, pal[i].g, pal[i].b);
  }
}

uint16_t *get_nes_palette() { return my_palette; }

static bitmap_t *lock_write(void) {
  my_bitmap = bmp_createhw(sdk::video::frame_buffer(1), DEFAULT_WIDTH, DEFAULT_HEIGHT, DEFAULT_WIDTH * 2);
  my_bitmap->hardware = true; // (not to be freed: the firmware's)
  return my_bitmap;
}

static void free_write(int num_dirties, rect_t *dirty_rects) { bmp_destroy(&my_bitmap); }

// Where nofrendo's PPU draws (bmp_create()): frame buffer 0 holds the 8-bit
// frame pushed to the display at its start (256 x 224 = 56 KB), so the PPU's
// 272 x 240 buffer goes 64 KB in, clear of it
extern "C" uint8_t *osd_render_buffer(size_t length) {
  constexpr size_t offset = 64 * 1024;
  static_assert(offset >= 256 * NES_VISIBLE_HEIGHT, "the render buffer overlaps the pushed frame");
  if (offset + length > sdk::video::kFrameBufferBytes) {
    return nullptr;
  }
  return sdk::video::frame_buffer(0) + offset;
}

static constexpr size_t kPushedBytes = 256 * NES_VISIBLE_HEIGHT;
static uint8_t *other_buffer = nullptr; // (the first one is in frame buffer 0)
static bool other_pushed = false;

const uint8_t *nes_pushed_frame() { return other_pushed ? other_buffer : sdk::video::frame_buffer(0); }

static void custom_blit(const bitmap_t *bmp, int num_dirties, rect_t *dirty_rects) {
  if (bmp->line[0] == nullptr) {
    return;
  }
  if (other_buffer == nullptr) {
    other_buffer =
        static_cast<uint8_t *>(sdk::memory::alloc(kPushedBytes, sdk::memory::Kind::Psram, 0)); // (none: one does)
  }
  other_pushed = other_buffer != nullptr && !other_pushed;
  auto *pushed = const_cast<uint8_t *>(nes_pushed_frame());
  memcpy(pushed, bmp->line[0], kPushedBytes);
  sdk::video::push_frame(pushed);
}

// -- input

static int convert_joystick_input() {
  int result = 0;
  const sdk::Buttons b = sdk::input::buttons();
  using sdk::Button;
  if (!b[Button::A]) result |= 1 << 13;
  if (!b[Button::B]) result |= 1 << 14;
  if (!b[Button::Select]) result |= 1 << 0;
  if (!b[Button::Start]) result |= 1 << 3;
  if (!b[Button::Right]) result |= 1 << 5;
  if (!b[Button::Left]) result |= 1 << 7;
  if (!b[Button::Up]) result |= 1 << 4;
  if (!b[Button::Down]) result |= 1 << 6;
  return result;
}

extern "C" void osd_getinput(void) {
  static const int ev[16] = {event_joypad1_select, 0, 0, event_joypad1_start, event_joypad1_up, event_joypad1_right,
                             event_joypad1_down, event_joypad1_left, 0, 0, 0, 0, event_soft_reset, event_joypad1_a,
                             event_joypad1_b, event_hard_reset};
  static int oldb = 0xffff;
  int b = convert_joystick_input();
  int chg = b ^ oldb;
  oldb = b;
  for (int x = 0; x < 16; x++) {
    if (chg & 1) {
      event_t evh = event_get(ev[x]);
      if (evh) {
        evh((b & 1) ? INP_STATE_BREAK : INP_STATE_MAKE);
      }
    }
    chg >>= 1;
    b >>= 1;
  }
}

extern "C" void osd_getmouse(int *x, int *y, int *button) {}

// -- startup / shutdown

// boot state override (nes.c, nesstate.c)
bool forceConsoleReset = false;

extern "C" void osd_shutdown() {
  osd_stopsound();
  sdk::memory::free(other_buffer);
  other_buffer = nullptr;
  other_pushed = false;
}

static int logprint(const char *string) { return printf("%s", string); }

extern "C" int osd_init() {
  log_chain_logfunc(logprint);
  osd_init_sound();
  return 0;
}

extern "C" int osd_main(int argc, char *argv[]) { return 0; }
