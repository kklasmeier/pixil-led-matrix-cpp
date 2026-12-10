#include "runtime/machine.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iostream>
#include <memory>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "emit/colors.h"
#include "runtime/python_ops.h"
#include "syntax/parser.h"

namespace pixil {

namespace {

struct BreakLoop {};

const std::unordered_set<std::string> kDrawCommands = {
    "plot", "mplot", "draw_line", "draw_rectangle", "draw_circle", "draw_polygon", "draw_ellipse", "draw_arc",
};

// Drawing commands accepted inside define_sprite...endsprite (regex_patterns.py).
const std::unordered_set<std::string> kSpriteDraws = {
    "plot", "mplot", "draw_line", "draw_rectangle", "draw_circle", "draw_polygon", "draw_ellipse", "draw_arc", "clear",
};

const std::unordered_set<std::string> kSpriteOps = {"show_sprite", "move_sprite", "hide_sprite"};

int64_t rounded_int(const Value& v) {
    Value r = py_round(v);
    if (r.is_int()) return r.as_int();
    if (r.is_float()) return static_cast<int64_t>(r.as_float());
    throw PixilError(ErrorKind::Type, std::string("cannot round ") + v.type_name());
}

// Argument types from legacy parameter_types + param_bounds. Commands not in the
// table pass each value through py_str.
enum class Arg { Int, Float, Color, Intensity, Burnout, Str, Text, Font, Bool };

const std::unordered_map<std::string, std::vector<Arg>> kArgTypes = {
    {"plot", {Arg::Int, Arg::Int, Arg::Color, Arg::Intensity, Arg::Burnout, Arg::Str}},
    {"mplot", {Arg::Int, Arg::Int, Arg::Color, Arg::Intensity, Arg::Burnout, Arg::Str}},
    {"draw_line", {Arg::Int, Arg::Int, Arg::Int, Arg::Int, Arg::Color, Arg::Intensity, Arg::Burnout, Arg::Str}},
    {"draw_rectangle",
     {Arg::Int, Arg::Int, Arg::Int, Arg::Int, Arg::Color, Arg::Intensity, Arg::Bool, Arg::Float, Arg::Str}},
    {"draw_circle", {Arg::Int, Arg::Int, Arg::Int, Arg::Color, Arg::Intensity, Arg::Bool, Arg::Float, Arg::Str}},
    {"draw_polygon",
     {Arg::Int, Arg::Int, Arg::Int, Arg::Int, Arg::Color, Arg::Intensity, Arg::Float, Arg::Bool, Arg::Float, Arg::Str}},
    {"draw_ellipse",
     {Arg::Int, Arg::Int, Arg::Int, Arg::Int, Arg::Color, Arg::Intensity, Arg::Bool, Arg::Float, Arg::Float, Arg::Str}},
    {"draw_arc",
     {Arg::Int, Arg::Int, Arg::Int, Arg::Int, Arg::Float, Arg::Color, Arg::Intensity, Arg::Bool, Arg::Float, Arg::Str}},
    {"draw_text",
     {Arg::Int, Arg::Int, Arg::Text, Arg::Font, Arg::Int, Arg::Color, Arg::Intensity, Arg::Str, Arg::Str}},
    {"clear_text", {Arg::Int, Arg::Int}},
    {"define_sprite", {Arg::Str, Arg::Int, Arg::Int}},
    {"show_sprite", {Arg::Str, Arg::Float, Arg::Float, Arg::Int, Arg::Int, Arg::Int}},
    {"move_sprite", {Arg::Str, Arg::Float, Arg::Float, Arg::Int, Arg::Int, Arg::Int}},
    {"hide_sprite", {Arg::Str, Arg::Int}},
    {"dispose_sprite", {Arg::Str, Arg::Int}},
    {"set_layer", {Arg::Int}},
    {"clear_layer", {Arg::Int}},
    {"delete_layer", {Arg::Int}},
    {"hide_layer", {Arg::Int}},
    {"show_layer", {Arg::Int}},
    {"reorder_layer", {Arg::Int, Arg::Int}},
    {"set_sprite_layer", {Arg::Str, Arg::Int, Arg::Int}},
    {"set_sprite_z", {Arg::Str, Arg::Int, Arg::Int}},
    {"set_sprite_scale", {Arg::Str, Arg::Float, Arg::Int, Arg::Float}},
    {"set_sprite_angle", {Arg::Str, Arg::Float, Arg::Int}},
    {"set_sprite_tilt", {Arg::Str, Arg::Float, Arg::Float, Arg::Int}},
    {"set_sprite_flip", {Arg::Str, Arg::Int, Arg::Int}},
    {"set_sprite_anchor", {Arg::Str, Arg::Int, Arg::Int}},
    {"set_sprite_transform", {Arg::Str, Arg::Float, Arg::Float, Arg::Int, Arg::Float, Arg::Float, Arg::Int}},
    {"reset_sprite_transform", {Arg::Str, Arg::Int}},
    {"sprite_back_cel", {Arg::Str, Arg::Int}},
};

// format_numeric_for_display: a whole-number float shows as an int.
std::string display_text(const Value& v) {
    if (v.is_float() && std::isfinite(v.as_float()) && v.as_float() == std::trunc(v.as_float())) {
        return py_str(py_int(v));
    }
    return py_str(v);
}

std::string quoted(const std::string& s) {
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') return s;
    return "\"" + s + "\"";
}

// convert_to_type('bool'): a string is true only when it is "true".
bool param_bool(const Value& v) {
    if (v.is_bool()) return v.as_bool();
    if (v.is_str()) {
        std::string s = v.as_str();
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s == "true";
    }
    if (v.is_none()) return false;
    return truthy(v);
}

std::string format_arg(Arg type, const Value& v) {
    switch (type) {
        case Arg::Int: return std::to_string(rounded_int(v));
        case Arg::Float:
            // A non-negative integer literal stays "0". A minus sign misses that
            // fast path, so -30 is formatted as a float: "-30.0".
            if (v.is_int() && v.as_int() >= 0) return std::to_string(v.as_int());
            return py_float_repr(v.to_double());
        case Arg::Color:
            // Text emit historically clamped spectral numbers; batch packing still
            // validates via color_from_value (ints outside 0..99 error).
            if (v.is_str()) return format_color_token(color_from_value(v));
            return format_color_token(
                spectral_rgb(static_cast<int>(std::clamp<int64_t>(rounded_int(v), 0, 99))));
        case Arg::Intensity: return std::to_string(std::clamp<int64_t>(rounded_int(v), 0, 100));
        case Arg::Bool: return param_bool(v) ? "true" : "false";
        case Arg::Burnout: {
            double d = v.to_double();
            if (d == -1.0) return "-1";
            if (d < 0.0) d = 0.0;
            if (std::isfinite(d) && d == std::trunc(d)) return std::to_string(static_cast<long long>(d));
            return py_float_repr(d);
        }
        case Arg::Str: return py_str(v);
        case Arg::Text: return quoted(display_text(v));
        case Arg::Font: return quoted(py_str(v));
    }
    return py_str(v);
}

// _format_sprite_draw_arg: quote empty strings, identifiers, and anything with a letter.
// "true" and "white" become "\"true\"" and "\"white\""; "11" stays 11.
bool sprite_arg_needs_quotes(const std::string& s) {
    if (s.empty()) return true;
    for (unsigned char c : s) {
        if (std::isalpha(c)) return true;
    }
    unsigned char first = static_cast<unsigned char>(s[0]);
    if (!(std::isalpha(first) || first == '_')) return false;
    for (unsigned char c : s) {
        if (!(std::isalnum(c) || c == '_')) return false;
    }
    return true;
}

std::string quote_sprite_arg(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '\\' || c == '"') out.push_back('\\');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::string format_sprite_draw(const std::string& sprite, const std::string& cmd, const std::vector<Value>& args) {
    const std::string emit_name = cmd == "mplot" ? "plot" : cmd;
    auto types = kArgTypes.find(emit_name);
    std::string out = "sprite_draw(" + sprite + ", " + emit_name;
    for (size_t i = 0; i < args.size(); ++i) {
        out += ", ";
        std::string text = (types != kArgTypes.end() && i < types->second.size())
                               ? format_arg(types->second[i], args[i])
                               : py_str(args[i]);
        if (sprite_arg_needs_quotes(text)) text = quote_sprite_arg(text);
        out += text;
    }
    out += ")";
    return out;
}

std::string trim_ws(std::string s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool print_expr_evaluates(const std::string& expr) {
    return expr.find_first_of("[]+-*/()") != std::string::npos;
}

// Legacy print f-strings: evaluate brace expressions, and leave {name} when that fails.
std::string interpolate_print(const std::string& body, Env& env) {
    std::string out;
    size_t i = 0;
    while (i < body.size()) {
        size_t lb = body.find('{', i);
        if (lb == std::string::npos) {
            out += body.substr(i);
            break;
        }
        out += body.substr(i, lb - i);
        size_t rb = body.find('}', lb);
        if (rb == std::string::npos) {
            out += body.substr(lb);
            break;
        }
        std::string expr = trim_ws(body.substr(lb + 1, rb - lb - 1));
        bool wrote = false;
        if (print_expr_evaluates(expr) || expr.rfind("v_", 0) == 0) {
            try {
                ExprPtr tree = parse_expression(expr, 0);
                resolve(*tree, env.symbols);
                env.ensure_slots();
                out += py_str(eval(*tree, env));
                wrote = true;
            } catch (const PixilError&) {
                out += "{" + expr + "}";
                wrote = true;
            }
        }
        if (!wrote) out += expr;
        i = rb + 1;
    }
    return out;
}

void render_print(const std::string& content, Env& env) {
    if (content.size() >= 3 && content[0] == 'f' && (content[1] == '"' || content[1] == '\'')) {
        char q = content[1];
        if (content.back() == q) {
            std::cout << interpolate_print(content.substr(2, content.size() - 3), env) << '\n';
            return;
        }
    }
    std::string text = content;
    while (!text.empty() && (text.front() == '"' || text.front() == '\'')) text.erase(text.begin());
    while (!text.empty() && (text.back() == '"' || text.back() == '\'')) text.pop_back();
    std::cout << text << '\n';
}

std::string format_command(const std::string& name, const std::vector<Value>& args);

const PixArray& numeric_array(const Value& v, std::string_view what) {
    if (!v.is_array() || v.as_array()->type != ArrayType::Numeric) {
        throw PixilError(ErrorKind::Value, std::string(what) + " must be a numeric array");
    }
    return *v.as_array();
}

int64_t count_value(const Value& v) {
    Value n = py_int(v);
    if (!n.is_int()) throw PixilError(ErrorKind::Value, "count is out of range");
    return n.as_int();
}

// draw_lines packs one draw_line per segment. Inside a frame the endpoints stay
// raw so the batch rounds them, which is what pack_line_record does.
void expand_draw_lines(const std::vector<Value>& args, bool in_frame, DrawBatch& batch,
                       const std::function<void(std::string)>& emit_text) {
    if (args.size() < 5) throw PixilError(ErrorKind::Value, "draw_lines needs endpoints and a color");
    const PixArray& x0 = numeric_array(args[0], "draw_lines x0");
    const PixArray& y0 = numeric_array(args[1], "draw_lines y0");
    const PixArray& x1 = numeric_array(args[2], "draw_lines x1");
    const PixArray& y1 = numeric_array(args[3], "draw_lines y1");
    int64_t n = static_cast<int64_t>(x0.data.size());
    n = std::min(n, static_cast<int64_t>(y0.data.size()));
    n = std::min(n, static_cast<int64_t>(x1.data.size()));
    n = std::min(n, static_cast<int64_t>(y1.data.size()));
    const PixArray* inten = nullptr;
    Value scalar = Value::integer(100);
    if (args.size() >= 6) {
        if (args[5].is_array()) inten = &numeric_array(args[5], "draw_lines intensity");
        else scalar = args[5];
    }
    if (args.size() >= 7) n = std::min(n, count_value(args[6]));
    if (n < 0) n = 0;
    for (int64_t i = 0; i < n; ++i) {
        auto at = [&](const PixArray& a) { return a.data[static_cast<size_t>(i)]; };
        Value bright = inten != nullptr ? at(*inten) : scalar;
        if (in_frame) {
            batch.append("draw_line", {at(x0), at(y0), at(x1), at(y1), args[4], bright});
        } else {
            emit_text(format_command(
                "draw_line", {py_int(at(x0)), py_int(at(y0)), py_int(at(x1)), py_int(at(y1)), args[4], py_int(bright)}));
        }
    }
}

std::string sprite_xform_key(const Value& name_v, int64_t instance) {
    std::string name = py_str(name_v);
    if (name.size() >= 2 && name.front() == '"' && name.back() == '"') name = name.substr(1, name.size() - 2);
    return name + "#" + std::to_string(instance);
}

float clamp_scale_arg(double s) {
    if (s < 0.0) s = -s;
    if (s < 0.1) return 0.1f;
    if (s > 8.0) return 8.f;
    return static_cast<float>(s);
}

// move_sprites packs instance ids 0..n-1. A following array is cel, then z.
// A number in either slot is the count. Subpixel moves used when that instance has a transform.
void expand_move_sprites(const std::vector<Value>& args, bool in_frame, SpriteBatch& sprites,
                         const std::function<void(std::string)>& emit_text,
                         const std::function<bool(const Value&, int64_t)>& needs_sub) {
    if (args.size() < 3) throw PixilError(ErrorKind::Value, "move_sprites needs a name, x, and y");
    const PixArray& x = numeric_array(args[1], "move_sprites x");
    const PixArray& y = numeric_array(args[2], "move_sprites y");
    const PixArray* cel = nullptr;
    const PixArray* z = nullptr;
    bool have_count = false;
    int64_t count = 0;
    size_t slot = 3;
    auto take_count = [&](const Value& v) {
        have_count = true;
        count = count_value(v);
    };
    if (slot < args.size()) {
        if (args[slot].is_array()) {
            cel = &numeric_array(args[slot], "move_sprites cel");
            ++slot;
            if (slot < args.size()) {
                if (args[slot].is_array()) {
                    z = &numeric_array(args[slot], "move_sprites z");
                    ++slot;
                    if (slot < args.size()) take_count(args[slot]);
                } else {
                    take_count(args[slot]);
                }
            }
        } else {
            take_count(args[slot]);
        }
    }
    int64_t n = std::min(static_cast<int64_t>(x.data.size()), static_cast<int64_t>(y.data.size()));
    if (have_count) n = std::min(n, count);
    if (n < 0) n = 0;
    for (int64_t i = 0; i < n; ++i) {
        std::vector<Value> one;
        one.push_back(args[0]);
        Value px = x.data[static_cast<size_t>(i)];
        Value py = y.data[static_cast<size_t>(i)];
        bool sub = needs_sub && needs_sub(args[0], i);
        if (!in_frame && !sub) {
            px = py_int(px);
            py = py_int(py);
        }
        one.push_back(px);
        one.push_back(py);
        one.push_back(Value::integer(i));
        if (cel != nullptr || z != nullptr) {
            one.push_back(cel != nullptr ? py_int(cel->data[static_cast<size_t>(i)]) : Value::integer(255));
        }
        if (z != nullptr) one.push_back(py_int(z->data[static_cast<size_t>(i)]));
        if (in_frame) sprites.append(sub ? "move_sprite_sub" : "move_sprite", one);
        else emit_text(format_command("move_sprite", one));
    }
}

std::string format_command(const std::string& name, const std::vector<Value>& args) {
    // Legacy emits no-arg commands as bare words: clear() becomes "clear".
    if (args.empty()) return name;
    auto types = kArgTypes.find(name);
    std::string out = name + "(";
    for (size_t i = 0; i < args.size(); ++i) {
        if (i) out += ", ";
        if (types != kArgTypes.end() && i < types->second.size()) out += format_arg(types->second[i], args[i]);
        else out += py_str(args[i]);
    }
    out += ")";
    return out;
}

}  // namespace

bool Machine::should_stop() const {
    if (stopped) return true;
    return opt_.stop_requested && opt_.stop_requested();
}

void Machine::emit(std::string cmd) {
    if (should_stop()) {
        stopped = true;
        return;
    }
    if (opt_.max_commands >= 0 && commands >= opt_.max_commands) {
        stopped = true;
        return;
    }
    if (opt_.emit) opt_.emit(cmd);
    ++commands;
    if (opt_.max_commands >= 0 && commands >= opt_.max_commands) stopped = true;
}

Value Machine::eval_arg(const Expr& expr) { return eval(expr, env); }

void Machine::pace_after_frame() {
    if (!opt_.pace || run_ahead_ || target_fps_ <= 0) return;
    using clock = std::chrono::steady_clock;
    const auto interval = std::chrono::duration_cast<clock::duration>(
        std::chrono::duration<double>(1.0 / target_fps_));
    const auto now = clock::now();
    if (next_frame_at_.time_since_epoch().count() != 0 && now < next_frame_at_) {
        while (!should_stop()) {
            const auto left = next_frame_at_ - clock::now();
            if (left <= clock::duration::zero()) break;
            auto slice = left;
            if (slice > std::chrono::milliseconds(5)) slice = std::chrono::milliseconds(5);
            std::this_thread::sleep_for(slice);
        }
        if (should_stop()) {
            stopped = true;
            return;
        }
    }
    next_frame_at_ = clock::now() + interval;
}

void Machine::pace_rest(double seconds) {
    if (!opt_.pace || run_ahead_ || seconds <= 0) return;
    using clock = std::chrono::steady_clock;
    const auto deadline =
        clock::now() + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(seconds));
    while (!should_stop() && clock::now() < deadline) {
        const auto left = deadline - clock::now();
        if (left <= clock::duration::zero()) break;
        auto slice = left;
        if (slice > std::chrono::milliseconds(10)) slice = std::chrono::milliseconds(10);
        std::this_thread::sleep_for(slice);
    }
    if (should_stop()) stopped = true;
    // A rest breaks the fps cadence — next end_frame starts a fresh interval.
    next_frame_at_ = {};
}

void Machine::sync_queue() {
    // Inside an open begin_frame/end_frame the batched draws are not sent yet,
    // so a fence waits only for everything queued before the frame began.
    if (opt_.sync) {
        opt_.sync();
    } else if (opt_.emit) {
        // Dry-run / unit tests: record the verb for traces without a live wait.
        opt_.emit("sync_queue");
    }
    if (should_stop()) {
        stopped = true;
        return;
    }
    // Same as after rest: restart the fps interval once the panel has caught up.
    next_frame_at_ = {};
}

void Machine::flush_frame_batches() {
    if (!in_frame_) return;
    if (!batch_.empty()) {
        frame_stream_.push_back(batch_.command());
        batch_.clear();
    }
    if (!sprites_.empty()) {
        frame_stream_.push_back(sprites_.command());
        sprites_.clear();
    }
}

bool Machine::sprite_needs_subpixel(const Value& name, int64_t instance) const {
    auto it = sprite_xforms_.find(sprite_xform_key(name, instance));
    return it != sprite_xforms_.end() && it->second.needs_subpixel();
}

void Machine::emit_sprite_transform(const std::string& name, int instance, const TrackedTransform& t) {
    std::vector<Value> args = {
        Value::str(name),
        Value::integer(instance),
        Value::real(t.scale_x),
        Value::real(t.scale_y),
        Value::real(t.angle),
        Value::real(t.tilt_x),
        Value::real(t.tilt_y),
        Value::integer(t.flags),
    };
    if (in_frame_) {
        sprites_.append("sprite_transform", args);
        return;
    }
    // Outside a frame: high-level text the consumer parse understands.
    int flip = (t.flags & 1) | (t.flags & 2);
    emit(format_command("set_sprite_transform",
                        {Value::str(name), Value::real(t.scale_x), Value::real(t.angle), Value::integer(instance),
                         Value::real(t.tilt_x), Value::real(t.tilt_y), Value::integer(flip)}));
    // Anchor is not part of set_sprite_transform; send separately.
    emit(format_command("set_sprite_anchor",
                        {Value::str(name), Value::integer((t.flags & 4) ? 1 : 0), Value::integer(instance)}));
    // Stretch: if scale_x != scale_y, follow up with scale.
    if (t.scale_x != t.scale_y) {
        emit(format_command("set_sprite_scale",
                            {Value::str(name), Value::real(t.scale_x), Value::integer(instance),
                             Value::real(t.scale_y)}));
    }
}

void Machine::finish_frame() {
    if (in_frame_) {
        emit(preserve_ ? "begin_frame(true)" : "begin_frame(false)");
        flush_frame_batches();
        for (const auto& cmd : frame_stream_) emit(cmd);
    }
    emit("end_frame");
    in_frame_ = false;
    preserve_ = false;
    current_layer_ = 0;
    batch_.clear();
    sprites_.clear();
    frame_stream_.clear();
    ++frames;
    if (opt_.max_frames >= 0 && frames >= opt_.max_frames) stopped = true;
    pace_after_frame();
}

void Machine::run(const Script& script, const RunOptions& options) {
    opt_ = options;
    // Per-script preamble: run-ahead on so a prior script that turned it off
    // cannot leave it off for the next playlist entry.
    run_ahead_ = true;
    next_frame_at_ = {};
    env.ensure_slots();
    run_list(script.body);
}

void Machine::run_list(const std::vector<StmtPtr>& body) {
    for (const auto& stmt : body) {
        if (should_stop()) {
            stopped = true;
            return;
        }
        run_stmt(*stmt);
    }
}

void Machine::run_stmt(const Stmt& stmt) {
    switch (stmt.kind) {
        case StmtKind::Assign:
            env.ensure_slots();
            env.slots[static_cast<size_t>(stmt.slot)] = eval(*stmt.expr, env);
            break;
        case StmtKind::CreateArray: {
            env.ensure_slots();
            Value n = py_int(eval(*stmt.expr, env));
            if (!n.is_int() || n.as_int() < 0) {
                throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": array size must be a non-negative integer");
            }
            auto arr = std::make_shared<PixArray>(static_cast<size_t>(n.as_int()),
                                                   stmt.string_array ? ArrayType::String : ArrayType::Numeric);
            env.slots[static_cast<size_t>(stmt.slot)] = Value::array(std::move(arr));
            break;
        }
        case StmtKind::ArrayAssign: {
            env.ensure_slots();
            Value& cell = env.slots[static_cast<size_t>(stmt.slot)];
            if (!cell.is_array()) {
                throw PixilError(ErrorKind::Type, "line " + std::to_string(stmt.line) + ": '" + stmt.name + "' is not an array");
            }
            array_store(*cell.as_array(), eval(*stmt.args[0], env), eval(*stmt.expr, env));
            break;
        }
        case StmtKind::Proc:
            procs_[stmt.name] = &stmt;
            break;
        case StmtKind::GridProgram:
            define_grid_program(*grids_, stmt.name, stmt.text);
            break;
        case StmtKind::FieldProgram:
            define_field_program(*grids_, stmt.name, stmt.text);
            break;
        case StmtKind::Import:
            import_module(stmt);
            break;
        case StmtKind::Call: {
            auto found = procs_.find(stmt.name);
            if (found == procs_.end()) {
                throw PixilError(ErrorKind::Name, "line " + std::to_string(stmt.line) + ": procedure '" + stmt.name + "' is not defined");
            }
            call_proc(stmt, *found->second);
            break;
        }
        case StmtKind::If:
            for (const auto& clause : stmt.clauses) {
                if (!clause.cond || truthy(eval(*clause.cond, env))) {
                    run_list(clause.body);
                    break;
                }
            }
            break;
        case StmtKind::For: {
            double start = eval(*stmt.args[0], env).to_double();
            double end = eval(*stmt.args[1], env).to_double();
            double step = eval(*stmt.args[2], env).to_double();
            if (step == 0.0) throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": for step is 0");
            double current = start;
            const double epsilon = 1e-10;
            env.ensure_slots();
            while ((step > 0 && current <= end + epsilon) || (step < 0 && current >= end - epsilon)) {
                if (should_stop()) {
                    stopped = true;
                    return;
                }
                env.slots[static_cast<size_t>(stmt.slot)] = Value::real(current);
                try {
                    run_list(stmt.body);
                } catch (const BreakLoop&) {
                    break;
                }
                current += step;
            }
            break;
        }
        case StmtKind::While: {
            while (truthy(eval(*stmt.expr, env))) {
                if (should_stop()) {
                    stopped = true;
                    return;
                }
                try {
                    run_list(stmt.body);
                } catch (const BreakLoop&) {
                    break;
                }
            }
            break;
        }
        case StmtKind::Break:
            throw BreakLoop();
        case StmtKind::BeginFrame:
            batch_.clear();
            sprites_.clear();
            frame_stream_.clear();
            in_frame_ = true;
            preserve_ = stmt.preserve;
            current_layer_ = 0;
            break;
        case StmtKind::EndFrame:
            finish_frame();
            break;
        case StmtKind::Command:
            run_command(stmt);
            break;
    }
}

