#pragma once

#include <string>

#include "consumer/api.h"

namespace pixil::consumer {

struct ConsumerOptions {
    bool headless = false;
    std::string record_path;
    // 0 → use kInboxCapacity / kInboxByteCapacity defaults.
    size_t inbox_capacity = 0;
    size_t inbox_byte_capacity = 0;
};

// Runs until shutdown / data EOF. Returns process exit code.
int run_consumer(MatrixApi& api, const ConsumerOptions& opts);

}  // namespace pixil::consumer
