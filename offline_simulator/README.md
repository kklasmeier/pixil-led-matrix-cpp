# pixsim — offline previewer for Pixil scripts

`pixsim.py` runs a `.pix` script in Python and saves frames as images, so you can check the layout, colours and logic of a script before you put it on the Pi.

It's an **approximation**. It copies the parts of the engine these scripts use closely enough to judge how they look and to catch errors. It doesn't replace a run on the real matrix: brightness, speed and fine details of how shapes are drawn will differ a little.

## Setup

Needs Python 3 and Pillow:

```
pip install pillow
```

Drop `pixsim.py` anywhere. The repo root of `pixil-led-matrix-cpp` is a good place.

## Usage

```
# PNG strip of chosen frames (30 frames = 1 second)
python3 pixsim.py scripts/main/Wireframe_Canyon_Flight.pix 30 300 900

# Animated GIF of a frame range, START:END[:STEP]
python3 pixsim.py scripts/main/Laser_Grid_Storm.pix --gif 0:600:2

# Same script, different random outcome
python3 pixsim.py scripts/main/Vaporwave_Desert.pix 300 --seed 3
```

| Option | Meaning |
|---|---|
| `frames...` | Frame numbers to capture (default `30 300 900`) |
| `-o FILE` | Output file (default `<script>.png` or `<script>.gif` in the current folder) |
| `--gif START:END[:STEP]` | Write an animated GIF instead of a strip |
| `--seed N` | Random seed (default 7) |
| `--scale N` | Pixel size of each LED in the output (default 8) |
| `--font PATH` | Path to `tiny64_font.txt`. Found automatically when the script is inside the repo |

The simulator runs the script from frame 0 up to the last frame you ask for. Far-out frames take longer: roughly 5–30 frames per second, depending on the script.

## What it supports

- Variables, arrays (`create_array`), math functions, `random`
- `if / elseif / else`, `for`, `while`, `break`
- Procedures, with and without parameters. Parameter procedures keep their scalars local, like the engine does
- `begin_frame` / `begin_frame(true)` / `end_frame`
- Layers: `set_layer`, `clear_layer`
- `plot`, `mplot`, `draw_line`, `draw_rectangle`, `draw_circle`, `draw_ellipse`, `draw_polygon`, `draw_text` (tiny64 font)
- Burnout with `fade` / `instant` on plot, line, rectangle and circle
- Named colours and spectral 0–99 colours, with intensity

Commands that only affect timing (`fps`, `throttle`, `rest`, `sync_queue`, `mflush`) are accepted and ignored.

## What it doesn't support (yet)

- Sprites (`define_sprite`, `show_sprite`, transforms) and backgrounds
- Other fonts, text effects, scrolling text
- Real timing: frames are just counted, 30 to a second

An unsupported command stops the run with the line number. That's usually the fastest way to see what's missing.

## Errors

A script error prints the failing line number and statement, plus the chain of procedure calls that led there. For example:

```
pixsim error: line 386: call draw_hud
  RuntimeError: line 328: draw_text(...)
```

## Tips

- To catch a short event, like a lightning bolt or a pulse, use a GIF with step 1 over a short range instead of single frames.
- If an event depends on random chance, try a few `--seed` values to see different outcomes.
- You can also import `pixsim` and drive `Sim(source, frames, seed)` from your own Python code. It returns a `{frame: PIL.Image}` dict.
