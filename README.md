<!-- The mark comes from the Nibbler server repo's docs/readme (mark.py): copy it again when it changes. -->
<h1><img src="docs/readme/mark.svg" height="26" alt=""> Nibbler App</h1>

**The remote control for [Nibbler](https://github.com/HelgeMagnusKeck/Nibbler), the server for large language models on
NVIDIA Blackwell GPUs and, as an experiment, on AMD Radeon.**

Nibbler App is a small, native app for Windows 11 and Linux (DGX OS / Ubuntu 24.04 or newer), on Arm and on x64. It
sets up the Nibbler server and the models you choose, loads and unloads them with one click, shows how fast they run,
and lets you change every setting without ever opening a config file. The app runs no AI itself: the server does the
work, entirely on your own computer.

Each model has its own kernel in the server, written for this one model and one maker's GPUs. Today there are four:

| Model | What it is | Download | Memory it takes | Runs on |
| --- | --- | ---: | --- | --- |
| **Qwen4-35B-A3B** | 35B weights, 3B active; pictures and videos; up to 1M tokens | 48 GB | about 30 GB of the GPU's, 30 GB beside it | RTX Spark, DGX Spark |
| **Mistral 5 Nano** | 95B weights, 7B active; pictures | 63 GB | about 64 GB of the GPU's | RTX Spark, DGX Spark, with 128 GB |
| **Nemotron Cascade-3** (preview) | 30B weights, 3B active; text only; up to 1M tokens | 21 GB | about 21 GB; on an RTX 4070 laptop 7 GB of the GPU's, 14 GB beside it | RTX Spark, DGX Spark, x64 laptops with an RTX 4070 |
| **Qwen4-35B-A3B for Radeon** (experimental) | the same model in smaller files; pictures | 28 GB | about 15 GB of the card's, 16 GB beside it | x64 Linux PCs with a Radeon RX 6800, 6900 or 6950 (gfx1030, 16 GB) |

<!-- The cards come from the server repo's README and docs/readme: copy them again, with these texts, when they change. -->
Their best speeds, in tokens per second:

[![Qwen4-35B-A3B, NVIDIA RTX Spark, DGX Spark. The all-rounder: code, tools, pictures, video. 16,126 tokens per second reading prompts, peak (15,053 at 128K, 9,375 at 1M); 1,376 tokens per second rewriting a file (editing one: up to 629); 264 tokens per second writing new code (thinking first: up to 198); 1,122 tokens per second 32 requests at once (626 with 8)](docs/readme/qwen4.svg)](https://github.com/HelgeMagnusKeck/Nibbler-Kernel-Nvidia-Qwen4-35B-A3B)

[![Mistral 5 Nano, NVIDIA RTX Spark, DGX Spark. 95B parameters on a laptop, reads pictures. 9,823 tokens per second reading prompts, peak (8,565 at 128K, 6,134 at 1M); 617 tokens per second rewriting a file (editing one: up to 223); 126 tokens per second writing new code (thinking first: up to 125); 636 tokens per second 32 requests at once (384 with 8)](docs/readme/nano5.svg)](https://github.com/HelgeMagnusKeck/Nibbler-Kernel-Nvidia-NemoChonk-Nano-95B-A7B)

[![Nemotron Cascade-3 (preview), NVIDIA RTX Spark, DGX Spark. Reads fastest up to 64K tokens: text and tools. 21,271 tokens per second reading prompts, peak (11,527 at 128K, 2,074 at 1M); 949 tokens per second rewriting a file (editing one: up to 443); 186 tokens per second writing new code (thinking first: up to 180); 676 tokens per second 32 requests at once (392 with 8)](docs/readme/cascade3.svg)](https://github.com/HelgeMagnusKeck/Nibbler-Kernel-Nvidia-Nemotron-Labs-Cascade-3-30B-A3B)

[![Nemotron Cascade-3 (preview), Laptops with an RTX 4070, 8 GB. A 20.9 GB model on an 8 GB graphics card. 6,691 tokens per second reading prompts, peak (6,614 at 60K); 479 tokens per second rewriting a file (editing one: 515); 105 tokens per second writing new code (thinking first: 104); 0.14 s to the first token (of a short prompt)](docs/readme/cascade3-rtx4070.svg)](https://github.com/HelgeMagnusKeck/Nibbler-Kernel-Nvidia-Nemotron-Labs-Cascade-3-30B-A3B)

[![Qwen4-35B-A3B (experimental), AMD Radeon RX 6900 XT, 16 GB. On Linux, with llama.cpp and Vulkan. 1,419 tokens per second reading prompts, peak (667 at 112K); 300 tokens per second rewriting a file (a short one: 268); 144 tokens per second writing new code (thinking first: 141); 128 tokens per second 3 requests at once](docs/readme/qwen4_amd.svg)](https://github.com/HelgeMagnusKeck/Nibbler-Kernel-AMD-Qwen4-35B-A3B)

<sub>The upper three were measured on a laptop with the RTX Spark, a Surface Laptop Ultra; the DGX Spark has the same chip,
but we have not measured it. The RTX 4070 and the Radeon had tests of their own, so compare them only roughly. Every test
stands in the `BENCHMARKS.md` of each kernel.</sub>

## Contents

- [What it does](#what-it-does)
- [What you need](#what-you-need)
- [Getting started](#getting-started)
- [Good to know](#good-to-know)
- [Speed](#speed)
- [For developers](#for-developers) · [Contributing](#contributing) · [License](#license)

## What it does

- **Sets everything up for you.** A short setup checks your PC, installs the server and fetches the models you choose. A
  download that stops picks up where it left off, and every file is checked. Model files you already have are used where
  they are.
- **Loads and unloads models with one click.** While a model is loaded it holds GPU memory; unload it and that memory is
  free again for games or other work. Switch to another model on Home, or let the server load the one a program asks
  for. With enough memory it keeps several loaded.
- **Shows what fits.** Each model's card says how much memory it needs, and its options show what a change costs before
  you save it: the server works it out, without loading anything.
- **Puts every setting in a plain form.** Each model has a page with the options its kernel offers: how long a
  conversation can be, how many requests run at once, and more, each with a short explanation. Options that change a
  model's replies are in a group of their own and marked. The server's own settings (network, API key, thinking,
  pictures, saved conversations) have a page too.
- **Lives in the tray.** Click the Nibbler icon (next to the clock on Windows, in the top bar on Linux) for a small panel
  with the live speed and a play/stop button. Closing the window keeps Nibbler running in the tray.
- **Shows the model at work.** *Live view* shows which of the model's experts each token goes through, live, with each
  token's path through the layers. Not every kernel offers it.
- **Has a built-in benchmark.** Coding tasks, prose, long prompts, the time to the first token, a coding agent's session
  and up to 32 requests at once, each model with its own results.
- **Keeps things up to date.** Update or repair the server and the app from Home; a model that has a newer kernel says so
  on its card. On Windows the app installs its own update; on Linux it takes you to the new version's download. The
  server keeps running meanwhile.

## What you need

- **Windows on Arm:** an RTX Spark PC (N1X), such as the Surface Laptop Ultra, with an NVIDIA driver for CUDA 13.5 or
  newer. The GPU's share of the memory is set in the *NVIDIA app → System → Advanced → GPU memory*; each model's card
  says what it needs.
- **Windows on x64**, for Nemotron Cascade-3: a laptop with a GeForce RTX 4070 Laptop GPU (8 GB), a processor with AVX2
  and AVX-VNNI (Intel Core of the 12th generation or newer), 32 GB of memory and an NVIDIA driver for CUDA 13.5 or newer.
- **Linux on Arm:** a DGX Spark (GB10) with DGX OS or Ubuntu 24.04 and NVIDIA's driver 580 or newer.
- **Linux on x64**, for Qwen4-35B-A3B on Radeon: Ubuntu 24.04 or newer, a Radeon RX 6800, 6900 or 6950 with 16 GB, 32 GB
  of memory and the Vulkan driver (`sudo apt install libvulkan1 mesa-vulkan-drivers`). Nemotron Cascade-3 runs there on
  the laptop described above.
- For the tray icon on Linux, GNOME's AppIndicator extension, which Ubuntu's desktop has on; without it the app is a
  normal window.
- Disk space for the models you choose, and an internet connection for the downloads.
- For videos (optional): [FFmpeg](https://ffmpeg.org/download.html) on the PATH.

You don't have to check any of this yourself: the setup does, and says what's missing.

## Getting started

1. **Install the app** from the [releases](https://github.com/HelgeMagnusKeck/Nibbler-App/releases):
   - **Windows:** `Nibbler-<version>-arm64.exe` for an RTX Spark PC, `Nibbler-<version>-x64.exe` for an x64 laptop. Each
     installs only on its own kind of PC.
   - **Linux:** unpack `Nibbler-<version>-linux-arm64.tar.gz` (on an x64 PC `-linux-x64.tar.gz`) and run its installer; no
     administrator rights needed:

     ```sh
     tar -xzf Nibbler-<version>-linux-arm64.tar.gz
     cd Nibbler-<version>-linux-arm64
     ./install.sh --autostart
     ```

     `--autostart` starts Nibbler into the top bar whenever you sign in. To update, do the same with the new archive.
     `uninstall.sh` takes the app away again.
2. **Follow the setup.** If anything on your PC needs fixing first, it says what and how.
3. **Load a model** on Home, or with play in the tray panel.
4. **Connect your coding tool.** Most coding agents and chat apps that work with the OpenAI or Anthropic APIs can use
   Nibbler, with tool calls and thinking. Give them:

   | Setting | Value |
   | --- | --- |
   | Address | `http://127.0.0.1:8085/v1` |
   | Model | the name on the model's options page; any other name reaches the default model |
   | API key | none, unless you set one on the *Server* page |

> **Can't find the tray icon?** Windows 11 hides new icons under the small arrow next to the clock. Drag Nibbler from
> there onto the taskbar to keep it in view. On Linux, turn on the *Ubuntu AppIndicators* extension.

## Good to know

- **Your code stays on your computer.** The server answers only your computer, unless you turn on the local network. The
  app goes online only to download the server and the models (from GitHub and Hugging Face), to read the list of models
  on GitHub, and to check GitHub for updates; the check at the start can be turned off on Home.
- **Quitting the app** (*Quit* in the tray icon's menu) leaves the server running, so your coding tools keep working.
  Start the app again and it picks the server up.
- **The server works without the app too.** Both use the same folder and the same settings, so either can update or
  repair what the other installed.
- **Where things are kept:** the server and the models it downloaded in `%LOCALAPPDATA%\Nibbler`, on Linux
  `~/.local/share/nibbler`, unless you picked another folder; the app's settings and log in `%APPDATA%\Nibbler`,
  on Linux `~/.config/nibbler`. Home opens these folders.

## Speed

The cards at the top show the best speeds. Every test, and how it was measured, is on the kernels' own pages:

- [Qwen4-35B-A3B](https://github.com/HelgeMagnusKeck/Nibbler-Kernel-Nvidia-Qwen4-35B-A3B/blob/main/BENCHMARKS.md), also compared with Basalt and llama.cpp
- [Mistral 5 Nano](https://github.com/HelgeMagnusKeck/Nibbler-Kernel-Nvidia-NemoChonk-Nano-95B-A7B/blob/main/BENCHMARKS.md)
- [Nemotron Cascade-3](https://github.com/HelgeMagnusKeck/Nibbler-Kernel-Nvidia-Nemotron-Labs-Cascade-3-30B-A3B/blob/main/BENCHMARKS.md) (preview), on the RTX Spark and on a laptop with an RTX 4070
- [Qwen4-35B-A3B on Radeon](https://github.com/HelgeMagnusKeck/Nibbler-Kernel-AMD-Qwen4-35B-A3B/blob/main/BENCHMARKS.md) (experimental)

The benchmark in the app runs its tests on your PC.

## For developers

How the app works in detail, how the code is laid out, and how to build it, its Windows installer
and its Linux archive: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Contributing

Pull requests are welcome, against the `development` branch: the rules, the checklist and the sign-off are in
[CONTRIBUTING.md](CONTRIBUTING.md).

## License

Nibbler App is under the [MIT License](LICENSE), as the Nibbler server is. It is built with Dear ImGui, GLFW,
FreeType, NanoSVG, JSON for Modern C++ and SQLite, each under its own permissive license: see
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). The models are not part of either and keep their own
licenses: Qwen's for Qwen4-35B-A3B, Mistral's open-weight license for Mistral 5 Nano,
[OpenMDW 1.1](https://openmdw.ai/license/1-1/) for Nemotron Cascade-3.
