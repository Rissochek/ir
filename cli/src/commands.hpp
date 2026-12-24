#pragma once

#include <cstddef>
#include <string>

#include "ir/text/tokenizer.hpp"

namespace ir {

int run_index(const std::string& corpus_path, const std::string& output_dir,
              const std::string& work_dir, const TokenizerOptions& tokenizer_options,
              bool compressed);

int run_search(const std::string& index_dir, const std::string& query, std::size_t limit,
               const TokenizerOptions& tokenizer_options);

int run_search_batch(const std::string& index_dir, const std::string& queries_path,
                     std::size_t limit, const TokenizerOptions& tokenizer_options);


int run_norms(const std::string& index_dir);


int run_info(const std::string& index_dir);


int run_rank(const std::string& index_dir, const std::string& query, std::size_t limit,
             const TokenizerOptions& tokenizer_options);

}
