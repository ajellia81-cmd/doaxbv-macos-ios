/* SPDX-License-Identifier: GPL-3.0-or-later
 * The "check" build's stand-in for upstream's runner: no game code, so its IPA
 * may be shared. It goes through the same path as the game - a macOS arm64
 * executable linked with the macOS SDL3, converted by macos-on-ios, the iOS
 * SDL3 and the port library swapped in - and exercises what the game needs
 * from that path: SDL_RunApp on UIKit, an SDL GPU (Metal) window with a
 * swapchain, the gamepad API (the touch controls' virtual pad, real pads), the
 * audio device and the background hold.
 *
 * It clears the screen in a colour that follows the pad: A green, B red,
 * X blue, Y yellow, the left stick shifts the tint. Hold START + BACK
 * for two seconds to quit. */
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstring>

/* port_main.m looks for this symbol and then skips the disc step. */
extern "C" {
__attribute__((visibility("default"), used)) int doaxbv_check_build = 1;
}

int doaxbv_runner_main(int argc, char **argv)
{
    std::fprintf(stderr, "[check] stub runner:");
    for (int i = 0; i < argc; ++i) std::fprintf(stderr, " %s", argv[i]);
    std::fprintf(stderr, "\n");

    if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "[check] SDL init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_GPUDevice *device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
    SDL_Window *window = SDL_CreateWindow("DOAXBV check", 1280, 720, SDL_WINDOW_RESIZABLE);
    if (!device || !window || !SDL_ClaimWindowForGPUDevice(device, window)) {
        std::fprintf(stderr, "[check] GPU window failed: %s\n", SDL_GetError());
        return 1;
    }
    std::fprintf(stderr, "[check] GPU driver %s\n", SDL_GetGPUDeviceDriver(device));

    SDL_AudioSpec want{SDL_AUDIO_F32, 2, 48000};
    const SDL_AudioDeviceID audio = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want);
    std::fprintf(stderr, "[check] audio %s (%s)\n", audio ? "opened" : SDL_GetError(),
                 SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "none");

    SDL_Gamepad *pad = nullptr;
    Uint64 quit_since = 0, frames = 0, last_report = SDL_GetTicks();
    for (;;) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) return 0;
        }
        SDL_UpdateGamepads();
        if (pad && !SDL_GamepadConnected(pad)) {
            SDL_CloseGamepad(pad);
            pad = nullptr;
        }
        if (!pad) {
            int count = 0;
            SDL_JoystickID *ids = SDL_GetGamepads(&count);
            if (count > 0) {
                pad = SDL_OpenGamepad(ids[0]);
                std::fprintf(stderr, "[check] gamepad '%s'\n", pad ? SDL_GetGamepadName(pad) : SDL_GetError());
            }
            SDL_free(ids);
        }
        float r = 0.05f, g = 0.2f, b = 0.3f, x = 0.0f, y = 0.0f;
        if (pad) {
            if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH)) g = 0.8f;
            if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST)) r = 0.8f;
            if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST)) b = 0.9f;
            if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_NORTH)) { r = 0.9f; g = 0.8f; }
            if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000) r = g = b = 0.6f;
            x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX) / 32767.0f;
            y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) / 32767.0f;
            r = SDL_clamp(r + x * 0.3f, 0.0f, 1.0f);
            b = SDL_clamp(b + y * 0.3f, 0.0f, 1.0f);
            const bool quit = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START) &&
                              SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK);
            if (!quit) quit_since = 0;
            else if (!quit_since) quit_since = SDL_GetTicks();
            else if (SDL_GetTicks() - quit_since > 2000) return 0;
        }
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(device);
        SDL_GPUTexture *target = nullptr;
        Uint32 w = 0, h = 0;
        if (cmd && SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &target, &w, &h) && target) {
            SDL_GPUColorTargetInfo info{};
            info.texture = target;
            info.clear_color = SDL_FColor{r, g, b, 1.0f};
            info.load_op = SDL_GPU_LOADOP_CLEAR;
            info.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &info, 1, nullptr);
            SDL_EndGPURenderPass(pass);
        }
        if (cmd) SDL_SubmitGPUCommandBuffer(cmd);
        ++frames;
        if (SDL_GetTicks() - last_report >= 5000) {
            std::fprintf(stderr, "[check] %llu frames in 5 s, swapchain %ux%u\n", (unsigned long long)frames, w, h);
            frames = 0;
            last_report = SDL_GetTicks();
        }
    }
}