void collect_assigned(const Stmt& stmt, std::set<int>& slots) {
    if (stmt.slot >= 0) slots.insert(stmt.slot);
    for (int param : stmt.params) slots.insert(param);
    for (const auto& clause : stmt.clauses) {
        for (const auto& child : clause.body) collect_assigned(*child, slots);
    }
    for (const auto& child : stmt.body) collect_assigned(*child, slots);
}

void Machine::call_proc(const Stmt& call, const Stmt& proc) {
    if (call.args.size() != proc.params.size()) {
        throw PixilError(ErrorKind::Type, "line " + std::to_string(call.line) + ": procedure '" + proc.name +
                                               "' takes " + std::to_string(proc.params.size()) +
                                               " argument(s), got " + std::to_string(call.args.size()));
    }
    // A procedure with no parameters keeps legacy global assignments.
    if (proc.params.empty()) {
        run_list(proc.body);
        return;
    }
    std::vector<Value> argv;
    argv.reserve(call.args.size());
    for (const auto& arg : call.args) argv.push_back(eval_arg(*arg));
    env.ensure_slots();
    std::set<int> locals;
    collect_assigned(proc, locals);
    std::vector<std::pair<int, Value>> saved;
    saved.reserve(locals.size());
    for (int slot : locals) saved.emplace_back(slot, env.slots[static_cast<size_t>(slot)]);
    for (size_t i = 0; i < proc.params.size(); ++i) {
        env.slots[static_cast<size_t>(proc.params[i])] = std::move(argv[i]);
    }
    struct Restore {
        Env& env;
        std::vector<std::pair<int, Value>> saved;
        ~Restore() {
            for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
                env.slots[static_cast<size_t>(it->first)] = std::move(it->second);
            }
        }
    } restore{env, std::move(saved)};
    run_list(proc.body);
}

