#include "check.h"

#include "consumer/api.h"
#include "consumer/batch_decode.h"
#include "consumer/color_rgb.h"
#include "consumer/matrix.h"
#include "emit/colors.h"
#include "emit/draw_batch.h"
#include "protocol/draw_wire.h"
#include "runtime/eval.h"
#include "runtime/machine.h"
#include "syntax/script.h"

using namespace pixil;
using namespace pixil::consumer;

namespace {

WireColor must_color(const Value& v) { return color_from_value(v); }

}  // namespace

TEST(true_color_hex_resolve) {
    auto a = must_color(Value::str("#FF8800"));
    CHECK_EQ(int(a.r), 255);
    CHECK_EQ(int(a.g), 136);
    CHECK_EQ(int(a.b), 0);
    auto b = must_color(Value::str("#ff8800"));
    CHECK_EQ(int(b.r), 255);
    CHECK_EQ(int(b.g), 136);
    CHECK_EQ(int(b.b), 0);
    CHECK_THROWS(color_from_value(Value::str("#F80")));
    CHECK_THROWS(color_from_value(Value::str("#FF880")));
    CHECK_THROWS(color_from_value(Value::str("FF8800")));
    CHECK_THROWS(color_from_value(Value::str("#GG0000")));
    auto sent = must_color(Value::str("#000001"));
    CHECK_EQ(int(sent.r), 0);
    CHECK_EQ(int(sent.g), 0);
    CHECK_EQ(int(sent.b), 0);
    CHECK(!sent.transparent);
}

TEST(true_color_rgb_builtin) {
    SymbolTable symbols;
    Script script = parse_script(
        "v_a = rgb(255, 136, 0)\n"
        "v_b = rgb(-10, 300, 127.6)\n"
        "v_ok = (v_a == \"#FF8800\")\n");
    resolve_script(script, symbols);
    Machine machine(symbols);
    machine.run(script, {});
    CHECK_EQ(machine.env.slots[static_cast<size_t>(symbols.find("v_a"))].as_str(), std::string("#FF8800"));
    CHECK_EQ(machine.env.slots[static_cast<size_t>(symbols.find("v_b"))].as_str(), std::string("#00FF80"));
    CHECK(machine.env.slots[static_cast<size_t>(symbols.find("v_ok"))].as_bool());

    SymbolTable symbols2;
    Script bad = parse_script("v_x = rgb(1, 2)\n");
    CHECK_THROWS(resolve_script(bad, symbols2));
}

TEST(true_color_named_spectral_roundtrip) {
    auto blue = must_color(Value::str("blue"));
    CHECK_EQ(int(blue.r), 0);
    CHECK_EQ(int(blue.g), 0);
    CHECK_EQ(int(blue.b), 255);
    auto s20 = spectral_rgb(20);
    CHECK_EQ(int(s20.r), 200);
    CHECK_EQ(int(s20.g), 255);
    CHECK_EQ(int(s20.b), 0);
}

TEST(true_color_draw_batch_layouts) {
    DrawBatch batch;
    CHECK(batch.append("plot", {Value::integer(10), Value::integer(32), Value::str("#FF8800")}));
    CHECK_EQ(batch.bytes().size(), wire::kSizePlot);
    CHECK_EQ(int(batch.bytes()[0]), int(wire::OP_PLOT));
    CHECK_EQ(int(batch.bytes()[5]), 255);  // r at color offset (after op+x+y)
    CHECK_EQ(int(batch.bytes()[6]), 136);
    CHECK_EQ(int(batch.bytes()[7]), 0);
    CHECK_EQ(int(batch.bytes()[8]), 0);  // flags

    batch.clear();
    CHECK(batch.append("draw_line", {Value::integer(0), Value::integer(0), Value::integer(10), Value::integer(10),
                                     Value::str("white")}));
    CHECK_EQ(batch.bytes().size(), wire::kSizeLine);

    batch.clear();
    CHECK(batch.append("draw_rectangle", {Value::integer(1), Value::integer(1), Value::integer(4), Value::integer(4),
                                          Value::str("red"), Value::integer(100), Value::boolean(true)}));
    CHECK_EQ(batch.bytes().size(), wire::kSizeRect);

    batch.clear();
    CHECK(batch.append("draw_circle", {Value::integer(32), Value::integer(32), Value::integer(5), Value::str("cyan")}));
    CHECK_EQ(batch.bytes().size(), wire::kSizeCircle);
}

TEST(true_color_consumer_intensity_and_sentinel) {
    MatrixApi api(make_headless_matrix());
    ColorArg navy = ColorArg::rgb(0, 0, 128);
    Rgb dim = resolve_color(navy, 1);
    CHECK_EQ(int(dim.r), 0);
    CHECK_EQ(int(dim.g), 0);
    CHECK_EQ(int(dim.b), 0);  // not transparent sentinel
    CHECK(!is_transparent(dim));

    Rgb half = resolve_color(ColorArg::rgb(200, 100, 50), 50);
    CHECK_EQ(int(half.r), 100);
    CHECK_EQ(int(half.g), 50);
    CHECK_EQ(int(half.b), 25);

    Rgb full0 = resolve_color(ColorArg::rgb(10, 20, 30), 0);
    // intensity 0 still scales to 0 visually via scale(); draw_batch maps byte 0→100 separately
    CHECK_EQ(int(full0.r), 0);

    api.execute_command("plot(10, 10, #FF8800, 100, 80, fade)");
    CHECK(api.fingerprint() != "empty");
}

TEST(true_color_reserved_flag_rejected) {
    std::vector<uint8_t> rec(20, 0);
    rec[4] = 255;
    rec[5] = 0;
    rec[6] = 0;
    rec[7] = 0x02;  // reserved bit
    rec[8] = 100;
    rec[9] = rec[10] = rec[11] = rec[12] = 0xff;
    MatrixApi api(make_headless_matrix());
    api.begin_frame(false);
    bool threw = false;
    try {
        api.plot_batch_bytes(rec);
    } catch (const std::exception& e) {
        threw = true;
        CHECK(std::string(e.what()).find("reserved color flag") != std::string::npos);
    }
    CHECK(threw);
}

TEST(true_color_text_and_sprite_hex) {
    MatrixApi api(make_headless_matrix());
    api.execute_command("plot(5, 5, #00FF00, 100)");
    CHECK(api.fingerprint() != "empty");
    api.execute_command("define_sprite(dot, 2, 2)");
    api.execute_command("sprite_draw(dot, plot, 0, 0, \"#FF0000\", 50)");
    api.execute_command("endsprite");
    // Sprite bake path accepts quoted hex; fingerprint is drawing-buffer only.
    api.execute_command("begin_frame(false)");
    api.execute_command("plot(6, 6, #FF0000, 50)");
    api.execute_command("show_sprite(dot, 5, 5, 0, 0, 0)");
    api.execute_command("end_frame");
    CHECK(api.fingerprint() != "empty");
}

TEST(true_color_script_inline_rgb) {
    std::vector<std::string> cmds;
    SymbolTable symbols;
    Script script = parse_script(
        "begin_frame(false)\n"
        " plot(10, 10, rgb(255, 136, 0), 100)\n"
        " plot(11, 11, \"#ff8800\", 50)\n"
        "end_frame\n");
    resolve_script(script, symbols);
    Machine machine(symbols);
    RunOptions opt;
    opt.emit = [&](std::string_view c) { cmds.emplace_back(c); };
    machine.run(script, opt);
    CHECK(cmds.size() >= 3);
    // In-frame plot packs into draw_batch; ensure session completed.
    CHECK_EQ(cmds.back(), "end_frame");
}
