#pragma once

#include <string_view>

namespace strata::muse_glimmer {

enum class Runner { research, image, conflict };

// Both runners accept --model, --serve and Q4D4 inputs. Only the image runner
// interprets --gpus as a count. A bare number also works as a research GPU
// ordinal, so it cannot disambiguate old command lines on its own.
inline Runner choose_runner(int argc, const char* const* argv) {
    bool image = false, research = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--glimmer-image") {
            if (i != 1) return Runner::conflict;
            image = true;
        } else if (arg == "--gpus" && i + 1 < argc) {
            const std::string_view ids(argv[++i]);
            if (ids.find_first_of(",:") != std::string_view::npos) research = true;
        } else if (arg == "--device" || arg == "--gpu" || arg == "--ram-budget-mib" ||
                   arg == "--reserve-mib" || arg == "--vram-budget-mib" || arg == "--vram-only" ||
                   arg == "--julietta-draft" || arg == "--julietta-engram" || arg == "--julietta-layer0" ||
                   arg == "--muse-log-pages" || arg == "--tokens" || arg == "--native" ||
                   arg == "--trace-logits" || arg == "--dump-logits" || arg == "--n" ||
                   arg == "--fast-weight-kv" || arg == "--fast-weight-kv-mib" ||
                   arg == "--fast-weight-anchors" || arg == "--host-map-embedding" ||
                   arg == "--nvme-dir" || arg == "--expert-overlay" || arg == "--print-placement" ||
                   arg == "--list-devices" || arg == "--engram" || arg == "--ngram-table") {
            research = true;
        } else if (arg == "--mmproj" || arg == "--vision-mode" || arg == "--glimmer-lookahead" ||
                   arg == "--jobs" || arg == "--jobs-out" || arg == "--serve-stdio" ||
                   arg == "--parallel" || arg == "--kv" || arg == "--info" || arg == "--tp" ||
                   arg == "--draft" || arg == "--draft-k" || arg == "--drafting" ||
                   arg == "--batch" || arg == "--slot-cache-mib" || arg == "--export-tokenizer" ||
                   arg == "--resident-kv" || arg.substr(0, 14) == "--resident-kv=") {
            image = true;
        }
    }
    if (image && research) return Runner::conflict;
    return image ? Runner::image : Runner::research;
}

} // namespace strata::muse_glimmer
