// NES (nofrendo) as an emulator-SDK core: ../port/nes.cpp's lifecycle behind
// emu::sdk::Core. osd.cpp is the video / audio / input glue.
#include <cstdio>
#include <cstring>

#include "emu/sdk.hpp"

extern "C" {
#include <event.h>
#include <nes.h>
#include <nesstate.h>
#include <osd.h>
#include <vid_drv.h>

#include "nes_shared_memory.h"
}

namespace sdk = emu::sdk;

// osd.cpp
extern "C" void osd_shutdown();
uint16_t *get_nes_palette();
const uint8_t *nes_pushed_frame();

namespace {

const uint8_t *s_rom;  // the game, the firmware's copy (osd_getromdata)
nes_t *s_nes;

class NesCore final : public sdk::Core {
public:
  sdk::Status start(const sdk::LaunchInfo &game) noexcept override {
    if (!game.rom_data) {
      return sdk::Status::Unsupported; // (nofrendo reads the ROM from memory)
    }
    s_rom = game.rom_data;
    nes_init_shared_memory();
    event_init();
    osd_init();
    vidinfo_t video;
    osd_getvideoinfo(&video);
    vid_init(video.default_width, video.default_height, video.driver);
    nes_context = nes_create();
    s_nes = nes_context;
    if (!s_nes) {
      undo_start();
      return sdk::Status::NoMemory;
    }
    event_set_system(system_nes);
    sdk::video::native_size(NES_SCREEN_WIDTH, NES_VISIBLE_HEIGHT, -1);
    sdk::video::palette(get_nes_palette(), 256);
    sdk::audio::sample_rate(22050);
    unlock_ = false;
    if (nes_insertcart(game.rom_path, s_nes) != 0) {
      nes_poweroff();
      undo_start();
      return sdk::Status::Error;
    }
    vid_setmode(NES_SCREEN_WIDTH, NES_VISIBLE_HEIGHT);
    nes_prep_emulation(nullptr, s_nes);
    nes_reset(SOFT_RESET);
    late_ = drawn_ = false;
    sdk::stats::reset();
    sdk::console::print(sdk::console::Level::Info, "nes: %u bytes of the scratch pool in use",
                        (unsigned)sdk::memory::pool_used());
    return sdk::Status::Ok;
  }

  void run() noexcept override {
    if (load_pending_) {
      nes_prep_emulation(load_path_, s_nes);
      load_pending_ = false;
    }
    const int64_t start = sdk::timer::now_us();
    // drawn if the display has room for it (only this pushes frames, so it still
    // has when the frame is done), but no two in a row while the game is late,
    // and with the frame limit off no more than 60 a second
    drawn_ = sdk::video::frame_slot_free() && !(late_ && drawn_) && !(unlock_ && start - drawn_at_ < 1000000 / 60);
    if (drawn_) {
      drawn_at_ = start;
    }
    nes_emulateframe(drawn_);
    const int64_t elapsed = sdk::timer::now_us() - start;

    // X toggles the frame limit (and the firmware's pacing: SDK 1.1)
    const bool x = sdk::input::buttons()[sdk::Button::X];
    if (x && !last_x_) {
      unlock_ = !unlock_;
      sdk::host::unlocked(unlock_);
    }
    last_x_ = x;

    sdk::stats::frame_time(static_cast<uint64_t>(elapsed));
    constexpr int64_t frame_us = 1000000 / 60;
    late_ = elapsed > frame_us;
    if (!unlock_ && elapsed < frame_us) {
      sdk::timer::sleep_us(static_cast<uint32_t>(frame_us - elapsed));
    }
  }

  void reset() noexcept override { nes_reset(SOFT_RESET); }

  bool save_state(const char *path) noexcept override {
    save_sram(const_cast<char *>(path), s_nes);
    return true;
  }

  bool load_state(const char *path) noexcept override {
    // (loaded at the next frame: check now that there is one)
    FILE *f = fopen(path, "rb");
    if (!f) {
      return false;
    }
    fclose(f);
    snprintf(load_path_, sizeof load_path_, "%s", path);
    load_pending_ = true;
    return true;
  }

  sdk::Frame frame() noexcept override {
    // the frame is 8-bit (the last one that was pushed); the picture is RGB565,
    // in frame buffer 1
    auto *rgb = reinterpret_cast<uint16_t *>(sdk::video::frame_buffer(1));
    const uint8_t *indexed = nes_pushed_frame();
    const uint16_t *palette = get_nes_palette();
    for (int i = 0; i < NES_SCREEN_WIDTH * NES_VISIBLE_HEIGHT; i++) {
      rgb[i] = palette[indexed[i]];
    }
    return {rgb, NES_SCREEN_WIDTH, NES_VISIBLE_HEIGHT, NES_SCREEN_WIDTH};
  }

  void paused(bool) noexcept override {}

  void stop() noexcept override {
    nes_poweroff();
    undo_start();
  }

private:
  static void undo_start() {
    osd_shutdown(); // (the audio frame: osd_init() makes a new one each start)
    nes_free_shared_memory();
    s_nes = nullptr;
    s_rom = nullptr;
  }

  bool unlock_{false};
  bool last_x_{false};
  bool late_{false};  // the last frame took longer than it is shown
  bool drawn_{false}; // the last frame was drawn
  int64_t drawn_at_{0}; // when one was last
  bool load_pending_{false};
  char load_path_[160]{};
};

NesCore s_core;

const sdk::CoreInfo s_info = {
    .size = sizeof(sdk::CoreInfo),
    .sdk_version = sdk::kVersion,
    .name = "nes",
    .version = NES_CORE_VERSION,
    .save_extension = "_nes.sav",
    .display_width = NES_SCREEN_WIDTH,
    .display_height = NES_SCREEN_HEIGHT,
    .core = &s_core,
};

} // namespace

EMU_SDK_CORE(s_info)

// the ROM in memory (nes_rom.c)
extern "C" char *osd_getromdata() { return reinterpret_cast<char *>(const_cast<uint8_t *>(s_rom)); }

// ../port/nes_shared_memory.c's pool (include/shared_memory.h)
extern "C" void *shared_malloc(size_t size) { return sdk::memory::pool_alloc(size); }
extern "C" void shared_mem_clear(void) { sdk::memory::pool_clear(); }
extern "C" size_t shared_num_bytes_allocated(void) { return sdk::memory::pool_used(); }
