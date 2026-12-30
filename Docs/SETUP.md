# Setting up a development machine

For people who have been invited and hold a private asset link. Only want to play? See the packaged releases in the
[README](../README.md#quick-start). Only want to work on planet or flight maths? `make test` needs no Unreal and no assets.

## What you need

| | |
| --- | --- |
| Engine | **Unreal Engine 5.8** (Epic Games Launcher on Windows and macOS, Epic's prebuilt download on Linux). You need an Epic account and must have accepted Epic's licence yourself. |
| Graphics card | DirectX 12 or Vulkan 1.3 with Shader Model 6, 12 GB of memory or more. The target is 30 fps at 1080p on a card two to three times as fast as a Tesla T4. |
| Disk | about 200 GB free on an SSD: 54 GB of assets, the rest for the engine and its shader cache |
| Memory | 32 GB, better 64 GB |
| Tools | Git, Python 3.9 or newer. **Windows:** Visual Studio 2022 with "Game development with C++". **Linux:** the toolchain that comes with the engine. |

## 1. Get the code

```bash
git clone https://github.com/adamkutak/openCitizen.git
cd openCitizen
```

## 2. Get the assets

Unreal's binary assets are not on GitHub: many are under the licences of Epic Games and Quixel. You were sent a **private
link**. Keep it in quotation marks:

```bash
python Tools/get_dev_content.py "<private link>"
```

- It fetches about 55 GB and can be stopped and started again at any time.
- Run the same command again after `git pull`: it fetches only what has changed.
- It does not include the source models for `Tools/blender` (ships, clothes, buildings). Ask for them if you need them.
- **Do not pass on the link or the files, and never commit them.** `.gitignore` keeps the usual kinds out; look at
  `git status` before every commit all the same.

## 3. Patch the engine, once

**Do not skip this step.** Unreal 5.8 blurs or frays moving ships far from the centre of its world, and our clouds are drawn in a
way that an unpatched engine misreads. Two small patches cure both. They come with the assets, because they contain lines of
Epic's own shaders:

```bash
python Tools/engine/patch_nanite_velocity.py "<folder of UE 5.8>"
python Tools/engine/patch_cloud_steps.py "<folder of UE 5.8>"
```

**When you update an older copy:** the cloud patch has changed. If the build stops with "The cloud patch in this engine has number …",
fetch the assets again (step 2), run this line once, and build:

```bash
python Tools/engine/patch_cloud_steps.py "<folder of UE 5.8>" --again
```

`--undo` puts the original back. Close the editor first. On Windows the folder is usually `C:\Program Files\Epic Games\UE_5.8`,
and the terminal must run as administrator.

## 4. Build and open

**Windows**
1. Right-click `SpaceGame.uproject`, "Generate Visual Studio project files".
2. Open `SpaceGame.sln`, choose `Development Editor` and `Win64`, build.
3. Open `SpaceGame.uproject`. The first start compiles shaders and can take an hour or more; later starts are quick.

**Linux**
```bash
<UE 5.8>/Engine/Build/BatchFiles/Linux/Build.sh SpaceGameEditor Linux Development -Project="$PWD/SpaceGame.uproject"
<UE 5.8>/Engine/Binaries/Linux/UnrealEditor "$PWD/SpaceGame.uproject"
```

The map in the editor is nearly empty, that is right: worlds, towns and people are made when the game starts. Press Play, or
start the game without the editor's windows:

```bash
<UnrealEditor> "<path>/SpaceGame.uproject" -game -windowed -ResX=1920 -ResY=1080 -StartPort=Valehaven
```

The new land and the full Port Meridian are the default now, the long line of switches from before is no longer needed. It does no harm.

`-StartPort=` also takes `Meridian` and `MosKarris`. `-NoNpcs` leaves the people out on a slow card.

**Packaging on Windows** needs Epic's own C++ runtime first, or the cook runs for hours and is then marked as failed: run
`<UE 5.8>\Engine\Extras\Redist\en-us\vc_redist.x64.exe` once. Then:

```bat
<UE 5.8>\Engine\Build\BatchFiles\RunUAT.bat BuildCookRun -project=<path>\SpaceGame.uproject -noP4 -platform=Win64 -clientconfig=Development -build -cook -iterate -stage -pak -prereqs -archive -archivedirectory=<output folder>
```

If it stops, start the same command again: with `-iterate` the finished parts are kept.

## 5. Check that all is well

```bash
make test                                                        # planet library, needs make and clang++ or g++
python3 Tools/build_v01_linux.py --check-only --strict-cpp       # settings, asset folders, common mistakes in C++
```

The generators and their tests under `Tools` also need `pip install numpy scipy numba pillow "shapely>=2.1"`. Many of those tests read source
models that are not part of the download, so they fail with "Missing …" on a fresh machine. That is expected; the two checks above must pass.

Then make a branch and read [CONTRIBUTING.md](../CONTRIBUTING.md).

## If something goes wrong

| You see | Do this |
| --- | --- |
| "The link is incomplete or no longer valid" | Put quotation marks round the link, otherwise ask for a new one |
| Grey chequered ground, people without clothes | Assets are missing: run `get_dev_content.py` again with `--check` |
| "Missing modules … rebuild?" when opening the project | Build in Visual Studio (step 4) and read the first error there |
| Frayed ships or doubled lettering in flight | The engine is not patched (step 3) |
| Torn or very dark clouds | The engine is not patched for clouds (step 3, second line) |
| The graphics card is lost on Linux after a jump | Start with `-rdgasynccompute=0` and tell us card and driver |

> On Windows, building and packaging were done on a fresh server with the engine built from source (5.8.4, Visual Studio 2022 Build Tools
> 14.44). The way through the Epic Games Launcher and the editor has not been followed from start to end there yet. If a step is wrong,
> please open a pull request or an issue.
