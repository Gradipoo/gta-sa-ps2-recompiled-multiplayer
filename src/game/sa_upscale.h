// [sa] Upscaling settings and the `upscale` control command (sa_upscale.cpp, docs/UPSCALING.md).
#pragma once

#include <string>

namespace gtasa::upscale
{
    // F2 Image > Upscaling (core::upscale::registerSettings: display.upscaler, display.upscale_sharpness, display.render_pct) and
    // Display > Pacing: frame generation, Reflex, Low latency, the base frame rate guard
    void registerSettings();
    // `upscale [off|fsr1|metalfx|...|sharp N|pct N|time 0|1]`: what runs, its sizes and GPU time (core/display/upscale_settings.h;
    // main thread, once)
    void installUpscaleCommand();
    // core::host::upscaleVerb / upscaleReport / upscaleUsage (sa_core_host.cpp): the frame generation verbs and reply words
    bool hostVerb(const std::string &verb, const std::string &rest);
    std::string hostReport();
    std::string hostUsage();

    // [sa] P3: DLSS Frame Generation (display.framegen; Windows builds with SA_STREAMLINE). The multiplier set (0 off, 2..4);
    // Reflex's limit for the real frames from the frame cap (call when display.frame_cap changes); display.frame_interp turned
    // on (frame generation goes off); the FPS counter's numbers while it runs (false: not running).
    int frameGenMultiplier();
    // [sa] The base frame rate guard holds frame generation off now (display.framegen_min_fps; the setting stays), and the display's
    // refresh rate the output limiter / the counter use
    bool frameGenHeldOff();
    // Vulkan frame generation is switched on: V-sync is ignored (the swapchain presents immediate); the V-sync row says so
    // (SA_FG_VSYNC_UI=0: the old silent row)
    bool frameGenForcesVsyncOff();
    double displayHzUsed();
    // The output limiter's interval for the real frames now (microseconds, 0: none) and the `upscale` reply's policy summary
    unsigned frameGenOutputLimitUs();
    void applyFrameLimit();
    void frameInterpChanged(bool on);
    void frameGenWatch(); // [sa] M1: turns frame generation off, with a message, when the device says the GPU cannot afford it
    bool frameGenFps(double &shown, double &real, int &multiplier, const char *&name); // name: "DLSS" / "MetalFX"
}
