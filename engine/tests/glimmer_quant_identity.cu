// Compile both readers together so an accidental namespace merge fails at build time.
#include "../src/nemochonk/nc_gguf.hpp"
#include "../src/glimmer/nc_kernels.cuh"
#include <type_traits>

namespace ncx = strata::nemochonk;
namespace quant = strata::nemochonk::glimmer_quant;
static_assert(!std::is_same_v<ncx::NcQuantType, quant::NcQuantType>);

int main() {
    quant::NcQuantType type{};
    if (!quant::nc_qtype_from_gguf(21, type) || type != quant::NcQuantType::IQ3_S) return 1;
    if (quant::glimmer_qtype_row_bytes(21, 9984) != 39 * 110) return 2;
    if (quant::glimmer_qtype_row_bytes(21, 9983) != 0) return 3;
    if (!quant::nc_qtype_from_gguf(23, type) || type != quant::NcQuantType::IQ4_XS) return 4;
    ncx::NcQuantType other{};
    return ncx::nc_qtype_from_gguf(12, other) && other == ncx::NcQuantType::Q4_K ? 0 : 5;
}
