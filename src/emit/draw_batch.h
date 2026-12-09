// draw_batch record packing. Layouts: protocol/draw_wire.h. See docs/COMMAND_DIALECT.md §draw_batch.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "protocol/draw_wire.h"
#include "runtime/value.h"

namespace pixil {

inline constexpr int kPanelWidth = 64;
inline constexpr int kPanelHeight = 64;

using wire::DrawOp;
using wire::OP_ARC;
using wire::OP_CIRCLE;
using wire::OP_CLEAR_LAYER;
using wire::OP_ELLIPSE;
using wire::OP_LINE;
using wire::OP_PLOT;
using wire::OP_POLYGON;
using wire::OP_RECT;
using wire::OP_SET_LAYER;

class DrawBatch {
public:
    // Appends one record for `cmd` ("plot", "mplot", "draw_line", ...) using the
    // positional argument layout of legacy pack_draw_op (after parameter type
    // conversion). Shapes fully off-panel append nothing. Returns true if appended.
    bool append(std::string_view cmd, const std::vector<Value>& args);

    bool empty() const { return bytes_.empty(); }
    size_t record_count() const { return records_; }
    const std::vector<uint8_t>& bytes() const { return bytes_; }
    void clear() {
        bytes_.clear();
        records_ = 0;
    }
    // `draw_batch("<base64>")` queue command.
    std::string command() const;

private:
    bool append_record(std::string_view cmd, const std::vector<Value>& args);

    std::vector<uint8_t> bytes_;
    size_t records_ = 0;
};

std::string base64_encode(const uint8_t* data, size_t len);

}  // namespace pixil
