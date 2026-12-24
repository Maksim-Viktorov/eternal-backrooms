# Eternal Backrooms

An endless Backrooms maze to walk through, generated as you go.
Final project for CSU4405 Computer Graphics, Trinity College Dublin, 2026.

## Build and run

You need CMake 3.10 or newer and a C++17 compiler; the libraries are in `external/`.

```
mkdir build
cd build
cmake ..
cmake --build . -j 8
./backrooms
```

The program finds its shaders and assets from the source folder, so it runs from any folder.
`ctest` (in `build/`) runs the tests.

## Controls

| Key | Action |
| --- | --- |
| W / S or Up / Down | Walk forwards / backwards |
| Left / Right | Turn left / right |
| A / D | Step sideways |
| Mouse | Look around |
| Shift | Run |
| 1 | Ambient occlusion, in turn: GTAO (the default), off, SSAO |
| 2 | Bloom on / off |
| 3 | Light probes on / off: the light that bounces between the walls, floor and ceiling, ray traced on the CPU (off: a stand-in from the panels nearby) |
| 4 | Ray tracing on / off: what mirrors, glass, water and wet floors show |
| 5 | Shadow maps on / off: without them, only walls block the panels' light |
| F | Flashlight on / off |
| N | Noclip: fly through walls, floors and ceilings |
| T | Teleport 1,000,000 m east |
| G | A new maze, from a new random seed |
| H | Send the Hollow now: first its omen, the lights failing where it will come |
| C | The camera path: glide along the maze to a far cell (a Catmull-Rom spline through the cells of an A* route), or stop |
| P | Pause time: the Hollow, the plants, the moths and the flickering panels stand still, while you can still move |
| M | Sound off / on |
| 6 | The next debug view: albedo, normals, roughness, emission, depth, ambient occlusion, bloom, the shadow maps, the specular layer, the bounced light alone, the light probes as balls coloured by the light they hold, the map (the maze from above, each chunk coloured by its zone), the creatures' skeletons over the final picture, then the final picture again |
| 9 | The creatures' skeletons over the picture, or not |
| 0 | The stats: frames per second, GPU time per pass, the ray tracer, the chunk you are in, the Hollow, the sound |
| F1 | Help: every key |
| F12 | Save a screenshot (without the text over it) in the folder the program runs from |
| Tab | Release or capture the mouse |
| Esc | Quit |

A caption at the bottom of the window says what a key has just changed, for two seconds.

## Developer options

| Option | Effect |
| --- | --- |
| `--seed n` | Build the maze from seed n (1 if not given) |
| `--pose name` | Start from a named viewpoint: `start` (the default), `lily` (close to a glass lily), `corridor`, `pool` (the Flooded Tiles), `dark` (the Dark Sector), `pillars` (the Pillar Hall), `props` (a vending machine and cardboard boxes), `plants` (a watcher bloom and tendrils in the Overgrowth), `moths` (a swarm round a ceiling panel) or `hollow` (the monster there from the start, facing a mirror) |
| `--view name` | Start in a debug view: `final` (the default), `albedo`, `normals`, `roughness`, `emission`, `depth`, `ao`, `bloom`, `shadows`, `specular`, `gi`, `probes`, `map` or `skeleton` |
| `--flashlight` | Start with the flashlight on |
| `--ao name` | Start with this ambient occlusion: `gtao` (the default), `ssao` or `off` |
| `--bloom on\|off` | Start with bloom on (the default) or off |
| `--gi on\|off` | Start with the light probes on (the default) or off |
| `--rt on\|off` | Start with ray tracing on (the default) or off |
| `--screenshot file.png [--frames n]` | Draw n frames (1 if not given) in a hidden window, save the last one as a PNG file, and quit |
| `--rt-compare file.png [--frames n]` | As `--screenshot`, without ambient occlusion and ray tracing; then trace and shade the same picture on the CPU, print how far it is from the GPU's, and save both side by side with their difference |
| `--flight-test` | Fly east through walls for two minutes, teleport, make a new maze, print the slowest frame, the GPU time of each pass, the ray tracer's time and speed, the light probes' update rate and the sound thread's load, and quit |
| `--benchmark file.csv` | Walk the camera path from the start through the `corridor` and `props` viewpoints and back, in a hidden window; save every frame's time and the GPU's passes in a CSV file, print the frame rate and the frame times' spread, and quit |
| `--soak minutes` | Run from far cell to far cell along camera paths for this many minutes of game time, teleporting every 2 minutes and making a new maze every 5, in a hidden window; print the memory used and the chunks loaded every 30 s, and quit |
| `--resize-test` | Draw 20 frames at each of 9 sizes in turn, from 1 x 1 to 2560 x 1440 and back to 1280 x 720, in a hidden window; print any OpenGL errors, and quit |
| `--stats` | Start with the stats shown |
| `--mute` | Start with the sound off |
| `--sound-file file.wav` | With `--screenshot` or `--flight-test`: mix the sound of the frames drawn, in step with them, and save it as a WAV file |
| `--demo` | Play the flythrough: the camera flies on its own through a showcase level drawn by hand (`assets/demo/showcase.txt`), as `assets/demo/flythrough.txt` says, switching settings and debug views on and off and captioning what is on the screen; after about 3 minutes the Hollow catches it and the program closes (Esc stops it at any time) |
| `--demo-shots folder` | The flythrough in a hidden window and 1/60 s steps: save a picture of every second in the folder, print where the Hollow is every second, and quit at the end |

