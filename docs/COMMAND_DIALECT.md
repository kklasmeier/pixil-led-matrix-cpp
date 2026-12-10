# Command dialect — producer → consumer contract (Phase 1)

What the native producer must send to the legacy Python consumer
(`rgb_matrix_lib`) so the panel behaves exactly as under legacy `Pixil.py`.
Phase 1 freezes this dialect: **no new primitive verbs** (charter §0).

Sources of truth (legacy tree, read-only): `pixil_utils/parameter_types.py`,
`rgb_matrix_lib/commands.py`, `shared/{draw_batch,mplot,sprite_batch}_protocol.py`,
`Pixil.py` (`execute_command`, `flush_frame_commands`). The generated sections below
come from `tools/gen_command_dialect.py` (`--check` in CI keeps them current).

## 1. Command strings

Each queue entry is one text command executed by `CommandExecutor.execute_command`:

```text
command   = bare_verb | verb "(" [ arg { "," arg } ] ")"
bare_verb = "clear" | "end_frame" | "sync_queue" | "dispose_all_sprites"
          | "endsprite" | "hide_background"
arg       = number | bool | bare_word | '"' { char | '\"' } '"'
```

* Color tokens on the wire are resolved `#RRGGBB` (uppercase) or `transparent`.
  The producer looks up named colors / spectral hues / script hex / `rgb()` and
  emits the resolved token (bare hex is fine here — the consumer has no `#`
  comments). Modes stay bare words (`fade`, `instant`).
* Strings containing commas or spaces are double-quoted; the consumer keeps
  backslash escapes. `sprite_draw` may quote hex because its formatter quotes
  any token with a letter; the consumer accepts quoted or bare `#RRGGBB`.
* `draw_batch("…")`, `plot_batch("…")`, `sprite_batch("…")` carry a base64 payload
  and use the executor's fast path (no quote walk).

## 2. Session and frame ordering (legacy behaviour to reproduce)