void Machine::import_module(const Stmt& stmt) {
    const std::string& path = stmt.name;
    if (loaded_.count(path) != 0) return;
    const auto slash = path.rfind('/');
    const std::string prefix = slash == std::string::npos ? path : path.substr(slash + 1);
    const auto existing = prefixes_.find(prefix);
    if (existing != prefixes_.end()) {
        throw PixilError(ErrorKind::Name, "line " + std::to_string(stmt.line) + ": library prefix '" + prefix +
                                               "' is already used by '" + existing->second + "'");
    }
    std::string dir = opt_.lib_dir.empty() ? "scripts/lib" : opt_.lib_dir;
    if (dir.back() != '/') dir.push_back('/');
    auto lib = std::make_unique<Script>(parse_script_file(dir + path + ".pix"));
    for (const auto& item : lib->body) {
        if (item->kind != StmtKind::Proc) {
            throw PixilError(ErrorKind::Value, "line " + std::to_string(item->line) + ": library '" + path +
                                                    "' may only contain procedure definitions");
        }
    }
    resolve_script(*lib, env.symbols);
    env.ensure_slots();
    for (auto& item : lib->body) item->name = prefix + "." + item->name;
    prefixes_.emplace(prefix, path);
    loaded_.insert(path);
    Script* stored = lib.get();
    modules_.push_back(std::move(lib));
    for (const auto& item : stored->body) procs_[item->name] = item.get();
}

