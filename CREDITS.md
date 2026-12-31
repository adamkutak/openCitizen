# Credits, Provenance & Third-Party Asset Licensing

OpenCitizen (`SpaceGame`) combines MIT-licensed C++/Python code, CC BY 4.0 original game assets,
public-domain / CC0 scanned content, and optional Epic Games / Fab ecosystem
integrations. This document records the license boundaries and required
attributions so contributors know exactly what can be freely modified, reused,
and redistributed.

---

## 1. Original Project Work

| Scope | Paths | License |
| --- | --- | --- |
| C++ game, planet core, shaders & tests | `Source/`, `Tests/`, `Config/`, `Makefile` | **MIT License** (`LICENSE`); not the two tables of recorded motion named in section "Falling, Getting Up and Hauling the Wounded", which stay under the terms given there |
| Python, Blender & Unreal pipeline tooling | `Tools/` | **MIT License** (`LICENSE`) |
| Design & architecture documentation | `Docs/`, `README.md`, `WORLD_DESIGN.md`, `FLEET_DESIGN.md`, `ROADMAP.md` | **MIT License** (`LICENSE`) |
| Original authored models, world JSONs, procedural cities, ships & dialogue scripts | `Content/Places/`, `Content/Data/`, `Content/Ships/`, `Content/Art/` (project-authored) | **CC BY 4.0** |

---

## 2. Open / Public-Domain / CC0 / CC-BY Third-Party Assets