The window title shows the frames per second, how long each rendering pass takes on the GPU, and how long the ray tracer took on the CPU, at what resolution, and how many rays a second it traced.
It also shows how many light probes were updated a second, and how many rays a second they traced.

## Sound

Every sound is made in code (`src/audio/synth.cpp`): the hum of the panels, their crackle when they fail, your footsteps on the damp carpet, the Hollow's breath and steps, a heartbeat that quickens as it comes nearer, a sting when it sees you and a boom when it strikes.
They are placed in 3D, so the Hollow is heard from where it is.

Music is optional and not included: put two tracks named `music_calm` and `music_tense` (`.mp3`, `.flac` or `.wav`) in `assets/audio/`, and the game cross-fades between them as the tension rises.

`tools/record_video.sh` records the game's window and the computer's sound to an mp4 (with no arguments, a 10 s test).
`tools/record_video.sh 190 flythrough.mp4 --demo` records the flythrough, which closes the program at its end.

## Credits

Textures, all CC0 (public domain) from [ambientCG](https://ambientcg.com), prepared by `tools/prepare_textures.sh`:

- Carpet: [Fabric 028](https://ambientcg.com/a/Fabric028), coloured mustard.
- Ceiling tiles: [Office Ceiling 001](https://ambientcg.com/a/OfficeCeiling001).
- Concrete: [Concrete 036](https://ambientcg.com/a/Concrete036).

The wallpaper, the pool tiles and the light panels are generated in code.

The monster is "Zombie" by [Quaternius](https://quaternius.com), CC0 (public domain), from [Poly Pizza](https://poly.pizza/m/VlXjG0N8Eg): `assets/models/monster.glb`, unchanged (see `assets/models/monster_licence.txt`).

Libraries, in `external/`, from the course's lab template:

- [GLFW](https://www.glfw.org) 3.1.2 (zlib licence): window and input.
- [glad](https://github.com/Dav1dde/glad) 2.0.4 (the generated loader is CC0 or WTFPL, plus Apache 2.0 for Khronos's specification): OpenGL 3.3 loader.
- [GLM](https://github.com/g-truc/glm) 0.9.7.1 (MIT licence): vectors and matrices.
- [tinygltf](https://github.com/syoyo/tinygltf) 2.9.3 (MIT licence): glTF models.
- [stb_image and stb_image_write](https://github.com/nothings/stb) (public domain): reading and writing images.

Libraries added for the project, in `external/`:

- [miniaudio](https://miniaud.io) 0.11.26 by David Reid (public domain or MIT No Attribution; `external/miniaudio/LICENSE`): sound output, mixing and 3D placement.
- [stb_easy_font](https://github.com/nothings/stb) 1.2 by Sean Barrett (public domain or MIT): the letters of the text over the picture.
