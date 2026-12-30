# Documentation

A voxel engine built with C++, OpenGL, and SDL3.

---

## Stack

- **Window**: SDL3
- **Rendering**: OpenGL (GLAD loader)
- **Math**: GLM
- **Build**: CMake + Ninja
- **Fonts**: JetBrains Mono, Space Grotesk
- **Image loading**: stb_image
- **Font rendering**: stb_truetype

---

## Architecture

```
Application
    ↓
Game
    ↓
Scene
    ↓
Renderer / World / Physics / Player / UI
```

---

## Project Structure

```
src/
├── camera/                       # First-person FPS camera
├── core/                         # Application loop, time system, settings
├── ecs/
│   ├── components/               # TransformComponent, RigidbodyComponent
│   └── systems/                  # PhysicsSystem
├── game/
│   ├── Game.*                    # High-level game manager
│   └── scene/                    # Scene (world, player, physics, rendering)
├── platform/
│   ├── input/                    # Keyboard & mouse input abstraction
│   ├── sdl/                      # SDLWindow (active)
│   ├── linux/                    # LinuxWindow (placeholder)
│   ├── windows/                  # Win32Window (placeholder)
│   ├── IWindow.h                 # Window interface
│   └── WindowFactory.*           # Backend factory
├── player/                       # PlayerController (movement, jump, mouse look)
├── renderer/
│   ├── opengl/                   # Mesh, Shader, Texture, TextureArray
│   ├── model/                    # OBJ loader, Model
│   ├── ui/                       # DebugOverlay, Crosshair, Font
│   ├── Frustum.*                 # Frustum culling
│   └── Sky.*                     # Procedural sky rendering
├── utils/                        # Logging
└── world/
    ├── biome/                    # BiomeManager, PlainBiome, DesertBiome
    ├── block/                    # BlockType, BlockData
    ├── terrain/                  # Terrain sampler/sample (continentalness, peaks, erosion, river)
    ├── climate/                  # Climate sampler/sample (humidity, temperature) 
    ├── mesher/                   # GreedyMesher
    ├── noise/                    # Perlin, FBM, Value, Ridge, Cellular noise
    ├── Chunk.*                   # 16×256×16 chunk storage
    ├── ChunkWorker.*             # Async chunk generation
    ├── TerrainGenerator.*        # Heightmap + layered terrain
    └── World.*                   # World management, chunk registry

assets/
├── shaders/
│   ├── block.vert / block.frag   # Terrain
│   ├── sky.vert / sky.frag       # Atmosphere
│   └── ui.vert / ui.frag         # HUD
├── textures/
│   ├── grass.png
│   ├── grass_side.png
│   ├── dirt.png
│   ├── stone.png
│   ├── sand.png
│   └── crosshair.png
├── models/                       # player.obj, player.mtl
└── fonts/                        # JetBrains Mono, Space Grotesk

external/
├── glad/                         # OpenGL loader
└── stb/                          # stb_image, stb_truetype
```

---

## Controls

| Key   | Action         |
|-------|----------------|
| W     | Move Forward   |
| S     | Move Backward  |
| A     | Move Left      |
| D     | Move Right     |
| Space | Jump           |
| Mouse | Look Around    |
| ESC   | Toggle Cursor  |
| B     | Debug Overlay  |

---

## Debug Overlay

- FPS counter
- Compass (N / S / W / E)
- Player coordinates (X, Y, Z)

---

## World System

### Chunk

- Size: **16 × 256 × 16** blocks
- Storage: `BlockType blocks[SIZE][HEIGHT][SIZE]`

### Terrain Layers

| Layer       | Block     |
|-------------|-----------|
| Surface     | Grass     |
| Underground | Dirt      |
| Deep        | Stone     |

### Block Palette — Batuan per Biome

| Biome | Block (enum) | Nama | Tekstur (layer atlas) |
|-------|--------------|------|------------------------|
| Plains | `MossyStone` | Batu Lumut | `mossy_stone.png` (21) |
| Plains | `Granite` | Granit | `granite.png` (22) |
| Plains | `Clay` | Lempung | `clay.png` (23) |
| Desert | `Siltstone` | Batu Lanau | `siltstone.png` (24) |
| Desert | `Gypsum` | Gipsum | `gypsum.png` (25) |
| Desert | `Laterite` | Laterit | `laterite.png` (26) |
| Hell / Volkanik | `Scoria` | Skoria | `scoria.png` (27) |
| Hell / Volkanik | `SulfurStone` | Batu Belerang | `sulfur_stone.png` (28) |
| Hell / Volkanik | `SmolderRock` | Batu Membara | `smolder_rock.png` (29) |
| Snow | `Snow` | Salju | `snow.png` (30) |
| Snow | `Ice` | Es | `ice.png` (31) |
| Snow | `FrostStone` | Batu Beku | `frost_stone.png` (32) |
| Desert Terrace / Oasis | `Travertine` | Travertin | `travertine.png` (33) |
| Desert Terrace | `BandedSandstone` | Batupasir Berlapis | `banded_sandstone.png` (34) |
| Desert Oasis | `OasisMarble` | Marmer Oasis | `oasis_marble.png` (35) |
| Mountain (lereng bawah) | `Schist` | Batu Sekis | `schist.png` (36) |
| Mountain (lereng tengah) | `Gneiss` | Gneiss | `gneiss.png` (37) |
| Mountain (puncak) | `SummitMarble` | Marmer Puncak | `summit_marble.png` (38) |

Semua tekstur 16×16 RGBA pixel-art, terdaftar di `BlockType.h`, atlas layer di
`Scene::init()`, dan mapping layer di `GreedyMesher` / `LODMesher`.

### Noise Stack

- Perlin, FBM, Value, Ridge, Cellular — composable noise pipeline
- Chunk-independent deterministic generation

### Mesh Generation

- Greedy meshing (`GreedyMesher`)
- Face culling — only visible faces are emitted
- `GL_TEXTURE_2D_ARRAY` — per-face texture layer indexing
- Vertex format: `(x, y, z, u, v, layer)`
- Async chunk worker (`ChunkWorker`)

### Biomes

| Biome    | Status  |
| ----------| ---------|
| Plain    | Active  |
| Desert   | Active  |
| Bigger Mountain (sub-biome gunung lebih besar & gemuk, jarang; puncak salju/es + lembah es) | Active |
| Volcanic Mountain (massif hell-rock bertingkat, lubang mulut + stomach lava, spike batu) | Active |
| Frost Mountain (massif salju/es paling tinggi & gemuk; puncak tumpul bermulut, bahu tebal, cirque + danau beku, ice spike arah acak; spawn jauh dari volcanic) | Active |
| Mountain | Active |
| Cave     | Planned |

---

## Rendering Pipeline

```
Input Update
    ↓
Camera Update
    ↓
Physics Update
    ↓
Frustum Culling
    ↓
World Rendering  (greedy mesh + texture array)
    ↓
Sky Rendering    (procedural atmosphere)
    ↓
UI Rendering     (crosshair, debug overlay)
    ↓
Swap Buffers
```

---

## Physics

```
Input
    ↓
Velocity Update
    ↓
Gravity
    ↓
Collision Detection  (world.isSolid)
    ↓
Position Correction
```

---

## Build

```bash
./build.sh
./run.sh
```

Requires: CMake, Ninja, SDL3, OpenGL.

---

## Performance Notes

- Chunk mesh caching
- Chunk cancelling
- Greedy meshing reduces vertex count
- Face culling — no hidden faces emitted
- Frustum culling — off-screen chunks skipped
- Delta-time simulation — FPS-independent movement