### Star Maps — NASA Scientific Visualization Studio
- **Source:** [NASA SVS Deep Star Maps 2020](https://svs.gsfc.nasa.gov/4851) (visualisation by Ernie Wright)
- **License:** Public Domain (NASA SVS media; star catalogues from ESA Gaia DR2, Hipparcos-2, Tycho-2)
- **Required Attribution:**
  > NASA/Goddard Space Flight Center Scientific Visualization Studio. Gaia DR2: ESA/Gaia/DPAC.
- **Provenance:** `SourceAssets/space/SOURCES.md` (fetched via `Tools/assets/fetch_space.py`)

### Solar & Planetary Body Textures — Solar System Scope
- **Source:** [Solar System Scope Textures](https://www.solarsystemscope.com/textures/) (`8k_sun.jpg`, `8k_jupiter.jpg`, `8k_saturn_ring_alpha.png`, `4k_ceres_fictional.jpg`, `4k_makemake_fictional.jpg`)
- **License:** [Creative Commons Attribution 4.0 International (CC BY 4.0)](https://creativecommons.org/licenses/by/4.0/)
- **Required Attribution:**
  > Textures by Solar System Scope (https://www.solarsystemscope.com/textures/), licensed under CC BY 4.0. (Some textures are recoloured in-material for fictional worlds such as Brannoch, Pale, and Cinder.)
- **Provenance:** `SourceAssets/space/SOURCES.md`

### Ways of Walking — The 100STYLE Dataset
- **Source:** [100STYLE](https://zenodo.org/records/8127870) by Ian Mason, Sebastian Starke and Taku Komura ([project page](https://www.ianxmason.com/100style/))
- **License:** [Creative Commons Attribution 4.0 International (CC BY 4.0)](https://creativecommons.org/licenses/by/4.0/)
- **Required Attribution:**
  > The 100STYLE Dataset - Ian Mason. Changed: fitted to the game's skeleton, cut to loops, steps widened, soles planted; quiet stretches of its standing takes joined into waits.
- **Provenance:** `Content/Animation/MetaHuman/Retargeted/Locomotion/Manners/CREDITS.txt`; named in the game under Pause, Credits

### Falling, Getting Up and Hauling the Wounded — CMU Graphics Lab Motion Capture Database
- **Source:** [mocap.cs.cmu.edu](http://mocap.cs.cmu.edu), subjects 75, 81, 90, 104, 111, 113, 139 and 140
- **License:** free for all uses, also in products that are sold; the data itself may not be resold, converted or not
- **Attribution asked for:**
  > The data used in this project was obtained from mocap.cs.cmu.edu. The database was created with funding from NSF EIA-0196217.
- **Changed:** fitted to our people, cut, and kept as a small table in `Source/SpaceGame/Private/SpaceFightRiseData.h` and `SpaceFightFallData.h`

### Everyday Acts (waiting, talking, telling, drinking, sweeping, mopping, wiping, carrying, stairs, single steps aside) — CMU Graphics Lab Motion Capture Database
- **Source, license and attribution:** as above
- **Changed:** cleaned, cut, joined to loops, feet planted, fitted to our skeleton (`Tools/qa/body/captured/`); the clips come with the asset package, not with this repository

### PBR Material Scans — Poly Haven & AmbientCG
- **Sources:** [Poly Haven](https://polyhaven.com) and [AmbientCG](https://ambientcg.com)
- **License:** **CC0 1.0 Universal (Public Domain)**
- **Authors & Asset List:** See [`SourceAssets/pbr_library/CREDITS_CC0.md`](SourceAssets/pbr_library/CREDITS_CC0.md) and `SourceAssets/polyhaven/LICENSE.txt` (fetched via `Tools/assets/fetch_polyhaven.py` and `Tools/assets/fetch_pbr_library.py`).

### Human Base Meshes — Blender Studio
- **Source:** [Blender Studio Human Base Meshes v1.4.1](https://download.blender.org/demo/asset-bundles/human-base-meshes/human-base-meshes-bundle-v1.4.1.zip) (`GEO-body_male_realistic`, `GEO-body_female_realistic`, author Dan Ulrich)
- **License:** **CC0 1.0 Universal (Public Domain)**
- **Provenance:** `SourceAssets/people/SOURCES.md`

### Synthetic Resident Voice Pipeline — Kokoro-82M
- **Tooling:** Offline synthesis via [Kokoro](https://github.com/hexgrad/kokoro) / [Kokoro-82M](https://huggingface.co/hexgrad/Kokoro-82M) (Apache-2.0 model weights)
- **Notes:** No human voice actor recordings are used, and neither Kokoro nor its weights are shipped in the game runtime. Only the generated `SVO2` PCM + viseme tracks (`Content/Data/Dialogue/local_0.svo`..`local_7.svo`) are read at runtime. See [`Tools/audio/README.md`](Tools/audio/README.md).

### Footstep Recordings — Kenney
- **Source:** "Impact Sounds (1.0)" by [Kenney](https://www.kenney.nl) (25 of its recordings: concrete, wood, grass, snow, medium metal), fetched from the public copy at [series-ai/jam-ready-assets](https://github.com/series-ai/jam-ready-assets/tree/HEAD/kenney-impact-sounds)
- **License:** **CC0 1.0 Universal (Public Domain)**; the pack's own text is kept in `Tools/footstep_bank_LICENSE.txt`
- **Changed:** one channel, 24 kHz, trimmed, evened out in loudness; metal is laid over concrete. Packed by `Tools/footstep_bank.py` into `Source/SpaceGame/Private/SpaceFootfallBank.inl`.

---

## 3. Epic Games / Fab Ecosystem Assets (Separate EULA Boundary)

> [!IMPORTANT]
> The assets listed below are governed by the **Unreal Engine EULA**, **Fab Standard License**, and **MetaHuman EULA**, and are **NOT** licensed under MIT or CC BY 4.0. Contributors must obtain these directly from Epic Games / Fab when building from source, and must NOT redistribute raw `.uasset` / source packs outside the terms of Epic's licenses.

- **Unreal Engine 5.8** (`Engine/`, UE5 Mannequin skeleton) — Unreal Engine EULA
- **Quixel Megascans / Fab Surfaces, Foliage & 3D Scans** (`Content/Fab/`, `SourceAssets/megascans_downloaded/`, `/Game/BlackAlder`, `/Game/MSPresets`) — Fab / Quixel EULA
- **Epic Game Animation Sample (GASP)** (`Content/Animation/GASP/`) — Fab / Unreal Engine Sample EULA
- **Epic MetaHuman & MetaHuman Crowd Sample** (`Content/MetaHumans/`, `Plugins/MetaHumanCrowdContent/`, `/Game/Portraits/High/`) — Unreal Engine / MetaHuman EULA

Packaged game releases distributed on GitHub Releases are compiled Unreal Engine 5.8 binaries shipped in accordance with the Unreal Engine EULA.
