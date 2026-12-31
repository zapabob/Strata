// SPDX-License-Identifier: MIT
// include/strata/spec/pack_bpe_adapter.hpp - C++20 TokenizerCodec adapter for strata::spec::PackBpeCodec.
#pragma once

#include "strata/spec/pack_bpe_codec.hpp"
#include "strata/spec/unified_spec_cpp20.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace strata::spec {

/// Adapts PackBpeCodec to the C++20 TokenizerCodec concept without owning the codec.
class PackBpeTokenizerAdapter {
public:
    explicit PackBpeTokenizerAdapter(const PackBpeCodec& codec) noexcept : codec_(codec) {}

    bool decode(std::span<const int32_t> ids, std::string& utf8_out) const {
        if (!codec_.ready()) return false;
        return codec_.decode(ids.data(), ids.size(), utf8_out);
    }

    bool encode(std::string_view text, std::vector<int32_t>& ids_out) const {
        if (!codec_.ready()) return false;
        return codec_.encode(text.data(), text.size(), ids_out);
    }

private:
    const PackBpeCodec& codec_;
};

static_assert(TokenizerCodec<PackBpeTokenizerAdapter>);

} // namespace strata::spec
