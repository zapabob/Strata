#pragma once
// Included in the private CUDA namespace and in the decision tests.
// A page is the atomic unit for eviction. For p>C the derivative of
// C*log2(1+p/C) is <1, so a new page needs at most one slot.
inline size_t log_page_budget(size_t p, int c) {
    if (p<=size_t(c)) return p;
    return std::min(p,static_cast<size_t>(std::ceil(c*std::log2(1.+double(p)/c))));
}