void Machine::run_command(const Stmt& stmt) {
    // throttle is producer pacing. Phase 1 always drives the consumer as throttle(0) (D-007).
    if (stmt.name == "throttle") return;
    // mplot is buffered, including outside begin_frame. mflush sends that batch.
    // The consumer has no mplot command; a raw mplot() makes it exit.
    if (stmt.name == "mflush") {
        if (!in_frame_ && !batch_.empty()) {
            emit(batch_.command());
            batch_.clear();
        }
        return;
    }
    if (stmt.name == "endsprite") {
        emit("endsprite");
        in_sprite_ = false;
        sprite_name_.clear();
        return;
    }
    // A bare word naming a defined procedure is a call (legacy compiled procedures).
    if (stmt.bare) {
        auto found = procs_.find(stmt.name);
        if (found != procs_.end()) {
            call_proc(stmt, *found->second);
            return;
        }
    }

    std::vector<Value> args;
    args.reserve(stmt.args.size());
    for (const auto& arg : stmt.args) args.push_back(eval_arg(*arg));

    if (stmt.name == "grid_fill" && args.size() >= 2 && args[0].is_array()) {
        grid_fill_array(*args[0].as_array(), args[1].to_double());
        return;
    }
    if (stmt.name == "grid_reset" && !args.empty() && args[0].is_str()) {
        grid_reset(*grids_, args[0].as_str());
        return;
    }
    if (stmt.name == "grid_step" && !args.empty() && args[0].is_str()) {
        grid_step(*grids_, env, args[0].as_str(), batch_);
        return;
    }
    if (stmt.name == "field_render" && !args.empty() && args[0].is_str()) {
        field_render(*grids_, env, args[0].as_str(), batch_);
        return;
    }
    if (stmt.name == "print") {
        if (!args.empty() && args[0].is_str()) render_print(args[0].as_str(), env);
        return;
    }
    if (stmt.name == "sprite_cel") {
        if (!in_sprite_) {
            throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": sprite_cel is only valid inside define_sprite");
        }
        if (args.empty()) emit("sprite_cel()");
        else emit("sprite_cel(" + std::to_string(rounded_int(args[0])) + ")");
        return;
    }
    if (stmt.name == "define_sprite") {
        if (args.size() < 3 || !args[0].is_str()) {
            throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": define_sprite needs a name, width, and height");
        }
        sprite_name_ = args[0].as_str();
        in_sprite_ = true;
        emit(format_command(stmt.name, args));
        return;
    }
    if (in_sprite_) {
        if (!kSpriteDraws.count(stmt.name)) {
            throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": '" + stmt.name +
                                                    "' is not supported during sprite definition");
        }
        emit(format_sprite_draw(sprite_name_, stmt.name, args));
        return;
    }

    if (stmt.name == "run_ahead") {
        if (args.size() != 1 || !args[0].is_bool()) {
            throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) +
                                                   ": run_ahead requires a boolean argument");
        }
        const bool want = args[0].as_bool();
        if (want == run_ahead_) return;  // already set: no-op
        if (!want) {
            // Catch the panel up, then stay in step with producer pacing.
            sync_queue();
            if (stopped) return;
        }
        run_ahead_ = want;
        return;
    }
    if (stmt.name == "sync_queue") {
        sync_queue();
        return;
    }
    if (stmt.name == "fps") {
        double rate = args.empty() ? 0.0 : args[0].to_double();
        target_fps_ = rate > 0 ? rate : 0;
        next_frame_at_ = {};
        emit("fps(" + py_str(Value::real(rate)) + ")");
        return;
    }
    // rest(1) keeps the literal spelling. rest(v) with v holding 0 is rest(0.0).
    if (stmt.name == "rest" && stmt.args.size() == 1 && args.size() == 1) {
        const Expr& src = *stmt.args[0];
        const double seconds = args[0].to_double();
        std::string text = (src.kind == ExprKind::Literal && src.literal.is_int())
                               ? "rest(" + std::to_string(src.literal.as_int()) + ")"
                               : "rest(" + py_float_repr(seconds) + ")";
        if (in_frame_) {
            flush_frame_batches();
            frame_stream_.push_back(std::move(text));
        } else {
            emit(std::move(text));
            // Sleep here too so get_datetime after rest sees wall time advance
            // (consumer rest alone lets the producer race ahead into the inbox).
            pace_rest(seconds);
        }
        return;
    }
    if (stmt.name == "set_layer" || stmt.name == "clear_layer") {
        if (args.empty()) {
            throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": " + stmt.name +
                                                   " requires a layer number");
        }
        int64_t layer = rounded_int(args[0]);
        if (layer < 0) {
            throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": " + stmt.name +
                                                   " layer must be >= 0");
        }
        if (layer > 65535) {
            throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": " + stmt.name +
                                                   " layer must be <= 65535");
        }
        const uint16_t layer_u = static_cast<uint16_t>(layer);
        if (stmt.name == "set_layer") {
            if (in_frame_ && layer_u != current_layer_) {
                // Flush so prior sprites keep the previous layer before the switch.
                flush_frame_batches();
            }
            current_layer_ = layer_u;
        }
        if (in_frame_) {
            batch_.append(stmt.name, {Value::integer(layer)});
            return;
        }
        emit(stmt.name + "(" + std::to_string(layer) + ")");
        return;
    }
    if (stmt.name == "delete_layer" || stmt.name == "hide_layer" || stmt.name == "show_layer" ||
        stmt.name == "reorder_layer" || stmt.name == "set_sprite_layer" || stmt.name == "set_sprite_z") {
        auto require_layer = [&](const Value& v, const char* which) -> int64_t {
            int64_t layer = rounded_int(v);
            if (layer < 0) {
                throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": " + stmt.name +
                                                       " " + which + " must be >= 0");
            }
            if (layer > 65535) {
                throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": " + stmt.name +
                                                       " " + which + " must be <= 65535");
            }
            return layer;
        };
        if (stmt.name == "delete_layer" || stmt.name == "hide_layer" || stmt.name == "show_layer") {
            if (args.empty()) {
                throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": " + stmt.name +
                                                       " requires a layer number");
            }
            int64_t layer = require_layer(args[0], "layer");
            if (stmt.name == "delete_layer" && static_cast<uint16_t>(layer) == current_layer_) {
                current_layer_ = 0;
            }
        } else if (stmt.name == "reorder_layer") {
            if (args.size() < 2) {
                throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) +
                                                       ": reorder_layer requires from_layer, to_layer");
            }
            int64_t from = require_layer(args[0], "from_layer");
            int64_t to = require_layer(args[1], "to_layer");
            if (static_cast<uint16_t>(from) == current_layer_ && from != to) {
                current_layer_ = static_cast<uint16_t>(to);
            }
        } else if (stmt.name == "set_sprite_layer") {
            if (args.size() < 2) {
                throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) +
                                                       ": set_sprite_layer requires name, layer");
            }
            require_layer(args[1], "layer");
        } else if (stmt.name == "set_sprite_z") {
            if (args.size() < 2) {
                throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) +
                                                       ": set_sprite_z requires name, z_index");
            }
        }
        std::string text = format_command(stmt.name, args);
        if (in_frame_) {
            flush_frame_batches();
            frame_stream_.push_back(std::move(text));
        } else {
            emit(std::move(text));
        }
        return;
    }
    if (stmt.name == "draw_lines" || stmt.name == "move_sprites") {
        auto sink = [&](std::string text) {
            if (in_frame_) {
                flush_frame_batches();
                frame_stream_.push_back(std::move(text));
            } else emit(std::move(text));
        };
        if (stmt.name == "draw_lines") expand_draw_lines(args, in_frame_, batch_, sink);
        else {
            expand_move_sprites(args, in_frame_, sprites_, sink,
                                [this](const Value& n, int64_t id) { return sprite_needs_subpixel(n, id); });
        }
        return;
    }
    if (stmt.name == "sprite_back_cel") {
        if (args.size() < 2) {
            throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) +
                                                   ": sprite_back_cel requires name, cel");
        }
        if (in_frame_) {
            flush_frame_batches();
            frame_stream_.push_back(format_command(stmt.name, args));
        } else {
            emit(format_command(stmt.name, args));
        }
        return;
    }
    if (stmt.name == "set_sprite_scale" || stmt.name == "set_sprite_angle" || stmt.name == "set_sprite_tilt" ||
        stmt.name == "set_sprite_flip" || stmt.name == "set_sprite_anchor" || stmt.name == "set_sprite_transform" ||
        stmt.name == "reset_sprite_transform") {
        if (args.empty()) {
            throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": " + stmt.name +
                                                   " requires a sprite name");
        }
        std::string name = py_str(args[0]);
        if (name.size() >= 2 && name.front() == '"' && name.back() == '"') name = name.substr(1, name.size() - 2);
        int instance = 0;
        if (stmt.name == "reset_sprite_transform") {
            instance = args.size() > 1 ? static_cast<int>(rounded_int(args[1])) : 0;
        } else if (stmt.name == "set_sprite_tilt") {
            // name, tilt_x, tilt_y, [inst]
            if (args.size() < 3) {
                throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) +
                                                       ": set_sprite_tilt requires name, tilt_x, tilt_y");
            }
            instance = args.size() > 3 ? static_cast<int>(rounded_int(args[3])) : 0;
        } else if (stmt.name == "set_sprite_transform") {
            // name, scale, angle, [inst], [tilt_x], [tilt_y], [flip]
            if (args.size() < 3) {
                throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) +
                                                       ": set_sprite_transform requires name, scale, angle");
            }
            instance = args.size() > 3 ? static_cast<int>(rounded_int(args[3])) : 0;
        } else {
            if (args.size() < 2) {
                throw PixilError(ErrorKind::Value, "line " + std::to_string(stmt.line) + ": " + stmt.name +
                                                       " requires more arguments");
            }
            instance = args.size() > 2 ? static_cast<int>(rounded_int(args[2])) : 0;
        }
        const std::string key = name + "#" + std::to_string(instance);
        TrackedTransform& t = sprite_xforms_[key];
        if (stmt.name == "set_sprite_scale") {
            float sx = clamp_scale_arg(args[1].to_double());
            float sy = args.size() > 3 ? clamp_scale_arg(args[3].to_double()) : sx;
            t.scale_x = sx;
            t.scale_y = sy;
        } else if (stmt.name == "set_sprite_angle") {
            t.angle = static_cast<float>(args[1].to_double());
        } else if (stmt.name == "set_sprite_tilt") {
            t.tilt_x = static_cast<float>(args[1].to_double());
            t.tilt_y = static_cast<float>(args[2].to_double());
        } else if (stmt.name == "set_sprite_flip") {
            int flip = static_cast<int>(std::clamp<int64_t>(rounded_int(args[1]), 0, 3));
            t.flags = static_cast<uint8_t>((t.flags & ~3u) | static_cast<uint8_t>(flip));
        } else if (stmt.name == "set_sprite_anchor") {
            if (rounded_int(args[1]) == 1) t.flags = static_cast<uint8_t>(t.flags | 4u);
            else t.flags = static_cast<uint8_t>(t.flags & ~4u);
        } else if (stmt.name == "set_sprite_transform") {
            float s = clamp_scale_arg(args[1].to_double());
            t.scale_x = t.scale_y = s;
            t.angle = static_cast<float>(args[2].to_double());
            if (args.size() > 4) t.tilt_x = static_cast<float>(args[4].to_double());
            if (args.size() > 5) t.tilt_y = static_cast<float>(args[5].to_double());
            if (args.size() > 6) {
                int flip = static_cast<int>(std::clamp<int64_t>(rounded_int(args[6]), 0, 3));
                t.flags = static_cast<uint8_t>((t.flags & ~3u) | static_cast<uint8_t>(flip));
            }
        } else {
            t.reset_motion();
        }
        if (in_frame_) emit_sprite_transform(name, instance, t);
        else emit(format_command(stmt.name, args));
        return;
    }
    if (stmt.name == "dispose_sprite") {
        if (!args.empty()) {
            int instance = args.size() > 1 ? static_cast<int>(rounded_int(args[1])) : 0;
            sprite_xforms_.erase(sprite_xform_key(args[0], instance));
        }
    }
    if (stmt.name == "dispose_all_sprites") {
        sprite_xforms_.clear();
    }
    if (in_frame_ && kDrawCommands.count(stmt.name)) {
        // Display plot/mplot drops a point outside the 64x64 panel. A negative
        // coordinate is not clamped onto the edge.
        if ((stmt.name == "plot" || stmt.name == "mplot") && args.size() >= 2 && args[0].is_number() &&
            args[1].is_number()) {
            int64_t x = static_cast<int64_t>(std::trunc(args[0].to_double()));
            int64_t y = static_cast<int64_t>(std::trunc(args[1].to_double()));
            if (x < 0 || y < 0 || x >= kPanelWidth || y >= kPanelHeight) return;
        }
        // The legacy compiled draw loop truncates coordinates with int(float)
        // before packing. Lines and arcs otherwise round, which walks a value
        // just under an integer onto the next pixel.
        if (stmt.name == "draw_line" || stmt.name == "draw_arc") {
            for (size_t i = 0; i < 4 && i < args.size(); ++i) {
                if (args[i].is_number()) args[i] = py_int(args[i]);
            }
        }
        batch_.append(stmt.name, args);
        return;
    }
    // Outside a frame, mplot still waits for mflush. It is never sent as itself.
    if (stmt.name == "mplot") {
        if (args.size() >= 2 && args[0].is_number() && args[1].is_number()) {
            int64_t x = static_cast<int64_t>(std::trunc(args[0].to_double()));
            int64_t y = static_cast<int64_t>(std::trunc(args[1].to_double()));
            if (x < 0 || y < 0 || x >= kPanelWidth || y >= kPanelHeight) return;
        }
        batch_.append(stmt.name, args);
        return;
    }
    if (kSpriteOps.count(stmt.name)) {
        if (stmt.name == "show_sprite" || stmt.name == "move_sprite") {
            int64_t inst = args.size() > 3 ? rounded_int(args[3]) : 0;
            bool sub = !args.empty() && sprite_needs_subpixel(args[0], inst);
            if (!sub && args.size() >= 3) {
                // Identity sprites keep whole-pixel text/batch coords (compat).
                args[1] = Value::integer(rounded_int(args[1]));
                args[2] = Value::integer(rounded_int(args[2]));
            }
            if (in_frame_) {
                sprites_.append(sub ? (stmt.name + "_sub") : stmt.name, args);
                return;
            }
        } else if (in_frame_) {
            sprites_.append(stmt.name, args);
            return;
        }
    }
    std::string text = format_command(stmt.name, args);
    if (in_frame_) {
        // draw_text / clear_text / etc. must see set_layer ops already applied.
        flush_frame_batches();
        frame_stream_.push_back(std::move(text));
    } else emit(std::move(text));
}

}  // namespace pixil
