#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Small iOS changes to upstream's runtime sources (never its generated code).

RECOMP_D3D_ASPECT=<width/height> (port/ios/settings.c sets it from the screen,
2868/1320 = 2.17 on an iPhone 18 Pro Max) makes the widescreen picture that
wide, Hor+: the same height, more to the sides.

* runner.cpp: once default.xbe is in guest memory, the game's widescreen
  aspect constant becomes that ratio. It is the float 16/9 at 0x281468 in
  .rdata, read (when the Xbox's widescreen flag 0xA23B90 bit 0 is set) only by
  the game's five camera functions: the projection builder 0x23E80 called from
  0x23B10 (the view-projection at +0xD0 is made from it) and the four that turn
  the vertical field of view into the horizontal one for culling (0x245F9,
  0x2DF92, 0x2E998, 0x31748). So the 3D view and what is culled widen together.
* d3d_presenter_sdl_gpu.cpp: the widescreen back buffer gets that ratio
  instead of 16:9, so the wider view is drawn at full width, pixel for pixel.

2D (HUD, menus) is laid out by the game in its 720-wide screen and so spans
the full width too. Without RECOMP_D3D_ASPECT nothing changes.
"""
from pathlib import Path
import sys

root = Path(sys.argv[1]) / "recomp-runtime"
MARK = "iOS port (tools/patch_upstream_ios.py)"


def patch(name, edits):
    path = root / name
    source = path.read_text()
    if MARK in source:
        print(f"{name}: already patched")
        return
    for old, new in edits:
        if source.count(old) != 1:
            sys.exit(f"{name}: upstream changed near:\n{old}\nreview tools/patch_upstream_ios.py")
        source = source.replace(old, new)
    path.write_text(source)
    print(f"{name}: patched")


ASPECT_HELPER = f"""
// {MARK}: RECOMP_D3D_ASPECT, the widescreen picture's width / height.
// 0 = upstream's 16:9.
static float ios_port_aspect()
{{
    static const float aspect = [] {{
        const char *env = std::getenv("RECOMP_D3D_ASPECT");
        const float value = env ? std::strtof(env, nullptr) : 0.0f;
        return std::isfinite(value) && value > 1.0f && value < 4.0f ? value : 0.0f;
    }}();
    return aspect;
}}
"""

patch("d3d_presenter_sdl_gpu.cpp", [
    ("""inline uint32_t mainHeight(const RecompD3dPresenter *p) {""",
     ASPECT_HELPER + """
inline uint32_t mainHeight(const RecompD3dPresenter *p) {"""),
    ("""    return static_cast<uint32_t>(p->widescreen
        ? (height * 16u + 8u) / 9u
        : (height * 4u + 1u) / 3u);""",
     """    if (p->widescreen && ios_port_aspect() > 0.0f) {
        return static_cast<uint32_t>(height * ios_port_aspect() + 0.5f);
    }
    return static_cast<uint32_t>(p->widescreen
        ? (height * 16u + 8u) / 9u
        : (height * 4u + 1u) / 3u);"""),
    ("""    return p->scale == 1.0f
        ? p->config.width""",
     """    return p->scale == 1.0f && !(p->widescreen && ios_port_aspect() > 0.0f)
        ? p->config.width"""),
    ("""    const uint32_t main_w = (scale == 1.0f) ? config->width
        : (widescreen ? (main_h * 16u + 8u) / 9u : (main_h * 4u + 1u) / 3u);""",
     """    const bool ios_wide = widescreen && ios_port_aspect() > 0.0f;
    const uint32_t main_w = ios_wide ? static_cast<uint32_t>(main_h * ios_port_aspect() + 0.5f)
        : (scale == 1.0f) ? config->width
        : (widescreen ? (main_h * 16u + 8u) / 9u : (main_h * 4u + 1u) / 3u);"""),
    ("""SDL_GPUTexture *prepareTexture(RecompD3dPresenter *presenter, const RecompD3dPresenterDrawCommand &draw,""",
     """// """ + MARK + """: the middle 16:9 of the back buffer stretched over a
// texture the size of the back buffer, for the game's 2D task, whose panels
// are drawn there (tools/upstream/ios_ui.c). Its normalised coordinates then
// address the screen as the 2D sees it.
SDL_GPUTexture *iosPortCentreCopy(RecompD3dPresenter *presenter, bool minify)
{
    static SDL_GPUDevice *owner = nullptr;
    static SDL_GPUTexture *texture = nullptr;
    static uint32_t texture_w = 0u, texture_h = 0u, levels = 1u;
    const uint32_t w = mainWidth(presenter), h = mainHeight(presenter);
    const uint32_t centre_w = (h * 16u + 8u) / 9u;
    if (!presenter->widescreen || ios_port_aspect() <= 0.0f || centre_w >= w || !presenter->backbuffer_resolve) {
        return nullptr;
    }
    if (owner != presenter->device || texture_w != w || texture_h != h || texture == nullptr) {
        if (texture != nullptr && owner == presenter->device) SDL_ReleaseGPUTexture(owner, texture);
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        info.width = w;
        info.height = h;
        info.layer_count_or_depth = 1;
        levels = 1u;
        if (presenter->scale != 1.0f) for (uint32_t size = std::max(w, h); size > 1u; size >>= 1u) ++levels;
        info.num_levels = levels;
        texture = SDL_CreateGPUTexture(presenter->device, &info);
        owner = presenter->device;
        texture_w = w;
        texture_h = h;
        if (texture == nullptr) return nullptr;
    }
    ensureBackbufferResolved(presenter);
    SDL_GPUCommandBuffer *cmdbuf = getCommandBuffer(presenter);
    SDL_GPUBlitInfo blit{};
    blit.source.texture = presenter->backbuffer_resolve;
    blit.source.x = (w - centre_w) / 2u;
    blit.source.w = centre_w;
    blit.source.h = h;
    blit.destination.texture = texture;
    blit.destination.w = w;
    blit.destination.h = h;
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(cmdbuf, &blit);
    if (minify && levels > 1u) SDL_GenerateMipmapsForGPUTexture(cmdbuf, texture);
    return texture;
}

SDL_GPUTexture *prepareTexture(RecompD3dPresenter *presenter, const RecompD3dPresenterDrawCommand &draw,"""),
    ("""        if (!presenter->backbuffer_copy) return presenter->dummy_texture;
        /* Only a draw into a smaller offscreen target minifies.""",
     """        if (draw.ios_center_screen_read) {
            if (SDL_GPUTexture *centre = iosPortCentreCopy(presenter, minify_backbuffer)) return centre;
        }
        if (!presenter->backbuffer_copy) return presenter->dummy_texture;
        /* Only a draw into a smaller offscreen target minifies."""),
])

patch("runner.cpp", [
    ("#include <cerrno>\n", "#include <cerrno>\n#include <cmath> // " + MARK + "\n"),
    ("""    if (!materializeKernelDataExports(metadata, memory, error)) {
        return false;
    }""",
     f"""    {{
        // {MARK}: the game's widescreen aspect (16/9 at 0x281468,
        // read only by its camera and culling functions) as RECOMP_D3D_ASPECT.
        const char *env = std::getenv("RECOMP_D3D_ASPECT");
        const char *wide = std::getenv("RECOMP_D3D_WIDESCREEN");
        const float aspect = env ? std::strtof(env, nullptr) : 0.0f;
        constexpr std::uint32_t kAspect = 0x00281468u;
        float current = 0.0f;
        if (std::isfinite(aspect) && aspect > 1.0f && aspect < 4.0f && !(wide && std::strcmp(wide, "0") == 0) &&
            kAspect + sizeof current <= memory.size()) {{
            std::memcpy(&current, memory.data() + kAspect, sizeof current);
            if (std::fabs(current - 16.0f / 9.0f) < 1e-5f) {{
                std::memcpy(memory.data() + kAspect, &aspect, sizeof aspect);
                std::fprintf(stderr, "recomp ios: widescreen aspect %.4f (was %.4f)\\n", aspect, current);
            }} else {{
                std::fprintf(stderr, "recomp ios: 0x281468 holds %.4f, not 16:9; aspect left alone\\n", current);
            }}
        }}
    }}

    if (!materializeKernelDataExports(metadata, memory, error)) {{
        return false;
    }}"""),
])

# The game's 2D (HUD, menus, the 3D in menus, movies) in its own proportions
# at a wider aspect: tools/upstream/ios_ui.c (see there), called from the
# screen-space, fixed-function and vertex-program draw paths.
UI_HELPER = (Path(__file__).resolve().parent / "upstream/ios_ui.c").read_text()

patch("d3d_draw_adapter.c", [
    ("""static bool compose_world_view_projection(uint32_t device, float result[16])
{""", UI_HELPER + """static bool compose_world_view_projection(uint32_t device, float result[16])
{"""),
    ("""    if (!attach_draw_state(device, &command.data.draw)) {
        decline = "render-target";
        goto finished;
    }
""", """    if (!attach_draw_state(device, &command.data.draw)) {
        decline = "render-target";
        goto finished;
    }
    ios_port_center_transform(device, &command.data.draw); /* """ + MARK + """ */
"""),
    ("""    for (uint32_t i = 0; i < 3u; ++i) if (!isfinite(vs[i]) || !isfinite(vo[i])) return false;
""", """    for (uint32_t i = 0; i < 3u; ++i) if (!isfinite(vs[i]) || !isfinite(vo[i])) return false;
    ios_port_center_program(device, vs, vo, scale[0], offset[0]); /* """ + MARK + """ */
"""),
    ("""            else draw->texture_is_backbuffer = true;
""", """            else {
                draw->texture_is_backbuffer = true;
                draw->ios_center_screen_read = ios_port_centre_screen_read(); /* """ + MARK + """ */
            }
"""),
    ("""    uint32_t device = 0u, fvf = 0u;
    const char *decline = NULL;
""", """    uint32_t device = 0u, fvf = 0u;
    const char *decline = NULL;
    uint8_t *ios_ui_vertices = NULL; /* """ + MARK + """ */
"""),
    ("""    if (!attach_draw_state(device, &command.data.draw)) {
        decline = "up-render-target";
        goto finished;
    }
""", """    if (!attach_draw_state(device, &command.data.draw)) {
        decline = "up-render-target";
        goto finished;
    }
    ios_ui_vertices = ios_port_center_ui(device, vertex_bytes, count, stride, fvf, &command.data.draw);
    if (ios_ui_vertices != NULL) command.data.draw.vertex_bytes = ios_ui_vertices;
"""),
    ("""finished:
    free(line_indices);
    if (device != 0u) capture_up(device, fvf, stride, vertices, count, decline);""",
     """finished:
    free(line_indices);
    free(ios_ui_vertices);
    if (device != 0u) capture_up(device, fvf, stride, vertices, count, decline);"""),
])

patch("d3d_presenter.h", [
    ("""    /* Storage aliases the guest front buffer: the last presented frame. */
    bool texture_is_frontbuffer;
""", """    /* Storage aliases the guest front buffer: the last presented frame. */
    bool texture_is_frontbuffer;
    /* """ + MARK + """: the game's 2D task reads the back buffer, so the
       presenter gives it the middle 16:9 (tools/upstream/ios_ui.c). */
    bool ios_center_screen_read;
"""),
])

patch("audio_output_sdl.cpp", [
    ("""extern "C" void recomp_audio_output_test_reset(void)
{""",
     """/* """ + MARK + """: after a long time in the background iOS can take the
   app's sound path away (the audio session is ended or the media services
   are reset) and the device SDL opened stays silent. The port calls this on
   coming back: every voice is dropped and the device opened again; voices
   come back with the game's next buffers. */
extern "C" void recomp_ios_audio_reopen(void)
{
    {
        std::lock_guard<std::mutex> lock(audio_mutex);
        for (auto &voice : voices) destroyVoice(voice);
        if (audio_device != 0) {
            SDL_CloseAudioDevice(audio_device);
            audio_device = 0;
        }
        attempted = false;
    }
    recomp_audio_output_initialize();
    std::fprintf(stderr, "[audio-output] reopened the sound device after the app was away: %s\\n",
        audio_device != 0 ? "ok" : SDL_GetError());
}

extern "C" void recomp_audio_output_test_reset(void)
{"""),
    ("""bool putData(SdlVoice &voice, uint32_t slot, const void *data, uint32_t bytes)
{""",
     """/* """ + MARK + """: RECOMP_IOS_AUDIO_DUMP=1 writes what the game hands
   each voice, before any gain or resampling, to
   Documents/DOAXBV/audio-dump/<slot>-<ms>-<rate>hz-<channels>ch.wav: one
   file per voice, a new one when its slot starts a new sound. */
struct IosDumpFile {
    std::FILE *file = nullptr;
    uint32_t data_bytes = 0;
};
IosDumpFile ios_dump_files[kVoiceCount];
uint64_t ios_dump_total;

bool iosDumpEnabled()
{
    static int enabled = -1;
    if (enabled < 0) {
        const char *value = std::getenv("RECOMP_IOS_AUDIO_DUMP");
        enabled = value != nullptr && std::strcmp(value, "1") == 0;
    }
    return enabled == 1;
}

void iosDumpPut32(std::FILE *f, uint32_t v)
{
    const uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
    std::fwrite(b, 1, 4, f);
}

void iosDumpHeader(std::FILE *f, uint32_t rate, uint32_t channels, uint32_t bits, uint32_t data_bytes)
{
    const uint32_t align = channels * bits / 8u;
    std::fseek(f, 0, SEEK_SET);
    std::fwrite("RIFF", 1, 4, f);
    iosDumpPut32(f, 36u + data_bytes);
    std::fwrite("WAVEfmt ", 1, 8, f);
    iosDumpPut32(f, 16u);
    iosDumpPut32(f, 1u | (channels << 16));
    iosDumpPut32(f, rate);
    iosDumpPut32(f, rate * align);
    iosDumpPut32(f, align | (bits << 16));
    std::fwrite("data", 1, 4, f);
    iosDumpPut32(f, data_bytes);
}

void iosDumpClose(uint32_t slot)
{
    IosDumpFile &d = ios_dump_files[slot];
    if (d.file) std::fclose(d.file);
    d = IosDumpFile{};
}

void iosDumpOpen(uint32_t slot, uint32_t rate, uint32_t channels, uint32_t bits)
{
    if (!iosDumpEnabled()) return;
    iosDumpClose(slot);
    if (ios_dump_total > 1024ull * 1024ull * 1024ull) return; /* 1 GB is plenty */
    const char *home = std::getenv("HOME");
    if (home == nullptr) return;
    char path[1024];
    std::snprintf(path, sizeof path, "%s/Documents/DOAXBV/audio-dump", home);
    static bool made;
    if (!made) {
        SDL_CreateDirectory(path);
        made = true;
    }
    std::snprintf(path, sizeof path, "%s/Documents/DOAXBV/audio-dump/%02u-%08llu-%uhz-%uch.wav", home, slot,
        static_cast<unsigned long long>(SDL_GetTicks()), rate, channels);
    IosDumpFile &d = ios_dump_files[slot];
    d.file = std::fopen(path, "wb");
    if (d.file) iosDumpHeader(d.file, rate, channels, bits, 0u);
}

void iosDumpWrite(uint32_t slot, const uint8_t *pcm, uint32_t bytes, uint32_t rate, uint32_t channels, uint32_t bits)
{
    IosDumpFile &d = ios_dump_files[slot];
    if (!d.file) return;
    std::fseek(d.file, 0, SEEK_END);
    std::fwrite(pcm, 1, bytes, d.file);
    d.data_bytes += bytes;
    ios_dump_total += bytes;
    iosDumpHeader(d.file, rate, channels, bits, d.data_bytes);
    if (d.data_bytes > 64u * 1024u * 1024u) iosDumpClose(slot);
}

bool putData(SdlVoice &voice, uint32_t slot, const void *data, uint32_t bytes)
{"""),
    ("""        voice.gain = 1.0f;
        voice.ratio = 1.0f;""",
     """        voice.gain = -1.0f; /* """ + MARK + """: no gain yet, start at the first */
        voice.ratio = 1.0f;
        iosDumpOpen(slot, sample_rate, channels, bits_per_sample);"""),
    ("""    if (gain != voice.gain) {
        voice.gain = gain;
        SDL_SetAudioStreamGain(voice.stream, gain);
    }""",
     """    /* """ + MARK + """: SDL applies a stream's gain as a step at whatever
       sample the device happens to be reading, so the game's volume slides
       (fades, music lowered under a voice) came out as a crackle. The gain is
       ramped through each buffer instead, from the last one to this one, as
       the Xbox's voice processor and XAudio2 do. */
    const float from_gain = voice.gain < 0.0f ? gain : voice.gain;
    voice.gain = gain;"""),
    ("""    if (!putData(voice, slot, pcm, bytes)) return;

    ++submitted_buffers;""",
     """    {
        static std::vector<uint8_t> scaled;
        scaled.resize(bytes);
        const uint32_t frames = bytes / block_align;
        for (uint32_t i = 0; i < frames; ++i) {
            const float g = from_gain + (gain - from_gain) * (static_cast<float>(i + 1) / frames);
            for (uint32_t ch = 0; ch < channels; ++ch) {
                if (bits_per_sample == 16) {
                    int16_t v;
                    std::memcpy(&v, pcm + (i * channels + ch) * 2, 2);
                    const int16_t out = static_cast<int16_t>(std::lrintf(v * g));
                    std::memcpy(scaled.data() + (i * channels + ch) * 2, &out, 2);
                } else {
                    const int v = pcm[i * channels + ch] - 128;
                    scaled[i * channels + ch] = static_cast<uint8_t>(128 + std::lrintf(v * g));
                }
            }
        }
        if (!putData(voice, slot, scaled.data(), bytes)) return;
    }

    ++submitted_buffers;"""),
    ("""constexpr uint32_t kPrerollMs = 50;""",
     """constexpr uint32_t kPrerollMs = 80; /* """ + MARK + """: iOS wakes the pump less evenly */"""),
    ("""    if (starved && voice.bytes_submitted > 0) ++underruns;
""", """    if (starved && voice.bytes_submitted > 0) ++underruns;
    { /* """ + MARK + """: a voice that ran dry while it was still being fed
         (its last buffer came under half a second ago) is heard as a gap. */
        static uint64_t last_submit_ms[kVoiceCount];
        static unsigned long long gaps;
        const uint64_t now_ms = SDL_GetTicks();
        if (starved && voice.bytes_submitted > 0 && now_ms - last_submit_ms[slot] < 500u) {
            ++gaps;
            if (gaps <= 50u || gaps % 100u == 0u)
                std::fprintf(stderr, "[audio-output] ran dry slot=%u rate=%u t=%llu ms after %llu ms (gap %llu)\\n", slot,
                    sample_rate, static_cast<unsigned long long>(now_ms), static_cast<unsigned long long>(now_ms - last_submit_ms[slot]), gaps);
        }
        last_submit_ms[slot] = now_ms;
        /* A click in what the game hands over: one step far larger than the
           steps around it, inside a buffer or across from the last one. */
        static int16_t last_frame[kVoiceCount][2];
        static bool have_last[kVoiceCount];
        static unsigned long long clicks, slot_clicks[kVoiceCount];
        if (bits_per_sample == 16) {
            const int16_t *s16 = reinterpret_cast<const int16_t *>(pcm);
            const uint32_t frames = bytes / block_align;
            for (uint32_t ch = 0; ch < channels; ++ch) {
                int prev = have_last[slot] && !starved ? last_frame[slot][ch] : INT32_MIN;
                int prev_step = 0;
                for (uint32_t i = 0; i < frames; ++i) {
                    const int cur = s16[i * channels + ch];
                    if (prev != INT32_MIN) {
                        const int step = cur - prev;
                        const int next = i + 1 < frames ? s16[(i + 1) * channels + ch] - cur : 0;
                        if (std::abs(step) > 12000 && std::abs(prev_step) < 3000 && std::abs(next) < 3000) {
                            ++clicks;
                            ++slot_clicks[slot];
                            if (slot_clicks[slot] <= 20u || slot_clicks[slot] % 50u == 0u)
                                std::fprintf(stderr, "[audio-output] click slot=%u rate=%u ch=%u t=%llu ms at %s%u step=%d (slot click %llu, all %llu)\\n",
                                    slot, sample_rate, channels, static_cast<unsigned long long>(now_ms),
                                    i == 0 ? "start " : "frame ", i, step, slot_clicks[slot], clicks);
                        }
                        prev_step = step;
                    }
                    prev = cur;
                }
                if (frames) last_frame[slot][ch] = s16[(frames - 1) * channels + ch];
            }
            have_last[slot] = bytes >= block_align;
        }
        iosDumpWrite(slot, pcm, bytes, sample_rate, channels, bits_per_sample);
    }
"""),
])

patch("dsound_service_adapter.c", [
    ("""    RecompDsoundBufferModel model;
    RecompDsoundBufferModel output_model;
} BufferClock;""",
     """    RecompDsoundBufferModel model;
    RecompDsoundBufferModel output_model;
    /* """ + MARK + """: the ADPCM block the pump stopped inside, decoded.
       The guest refills the ring right behind the cursor it reads, which can
       overwrite the start of that block (its header and first nibbles)
       before the pump comes back for the rest; decoding the block again then
       gives noise. adpcm_next is the decoded offset the cached block goes on
       from (0: none). */
    uint32_t adpcm_block, adpcm_next;
    int16_t adpcm_decoded[XBOX_ADPCM_BLOCK_SAMPLES * 2];
} BufferClock;"""),
    ("""            uint8_t block[XBOX_ADPCM_BLOCK_BYTES * 2];
            int16_t decoded[XBOX_ADPCM_BLOCK_SAMPLES * 2];
            uint32_t within = offset % decoded_bytes;
            uint32_t count = decoded_bytes - within;
            if (count > bytes - written) count = bytes - written;
            memcpy(block, clock->pcm + offset / decoded_bytes * block_bytes,
                block_bytes);
            if (!xbox_adpcm_decode_block(block, block_bytes, channels,
                    decoded, XBOX_ADPCM_BLOCK_SAMPLES * 2u)) {
                output->playing = 0u;
                return;
            }
            memcpy(pcm + written, (uint8_t *)decoded + within, count);
            written += count;
            offset += count;""",
     """            uint8_t block[XBOX_ADPCM_BLOCK_BYTES * 2];
            int16_t *decoded = clock->adpcm_decoded;
            uint32_t within = offset % decoded_bytes;
            uint32_t count = decoded_bytes - within;
            uint32_t block_index = offset / decoded_bytes;
            if (count > bytes - written) count = bytes - written;
            if (!(within != 0u && clock->adpcm_next == offset + 1u && clock->adpcm_block == block_index)) {
                memcpy(block, clock->pcm + block_index * block_bytes, block_bytes);
                if (!xbox_adpcm_decode_block(block, block_bytes, channels,
                        decoded, XBOX_ADPCM_BLOCK_SAMPLES * 2u)) {
                    clock->adpcm_next = 0u;
                    output->playing = 0u;
                    return;
                }
            }
            memcpy(pcm + written, (uint8_t *)decoded + within, count);
            written += count;
            offset += count;
            clock->adpcm_block = block_index;
            clock->adpcm_next = offset + 1u;"""),
])

patch("cri_service_adapter.c", [
    ("""static void recomp_mwp_color_convert_adapter(void)
{""", """void recomp_ios_port_note_movie(const void *output, size_t bytes); /* """ + MARK + """ */

static void recomp_mwp_color_convert_adapter(void)
{"""),
    ("""            RECOMP_MOVIE_COLOR_TABLE_ENTRIES, output, (size_t)bytes, pitch)) {
        recomp_stop(2, "cri-movie:invalid-color-conversion");
    }
""", """            RECOMP_MOVIE_COLOR_TABLE_ENTRIES, output, (size_t)bytes, pitch)) {
        recomp_stop(2, "cri-movie:invalid-color-conversion");
    }
    recomp_ios_port_note_movie(output, (size_t)bytes);
"""),
])
