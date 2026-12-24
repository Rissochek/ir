#pragma once

#include <cstdint>
#include <string>

namespace ir {

struct NormStats {
    std::uint32_t documents = 0;
    std::uint32_t terms = 0;
    std::uint64_t norms_size = 0;
    double seconds = 0.0;
    double average_norm = 0.0;
    double max_norm = 0.0;
};


bool compute_document_norms(const char* directory, NormStats* stats);

}
