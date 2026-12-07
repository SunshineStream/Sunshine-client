SDL3_image does not accept "text" parameters in SVG images, due to a limitation of nanosvg.
We must convert images so they do not contain any text parameters.

UI icons come from [Lucide](https://lucide.dev/). CPM fetches the tagged release declared in
[the annotated package lock](../package-lock.cmake), using the same convention as Sunshine and
LizardByte/build-deps so Renovate can update the dependency.
[The staging script](../cmake/stage-lucide.cmake) copies the SVGs used by the client into the packaged
`assets/icons/` directory and replaces `currentColor` with explicit shell colors for NanoSVG.
It also expands compact question-mark SVG arc flags for the older NanoSVG parser.
Downloaded sources remain in the build directory. The complete Lucide license, including Feather
attribution, is included in each package at `assets/licenses/lucide.txt`.

Online host tiles use `hosts/sun-corona.png` for paired hosts and `hosts/sun-corona-blue.png` for hosts
awaiting pairing. Both atlases contain sixteen 128 × 128 frames in four columns. The blue artwork
recolors the original frames with the same timing and transparency. `hosts/sun-ash.png` is a static
grayscale crop of the first frame with the corona removed. The client blends these assets when
reachability or pairing changes. The status label and amber focus ring are drawn separately.

The [Sunshine logo](../sunshine-logo.svg) uses the official paths and colors from the host project.
Run `uv run --locked python scripts/generate_sunshine_logo.py` from the repository root after changing it.
The script updates the bundled logo, the four-arc atlas used by the startup and save animations, and
the Android launcher and TV vectors.

Controller artwork lives in `icons/gamepads/`. The `xbox`, `playstation`, and `nintendo` directories
contain shared family artwork and the controls that vary by model. The original Xbox uses White
and Black for the SDL left and right shoulder buttons. Lettering follows the existing artwork for
each family, with GameCube taking its cues from Nintendo. Nintendo and `steam-controller-2` use
the same white face letter shapes at the same size, with each controller's own button positions
and legends.
The Steam Controller glyphs follow the [2026 controller](https://store.steampowered.com/hardware/steamcontroller?l=english)
and its [front, shoulder, and rear controls](https://gigazine.net/gsc_news/en/20260518-steam-controller/).
GameCube uses its own face buttons, Control Stick, C Stick, D-pad, triggers, Z, and Start/Pause.
The wireless Switch 2 model shares those controls and adds ZL, Home, Capture, and GameChat glyphs.
Face glyphs are named for their SDL position. For example, `south.svg` depicts A on an Xbox
pad, Cross on a DualSense, and B on a Switch Pro. Generic artwork includes positional diagrams for
the face buttons, the D-pad and its four directions, shoulders, triggers, stick movement and clicks,
Back, Start, Home, and Share. Generic and Steam share the Xbox stick-click glyphs.
The shell and stream controls use the same resolver, with stick movement glyphs on the wheels and
stick-click glyphs for the on-screen keyboard. Keep the artwork legible at hint size and use paths
for lettering so NanoSVG can render it.

The shared artwork incorporates Zacksly's UI button icons from
[gamepad-helper](https://github.com/LizardByte/gamepad-helper/tree/9578e5dd39bf5f27ceb3a742c9d6d07c17a6c809/assets/img/gamepads).
The [CC BY 3.0 attribution notice](licenses/zacksly-gamepad-prompts.txt) ships with the artwork.

Keyboard helper keycaps are drawn with SDL primitives and the bundled UI font rather than SVG text.
Their measured widths adapt to labels such as Enter and Shift+PgUp, and crowded modal helpers wrap
onto additional rows. The active input device chooses between these keycaps and the controller glyphs.

Lucide supplies the other stream action symbols.
