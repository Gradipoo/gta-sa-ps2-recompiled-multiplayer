// San Andreas' half of core/host.h: what the shared code of src/core asks of its game.
#include "core/host.h"

#include "game/sa_bugshot.h"
#include "game/sa_glyphs.h"
#include "game/sa_trainer.h"
#include "game/sa_upscale.h"

#include "runtime/gs/gs_hw.h"
#include "util/sa_game_info.h"

namespace core::host
{
    const core::GameInfo &game() { return gtasa::kGameInfo; }
    bool keyboardInUse() { return core::prompts::active() == core::prompts::Device::Keyboard; }
    void sayFor(const std::string &text, float seconds) { gtasa::trainer::showToast(text, seconds); }
    // the keys bound to what that button does for CJ now (on foot, in a vehicle, in a menu): sa_glyphs.cpp keyFor
    std::string promptKeyName(core::prompts::Button b) { return gtasa::glyphs::keyboardName(b); }
    std::string promptTouchWord(core::prompts::Button b)
    {
        using core::prompts::Button;
        return b == Button::Start ? "Pause" : b == Button::Select ? "Camera" : "";
    }

    // the problem capture (core/capture/problem_capture.h): what state.txt says about San Andreas is sa_bugshot.cpp
    std::string capturesRoot() { return gtasa::bugshot::captureRootFolder(); }
    std::string problemState(const std::string &reason) { return gtasa::bugshot::stateHead(reason); }
    std::vector<std::string> problemCommands() { return gtasa::bugshot::stateCommands(); }
    std::string problemAnswers(const std::vector<std::pair<std::string, std::string>> &answers) { return gtasa::bugshot::answersText(answers); }
    std::string problemLog() { return gtasa::bugshot::stderrLogBlock(); }
    std::shared_ptr<const void> problemSnapshot() { return gtasa::bugshot::jitterSnapshot(); }
    std::string problemFiles(const std::shared_ptr<const void> &snapshot, const std::string &dir, long long pressNs)
    {
        return gtasa::bugshot::writeJitter(snapshot, dir, pressNs);
    }
    void problemFolderMade(const std::string &) {} // San Andreas adds no file at that moment (jitter_history.csv comes with problemFiles)
    void problemSaved(const std::string &dir) { gtasa::bugshot::toastSaved(dir); }
    unsigned long long gameFrameCount() { return gtasa::bugshot::countGameFrames(); }

    // the upscaler (core/display/upscale_settings.h): frame generation is sa_upscale.cpp
    void sayNotice(const std::string &text) { gtasa::trainer::notify(text); }
    bool upscaleJitters(rhi::UpscalerKind) { return true; }
    void setRenderPercent(int percent) { gsHwSetRenderPercent(percent); }
    bool upscaleVerb(const std::string &verb, const std::string &rest) { return gtasa::upscale::hostVerb(verb, rest); }
    std::string upscaleReport() { return gtasa::upscale::hostReport(); }
    std::string upscaleUsage() { return gtasa::upscale::hostUsage(); }
}
