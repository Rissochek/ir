#pragma once

#include <cstddef>
#include <cstdint>

#include "ir/ds/string_view.hpp"
#include "ir/ds/vector.hpp"
#include "ir/stats/zipf.hpp"

namespace ir {

struct ZipfPlotOptions {
    std::size_t width = 900;
    std::size_t height = 600;
    std::size_t rank_from = 1;
    std::size_t rank_to = 0;
    bool draw_fit = true;
    const char* title = "Закон Ципфа";
    const char* subtitle = "";
};


bool write_zipf_svg(const Vector<TermFrequency>& ranked, const ZipfFit& fit,
                    const ZipfPlotOptions& options, const char* path);

}
