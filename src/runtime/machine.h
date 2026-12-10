// Executes a resolved script, emitting consumer commands (docs/COMMAND_DIALECT.md).
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "emit/draw_batch.h"
#include "emit/sprite_batch.h"
#include "runtime/eval.h"
#include "runtime/grid.h"
#include "syntax/script.h"

namespace pixil {

struct RunOptions {
    int max_commands = -1;  // stop after this many emitted commands, -1 = no limit
    int max_frames = -1;    // stop after this many end_frame calls, -1 = no limit
    // When true, honor fps()/rest() on the producer so get_datetime and other
    // wall-clock reads advance with script time (legacy in-process semantics).
    // Dry-run and unit tests leave this false so they stay instant.
    // With run_ahead on (the default), pace_after_frame / pace_rest are skipped
    // even when this is true; the consumer keeps time from fps/rest alone.
    bool pace = false;
    std::function<bool()> stop_requested;
    std::function<void(std::string_view)> emit;
    // Script-level sync_queue: wait until the consumer has played everything
    // sent so far. Host wires this to ConsumerLink::sync(). Dry-run / unit
    // tests leave it unset (immediate return; may still emit for traces).
    std::function<void()> sync;
    std::string lib_dir;  // directory searched by `import path` (path.pix)
};

class Machine {
public:
    explicit Machine(SymbolTable& symbols);
    ~Machine();

    Env env;
    int commands = 0;
    int frames = 0;
    bool stopped = false;

    void run(const Script& script, const RunOptions& options);

private:
    void run_list(const std::vector<StmtPtr>& body);
    void run_stmt(const Stmt& stmt);
    void run_command(const Stmt& stmt);
    void call_proc(const Stmt& call, const Stmt& proc);
    void import_module(const Stmt& stmt);
    void emit(std::string cmd);
    void finish_frame();
    void flush_frame_batches();
    void pace_after_frame();
    void pace_rest(double seconds);
    void sync_queue();
    Value eval_arg(const Expr& expr);
    bool should_stop() const;

    RunOptions opt_;
    DrawBatch batch_;
    SpriteBatch sprites_;
    // Ordered mid-frame commands (flushed batches + text/extras). Emitted after
    // begin_frame in finish_frame so producer deferral of begin_frame is preserved.
    std::vector<std::string> frame_stream_;
    std::unordered_map<std::string, const Stmt*> procs_;
    std::unordered_set<std::string> loaded_;
    std::unordered_map<std::string, std::string> prefixes_;
    std::vector<std::unique_ptr<Script>> modules_;
    bool in_frame_ = false;
    bool preserve_ = false;
    bool in_sprite_ = false;
    bool run_ahead_ = true;  // default on; reset at each Machine::run
    std::string sprite_name_;
    uint16_t current_layer_ = 0;
    std::unique_ptr<GridState> grids_;
    double target_fps_ = 0;
    std::chrono::steady_clock::time_point next_frame_at_{};

    // Interpreter-side copy of per-instance transforms (drives OP_MOVE_SUB / OP_TRANSFORM).
    struct TrackedTransform {
        float scale_x = 1.f;
        float scale_y = 1.f;
        float angle = 0.f;
        float tilt_x = 0.f;
        float tilt_y = 0.f;
        uint8_t flags = 0;  // bit0 flipH, bit1 flipV, bit2 centre-anchor
        bool needs_subpixel() const {
            return scale_x != 1.f || scale_y != 1.f || angle != 0.f || tilt_x != 0.f || tilt_y != 0.f ||
                   (flags & 3u) != 0;
        }
        void reset_motion() {
            scale_x = scale_y = 1.f;
            angle = tilt_x = tilt_y = 0.f;
            flags = static_cast<uint8_t>(flags & 4u);  // keep anchor
        }
    };
    std::unordered_map<std::string, TrackedTransform> sprite_xforms_;

    void emit_sprite_transform(const std::string& name, int instance, const TrackedTransform& t);
    bool sprite_needs_subpixel(const Value& name, int64_t instance) const;
};

}  // namespace pixil
