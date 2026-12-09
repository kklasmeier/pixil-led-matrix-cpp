// Draw-batch / plot-batch wire layouts shared by producer emit and consumer decode.
// Wire layout only — no color names or script syntax.
#pragma once

#include <cstddef>
#include <cstdint>

namespace pixil::wire {

inline constexpr uint16_t kDrawWireVersion = 2;

// Color flags byte: bit 0 = transparent; bits 1–7 reserved (must be 0).
inline constexpr uint8_t kColorFlagTransparent = 0x01;
inline constexpr uint8_t kColorFlagReservedMask = 0xFE;

enum DrawOp : uint8_t {
    OP_PLOT = 1,
    OP_LINE = 2,
    OP_RECT = 3,
    OP_CIRCLE = 4,
    OP_POLYGON = 5,
    OP_ELLIPSE = 6,
    OP_ARC = 7,
    OP_SET_LAYER = 8,
    OP_CLEAR_LAYER = 9,
};

// Record sizes include the leading op byte (except plot_batch, which has no op).
inline constexpr size_t kSizePlot = 21;       // op + x:u16 y:u16 rgb+flags + inten + burnout + mode + pad6
inline constexpr size_t kSizeLine = 20;       // op + 4×u16 + rgb+flags + inten + burnout + mode + pad1
inline constexpr size_t kSizeRect = 20;       // op + 4×u16 + rgb+flags + inten + burnout + mode + fill + pad0
inline constexpr size_t kSizeCircle = 19;     // op + 3×u16 + rgb+flags + inten + burnout + mode + fill + pad1
inline constexpr size_t kSizePolygon = 25;    // op + 4×u16 + f32 + rgb+flags + inten + burnout + mode + fill + pad1
inline constexpr size_t kSizeEllipse = 25;
inline constexpr size_t kSizeArc = 25;
inline constexpr size_t kSizeLayer = 3;       // op + layer:u16
inline constexpr size_t kSizePlotBatchRec = 20;  // same as plot payload without op

// Offsets within the payload after the op byte (plot_batch: offset from record start).
inline constexpr size_t kPlotXY = 0;
inline constexpr size_t kPlotColor = 4;   // r,g,b,flags
inline constexpr size_t kPlotInten = 8;
inline constexpr size_t kPlotBurnout = 9;
inline constexpr size_t kPlotMode = 13;
inline constexpr size_t kPlotPad = 14;    // 6 bytes

inline constexpr size_t kLineColor = 8;
inline constexpr size_t kLineInten = 12;
inline constexpr size_t kLineBurnout = 13;
inline constexpr size_t kLineMode = 17;
inline constexpr size_t kLinePad = 18;  // 1 byte

inline constexpr size_t kRectColor = 8;
inline constexpr size_t kRectInten = 12;
inline constexpr size_t kRectBurnout = 13;
inline constexpr size_t kRectMode = 17;
inline constexpr size_t kRectFill = 18;
// zero pad

inline constexpr size_t kCircleColor = 6;
inline constexpr size_t kCircleInten = 10;
inline constexpr size_t kCircleBurnout = 11;
inline constexpr size_t kCircleMode = 15;
inline constexpr size_t kCircleFill = 16;
inline constexpr size_t kCirclePad = 17;  // 1 byte

inline constexpr size_t kPolyColor = 12;  // also ellipse/arc after 4×u16 + f32
inline constexpr size_t kPolyInten = 16;
inline constexpr size_t kPolyBurnout = 17;
inline constexpr size_t kPolyMode = 21;
inline constexpr size_t kPolyFill = 22;
inline constexpr size_t kPolyPad = 23;  // 1 byte

static_assert(kSizePlot == 21);
static_assert(kSizeLine == 20);
static_assert(kSizeRect == 20);
static_assert(kSizeCircle == 19);
static_assert(kSizePolygon == 25);
static_assert(kSizeEllipse == 25);
static_assert(kSizeArc == 25);
static_assert(kSizeLayer == 3);
static_assert(kSizePlotBatchRec == 20);

inline constexpr size_t record_size(uint8_t op) {
    switch (op) {
        case OP_PLOT:
            return kSizePlot;
        case OP_LINE:
            return kSizeLine;
        case OP_RECT:
            return kSizeRect;
        case OP_CIRCLE:
            return kSizeCircle;
        case OP_POLYGON:
            return kSizePolygon;
        case OP_ELLIPSE:
            return kSizeEllipse;
        case OP_ARC:
            return kSizeArc;
        case OP_SET_LAYER:
        case OP_CLEAR_LAYER:
            return kSizeLayer;
        default:
            return 0;
    }
}

}  // namespace pixil::wire