* Process start: `clear`, `sync_queue`.
* Every script start: `fps(0)` (before the script's own `fps(n)`).
* Between scripts: `__SCRIPT_RESET__` (consumer runs `reset_fps`, closes an open
  frame, `clear`, `dispose_all_sprites`) and waits for its acknowledgement.
* `begin_frame(p)` … `end_frame`. The producer buffers frame commands and flushes
  them at `end_frame` in this order:
  1. `begin_frame(false|true)` (deferred, so it is queued next to the batches)
  2. every `draw_batch(...)`
  3. every `sprite_batch(...)`
  4. every `plot_batch(...)`
  5. all other frame commands in script order (e.g. `draw_text` HUD on top)
  6. `end_frame`
* `mplot` without a frame batches into `plot_batch` until `mflush`.
* `throttle(n)` is producer-only (no consumer handler). Phase 1 always drives the
  consumer as `throttle(0)` — see DEVIATIONS D-007.

## 3. Control plane (ADR-001 frames, legacy equivalents)

| Native (ADR-001) | Legacy | Semantics |
|---|---|---|
| data `F`(id) → reply `F`(id) | `sync_queue` + `wait_until_empty` | all earlier commands executed |
| control `D` + data `K` → reply `K`(n) | `request_fast_drain` / `__DRAIN__` | discard queued commands up to the FIFO marker; `rest` is interrupted |
| data `R` → reply `R` | `__SCRIPT_RESET__` | between-script reset |
| data `T` → reply `T`(fp) | `__test_snapshot__` | `buffer_fingerprint` of the drawing buffer |
| data `X` → reply `X` | `__SHUTDOWN__` | finish queued work, blackout, exit |
| control `X` → reply `X` | `_force_shutdown` | immediate blackout (interrupts `rest`/backlog) |
| bridge death | consumer death | producer runs `emergency_blackout` |

## 4. `draw_batch` binary records

Layouts live in `src/protocol/draw_wire.h` (`DRAW_WIRE_VERSION` = 2). Little-endian.
Each record = 1 op byte + payload. Shared color field is 4 bytes:
`r:u8, g:u8, b:u8, flags:u8` (bit 0 = transparent with r=g=b=0; bits 1–7 reserved
and must be 0). Then `intensity:uint8` (`255` = default), `burnout:uint32`
(`0xFFFFFFFF` = none), `mode:uint8` (`0` instant, `1` fade).

| Op | Name | Layout notes | Size incl. op |
|---|---|---|---|
| 1 | plot | x:u16 y:u16 + color4 + inten + burnout + mode + pad6 | 21 |
| 2 | line | 4×u16 + color4 + inten + burnout + mode + pad1 | 20 |
| 3 | rect | 4×u16 + color4 + inten + burnout + mode + fill (no pad) | 20 |
| 4 | circle | 3×u16 + color4 + inten + burnout + mode + fill + pad1 | 19 |
| 5 | polygon | 4×u16 + rot:f32 + color4 + inten + burnout + mode + fill + pad1 | 25 |
| 6 | ellipse | 4×u16 + rot:f32 + color4 + inten + burnout + mode + fill + pad1 | 25 |
| 7 | arc | 4×u16 + bulge:f32 + color4 + inten + burnout + mode + fill + pad1 | 25 |
| 8 | set_layer | `<H` layer (0..65535) | 3 |
| 9 | clear_layer | `<H` layer (0..65535) | 3 |

Producer-side clipping (must match bit-for-bit; implemented in
`src/emit/draw_batch.cpp`, verified by `tests/golden/draw_batch.jsonl`):

* Coordinates: `int(float(v))` (truncate), clamped to `0..65535`.
* Lines and arcs: Cohen–Sutherland to `[0,63]²`, endpoints `round()` half-to-even.
  Fully outside → no record.
* Rectangles: clipped to the panel; empty or zero-size → no record.
* Circle/polygon/ellipse: dropped when `r <= 0`, the centre is negative, or the
  shape is fully off-panel (ellipse uses `max(rx, ry)`).
* Plot: intensity must be `0..100`, burnout `0..4294967294`.
* Colors are resolved in the producer (named / spectral / `"#RRGGBB"` / `rgb()`)
  to base RGB before packing. `"#000001"` maps to `(0,0,0)` so it cannot collide
  with the transparent sentinel.

`plot_batch` payload = concatenated 20-byte `mplot` records (same as plot payload
without the op byte: x:u16 y:u16 + color4 + inten + burnout + mode + pad6).

`sprite_batch` records: op `B` (1 show, 2 move, 3 hide, 4 move+z), `name_len:B`,
`name` (UTF-8, ≤ 48 bytes), then for show/move `x:h, y:h, instance:B, cel:B`
(255 = none); **show always packs `z:h` after cel**; move+z adds `z:h`; hide adds
`instance:B`.

## 5. Script-side command signatures (generated)

Positional parameters after `PARAMETER_TYPES` conversion — the argument layout the
batch packers and consumer handlers receive.

<!-- BEGIN GENERATED: signatures -->
| Command | Parameters (`?` optional, `=default`) |
|---|---|
| `agent_chemotaxis` | `x:str`, `y:str`, `heading:str`, `field:str`, `size:float`, `sensor_dist:float?`, `step:float?`, `deposit:float?`, `count:int?`, `wrap:float?` |
| `array_lerp` | `a:str`, `b:str`, `out:str`, `t:float`, `count:int?` |
| `begin_frame` | `preserve_changes:bool?=false` |
| `chladni_step` | — |
| `clear` | — |
| `clear_layer` | `layer:int` |
| `clear_text` | `x:int`, `y:int` |
| `delete_layer` | `layer:int` |
| `define_sprite` | `name:str`, `width:int`, `height:int` |
| `dispose_all_sprites` | — |
| `dispose_sprite` | `name:str`, `instance_id:int?=0` |
| `draw_arc` | `x1:int`, `y1:int`, `x2:int`, `y2:int`, `bulge:float`, `color:color`, `intensity:int?=100`, `filled:bool?=false`, `duration:float?`, `burnout_mode:str?=instant` |
| `draw_circle` | `x:int`, `y:int`, `radius:int`, `color:color`, `intensity:int?`, `filled:bool`, `duration:float?`, `burnout_mode:str?=instant` |
| `draw_ellipse` | `x_center:int`, `y_center:int`, `x_radius:int`, `y_radius:int`, `color:color`, `intensity:int?=100`, `fill:bool?=false`, `rotation:float?=0`, `burnout:float?`, `burnout_mode:str?=instant` |
| `draw_line` | `x1:int`, `y1:int`, `x2:int`, `y2:int`, `color:color`, `intensity:int?`, `duration:float?`, `burnout_mode:str?=instant` |
| `draw_lines` | `x0:str`, `y0:str`, `x1:str`, `y1:str`, `color:color`, `intensity:str?`, `count:int?` |
| `draw_polygon` | `x:int`, `y:int`, `radius:int`, `sides:int`, `color:color`, `intensity:int?`, `rotation:float?=0`, `filled:bool?=false`, `duration:float?`, `burnout_mode:str?=instant` |
| `draw_rectangle` | `x:int`, `y:int`, `width:int`, `height:int`, `color:color`, `intensity:int?`, `filled:bool?=false`, `duration:float?`, `burnout_mode:str?=instant` |
| `draw_text` | `x:int`, `y:int`, `text:str`, `font_name:str`, `font_size:int`, `color:color`, `intensity:int?`, `effect:str?`, `effect_modifier:str?` |
| `field_render` | `program:str` |
| `fps` | `rate:float` |
| `grid_fill` | `array:str`, `value:float` |
| `grid_step` | `program:str` |
| `hide_background` | `layer:int?` |
| `hide_layer` | `layer:int` |
| `hide_sprite` | `name:str`, `instance_id:int?=0` |
| `ink_step` | — |
| `mflush` | — |
| `move_sprite` | `name:str`, `x:int`, `y:int`, `instance_id:int?=0`, `cel_idx:int?`, `z_index:int?` |
| `move_sprites` | `name:str`, `x:str`, `y:str`, `cel:str?`, `z:str?`, `count:int?` |
| `mplot` | `x:int`, `y:int`, `color:color`, `intensity:int?`, `burnout:float?`, `burnout_mode:str?=instant` |
| `nudge_background` | `dx:int`, `dy:int`, `layer:int?=0`, `cel_index:int?` |
| `particle_apply_attractors` | `x:str`, `y:str`, `ax:str`, `ay:str`, `active:str`, `attractor_x:str`, `attractor_y:str`, `attractor_strength:str?`, `particle_strength:str?`, `falloff:float?`, `softening:float?`, `max_acceleration:str?`, `count:int?`, `attractor_count:int?`, `swirl:float?` |
| `particle_apply_springs` | `x:str`, `y:str`, `force_x:str`, `force_y:str`, `active:str`, `link_from:str`, `link_to:str`, `rest_length:str`, `stiffness:str?`, `tension:str?`, `count:int?`, `link_count:int?` |
| `particle_collide_bounds` | `x:str`, `y:str`, `vx:str`, `vy:str`, `active:str`, `left:float`, `right:float`, `top:float`, `bottom:float`, `restitution:str?`, `radius:str?`, `hit:str?`, `count:int?` |
| `particle_collide_circle_bounds` | `x:str`, `y:str`, `vx:str`, `vy:str`, `active:str`, `center_x:float`, `center_y:float`, `boundary_radius:float`, `restitution:str?`, `radius:str?`, `angular_speed:float?`, `grip:float?`, `hit:str?`, `count:int?` |
| `particle_collide_circles` | `x:str`, `y:str`, `vx:str`, `vy:str`, `active:str`, `radius:str`, `mass:str?`, `restitution:str?`, `hit:str?`, `count:int?` |
| `particle_collide_static_circles` | `x:str`, `y:str`, `vx:str`, `vy:str`, `active:str`, `obstacle_x:str`, `obstacle_y:str`, `radius:str`, `obstacle_radius:str`, `restitution:str?`, `hit:str?`, `count:int?`, `obstacle_count:int?`, `response:str?` |
| `particle_constrain_distances` | `x:str`, `y:str`, `active:str`, `link_from:str`, `link_to:str`, `rest_length:str`, `stiffness:str?`, `iterations:int?`, `tension:str?`, `count:int?`, `link_count:int?`, `min_distance:float?` |
| `particle_flock` | `x:str`, `y:str`, `vx:str`, `vy:str`, `ax:str`, `ay:str`, `active:str`, `separation_distance:float`, `neighbor_distance:float`, `separation_weight:float?`, `alignment_weight:float?`, `cohesion_weight:float?`, `max_speed:float?`, `max_force:float?`, `wrap_width:float?`, `wrap_height:float?`, `count:int?` |
| `particle_integrate` | `x:str`, `y:str`, `vx:str`, `vy:str`, `active:str`, `ax:str?`, `ay:str?`, `damping:float?`, `sleep_speed:float?`, `count:int?`, `integration_mode:str?`, `max_speed:str?`, `position_scale:float?` |
| `particle_verlet_integrate` | `x:str`, `y:str`, `old_x:str`, `old_y:str`, `active:str`, `ax:str?`, `ay:str?`, `damping:float?`, `count:int?` |
| `plot` | `x:int`, `y:int`, `color:color`, `intensity:int?`, `burnout:float?`, `burnout_mode:str?=instant` |
| `points_project3d` | `x:str`, `y:str`, `z:str`, `sx:str`, `sy:str`, `ax:float`, `ay:float`, `az:float`, `scale:float`, `camera:float`, `cx:float`, `cy:float`, `depth:str?`, `count:int?` |
| `reorder_layer` | `from_layer:int`, `to_layer:int` |
| `rest` | `duration:float` |
| `run_ahead` | `enabled:bool` (producer-only; not sent on the wire) |
| `set_background` | `sprite_name:str`, `layer:int?=0`, `cel_index:int?=0` |
| `set_background_offset` | `x:int`, `y:int`, `layer:int?=0`, `cel_index:int?` |
| `set_layer` | `layer:int` |
| `set_sprite_layer` | `name:str`, `layer:int`, `instance_id:int?=0` |
| `set_sprite_z` | `name:str`, `z_index:int`, `instance_id:int?=0` |
| `show_layer` | `layer:int` |
| `show_sprite` | `name:str`, `x:int`, `y:int`, `instance_id:int?=0`, `z_index:int?=0`, `cel_idx:int?=0` |
| `slime_step` | — |
| `sprite_cel` | `cel_index:int?` |
| `sprite_draw` | `sprite_name:str`, `command:str`, `args:str` |
| `sync_queue` | — (script-level: producer F-fence wait; host preamble may still emit the verb) |
| `throttle` | `factor:float` |
<!-- END GENERATED: signatures -->

## 6. Consumer verbs (generated)

Every verb `CommandExecutor` dispatches. The native producer may emit only these.

<!-- BEGIN GENERATED: consumer-verbs -->
`begin_frame`, `clear`, `clear_layer`, `clear_text`, `delete_layer`, `define_sprite`, `dispose_all_sprites`, `dispose_sprite`, `draw_arc`, `draw_batch`, `draw_circle`, `draw_ellipse`, `draw_line`, `draw_polygon`, `draw_rectangle`, `draw_text`, `end_frame`, `endsprite`, `fps`, `hide_background`, `hide_layer`, `hide_sprite`, `move_sprite`, `nudge_background`, `plot`, `plot_batch`, `reorder_layer`, `rest`, `set_background`, `set_background_offset`, `set_layer`, `set_sprite_layer`, `set_sprite_z`, `show_layer`, `show_sprite`, `sprite_batch`, `sprite_cel`, `sprite_draw`, `sync_queue`

(31 verbs)
<!-- END GENERATED: consumer-verbs -->
