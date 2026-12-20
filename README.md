<!-- The mark comes from the Nibbler server repo's docs/readme (mark.py): copy it again when it changes. -->
<h1><img src="docs/readme/mark.svg" height="26" alt=""> Nibbler App</h1>

**The remote control for the Nibbler server: the fastest Qwen4 inference engine for writing code on the
RTX / DGX Spark.**

Nibbler App is a small, native app for Windows 11 on Arm and for Linux (DGX OS / Ubuntu 24.04 on
arm64), the front end of the
**[Nibbler server](https://github.com/HelgeMagnusKeck/Nibbler)**: a very fast AI model for coding
that runs entirely on your own computer: an RTX Spark laptop under Windows or a DGX Spark under Linux. The app sets everything up for you, loads and unloads the
model with one click, shows how fast it runs, and lets you change every setting without ever
opening a config file.

<!-- The image comes from the Nibbler server repo's docs/readme (stats.py writes stats.svg): copy it again when it changes. -->
<p align="center">
  <img src="docs/readme/stats.svg" alt="Qwen4 NVFP4 on the RTX Spark (Windows) and DGX Spark (Linux), 64 or 128 GB; 1,249 tok/s rewriting a C++ file, 575 tok/s editing a file, 264 tok/s writing new code, 572 tok/s with 8 requests at once, 8,382 tok/s prefill at its fastest, 411 tok/s mean speed of 15 writing tests; nvidia/Qwen4-35B-A3B-NVFP4, NVIDIA&#39;s NVFP4 checkpoint, now Nibbler&#39;s default: GPQA Diamond 86.7 (BF16 86.5), mean NLL 3.7262 (RadixArk 3.7257)" width="100%">
</p>

- **One setup, then one click.** The setup checks your PC, installs the server and downloads the
  model (about 45 GB). After that the model loads in about ten seconds, from the window or from
  the tray.
- **Small and light.** The Windows installer is under 5 MB, the Linux archive about 3 MB. The app
  is a native program with no browser inside, and it lives in the tray next to the clock on Windows
  and in the top bar on Linux. On Windows it updates itself with one click; on Linux it tells you
  about a new version and opens its download page.
- **Shows the model at work.** The live speed, a built-in benchmark with real coding tasks, and
  the *Model view*: the model's experts lighting up as it writes.
- **Every setting in a plain form.** Port, network access, how long a conversation can be (up to 1M tokens), the
  server's speed options: each with a short explanation, and mistakes are pointed out as you type.
- **A fast server behind it, without shrinking the model.** On the RTX / DGX Spark (measured on the
  Surface Laptop Ultra) the server writes new code at about 250 tokens a second (a token is a piece of a word), rewrites a
  file at up to 1,250, and reads a prompt at 7,000-8,000 (about 5,000 even at a million tokens). It keeps the model's
  experts exactly as NVIDIA shipped them, and every other saving has to pass a strict quality
  test first. Measured against Qwen's original BF16 model on a third-party engine, it is closer to it than
  llama.cpp is with the same NVIDIA weights ([Fast without shrinking the model](#fast-without-shrinking-the-model)).
- **For coding agents, with pictures and videos.** The server speaks the OpenAI and Anthropic
  APIs, with tool calls and thinking, conversations of up to 1M tokens, and pictures and videos
  (videos with FFmpeg installed).
- **Your code stays on your computer.** No cloud and no account. The server answers only this
  computer unless you turn on local network access.

> **New: NVIDIA's own model files.** New installations now download
> **[nvidia/Qwen4-35B-A3B-NVFP4](https://huggingface.co/nvidia/Qwen4-35B-A3B-NVFP4)**, the 4-bit version NVIDIA made
> from Qwen's official model. It answers as well as the files Nibbler was built on, and NVIDIA's own tests put it level
> with the full-size model. An installation keeps the files it has until you switch in the setup.

The app doesn't run any AI itself: the server does the real work, and the app is its remote
control. The server also works without the app ([Good to know](#good-to-know)).

> **New: Linux and the DGX Spark.** The app now runs on Linux too, made for the DGX Spark with DGX OS
> (Ubuntu 24.04 on arm64), and installs the server's Linux version for you. It has been built and tried
> under Linux on the RTX Spark laptop (in WSL), but not yet on a real DGX Spark.

## Contents

- [What it does](#what-it-does)
- [What you need](#what-you-need)
- [Getting started](#getting-started)
- [Good to know](#good-to-know)
- [Against other engines](#against-other-engines)
- [Fast without shrinking the model](#fast-without-shrinking-the-model)
- [For developers](#for-developers) · [Contributing](#contributing) · [License](#license)

## What it does

- **Sets everything up for you.** On the first start, a short setup checks your PC, downloads
  the latest Nibbler server and fetches the model (about 45 GB). A download that stops picks up
  where it left off. If you already have the model files somewhere, it can use those instead.
- **Loads and unloads the model with one click.** Loading takes about ten seconds. While the
  model is loaded, the server holds about 29 GB of GPU memory (about 31 GB with pictures on);
  unload it and that memory is free again for games or other work.
- **Lives in the tray.** Click the Nibbler icon (next to the clock on Windows, in the top bar on
  Linux) for a small panel with the live speed and a play/stop button. Click the graph in it to switch between the speed chart and
  the model's experts at work, and back; the panel remembers which you chose. Closing the window
  keeps Nibbler running in the tray.
- **Shows the model at work.** The *Model view* page shows, live, which of the model's experts
  each token goes through: a grid of its 40 layers by 256 experts that light up as it writes,
  with each token's path through them. Point at a token in the line under the grid to see its
  path, click to keep it. Over time the app learns an order of the experts in each layer that
  makes the paths easier to follow (*Sorted*); *By number* shows them in their numbered order,
  *Reset order* starts the learning again. It needs Nibbler server 0.3.0 or newer.
- **Puts every setting in a plain form.** Port, access from your local network, an API key, how
  long a conversation can be (up to 1M tokens, 192K by default), how many requests run at once, pictures and videos, thinking: each with a
  short explanation. Mistakes are pointed out as you type, and *Reset to defaults* puts every
  setting back to its default.
- **Has a built-in benchmark.** Run real coding tasks (new code, rewriting and editing files,
  writing tests, in C++, C# and JavaScript), prose (a story, an essay, a letter, a rewrite, a
  translation), long prompts of up to 1M tokens (as long as the context you set), and up to 8
  requests at once, and watch the speed as it happens.
- **Keeps things up to date.** Check for a new server version, repair an installation or move
  the model to another drive, all from the Home page. The *App* card on Home shows the app's
  version and looks for a newer one when it starts. On Windows (from version 0.2.0 on) *Update*
  downloads the installer, checks it, installs it and starts the new version; on Linux *Open
  release page* takes you to the new version's download. The server keeps running meanwhile.

## What you need

Nibbler is made for the **NVIDIA RTX / DGX Spark** chip, under Windows on the RTX Spark and under
Linux on the DGX Spark.

**Windows** (tested on the Surface Laptop Ultra):

- An RTX Spark PC (N1X), such as the Surface Laptop Ultra, with Windows 11 on Arm and NVIDIA's
  driver 616.41 or newer
- 128 GB of memory, with at least 32 GB of it given to the GPU
  (*NVIDIA app → System → Advanced → GPU memory*), but not much more than 80 GB: the server also
  keeps about 23 GB in the memory Windows has left, and a 96 GB share leaves too little of it
- 64 GB of memory works as an experiment (run on one such PC): the setup applies the smaller
  settings for it and checks the 48 GB GPU share they need (the most the NVIDIA app gives there);
  give Windows a large pagefile (64 GB initial, 96 GB at most). Servers up to 0.4.6 may fail
  while they build their CUDA graphs

**Linux** (not yet tested on a real DGX Spark):

- A DGX Spark (GB10) with DGX OS, which is Ubuntu 24.04 on arm64
- NVIDIA's driver 580 or newer (CUDA 13.0), which DGX OS 7 ships (the app's PC check and the
  server's installation check it)
- Its 128 GB of memory, shared by the CPU and the GPU: there is no GPU share to set
- For the tray icon: GNOME's AppIndicator extension, which Ubuntu's desktop has on; without it the
  app works as a normal window

On both:

- About 50 GB of free disk space, and an internet connection for the downloads
- For videos (optional): [FFmpeg](https://ffmpeg.org/download.html) on the PATH; the server reads
  pictures without it
- For the *Model view*: Nibbler server 0.3.0 or newer (the setup installs the latest; with an
  older server the page says to update it)

You don't have to check any of this yourself: the setup does, and tells you what's missing. On
Windows it also checks the memory the GPU's share leaves Windows. At its end it asks the server whether the
model fits this PC's memory as it is (servers after 0.4.2); where not, it says which share to set.
If the model still does not load, Home shows the server's own reason. The details are on the
[server's page](https://github.com/HelgeMagnusKeck/Nibbler#requirements).

## Getting started

1. **Install the app** from the [releases](https://github.com/HelgeMagnusKeck/Nibbler-App/releases):
   - **Windows:** download `Nibbler-<version>-arm64.exe`, run it, then start Nibbler.
   - **Linux:** download `Nibbler-<version>-linux-arm64.tar.gz`, unpack it and run its installer,
     then start Nibbler from your applications. No administrator rights needed:

     ```sh
     tar -xzf Nibbler-<version>-linux-arm64.tar.gz
     cd Nibbler-<version>-linux-arm64
     ./install.sh --autostart
     ```

     `--autostart` starts Nibbler into the top bar whenever you sign in; leave it out if you'd
     rather start it yourself. To update, do the same with the new archive. `uninstall.sh` takes
     the app away again.
2. **Follow the setup.** If anything on your PC needs fixing first, it tells you what and how.
3. **Load the model** with the *Load the model* button on Home, or with play in the tray panel.
4. **Connect your coding tool.** Most coding agents and chat apps that work with the OpenAI or
   Anthropic APIs can use Nibbler. Give them:

   | Setting | Value |
   | --- | --- |
   | Address | `http://127.0.0.1:8085/v1` |
   | Model | `qwen4-35b-a3b-nibbler` |
   | API key | none, unless you set one in Settings |

   The [server's page](https://github.com/HelgeMagnusKeck/Nibbler#api-compatibility) lists
   everything it understands.

> **Coming from Nibbler App 0.1.0?** Version 0.1.0 can't update itself. Install 0.2.1 (or newer) once by
> hand, the same way as above: the installer replaces the old version and your settings stay, as
> do the server and the model. From then on the app updates itself. The *Model view* also needs
> the server 0.3.0 or newer: *Check for updates* in the *Server* card on Home finds it.

> **Can't find the tray icon?** Windows 11 hides new icons under the small arrow next to the
> clock. Drag Nibbler from there onto the taskbar to keep it in view. On Linux the icon sits in
> GNOME's top bar; if there is none, turn on the *Ubuntu AppIndicators* extension (in the
> *Extensions* app). Without it, Nibbler runs as a normal window, and closing it quits Nibbler.

## Good to know

- **Your code stays on your computer.** The server runs on your computer and answers only it,
  unless you turn on local network access in Settings. The app goes online only to download the
  server and the model (from GitHub and Hugging Face), and to check GitHub for updates: of the
  server when you ask, of the app itself also when it starts (unless you turn that off on Home).
- **The dashboard.** *Open dashboard* on Home shows the server's own page in your browser: what
  each request is doing while it runs.
- **Quitting the app** (*Quit* in the tray icon's menu) leaves the server running, so
  your coding tools keep working. Start the app again and it picks the server up; *Unload the
  model* stops it and frees the GPU memory.
- **The server works without the app too.** The app just makes it easier. Both use the same
  folder, so either one can update or repair what the other installed.
- **Where things are kept:** the server and the model in `%LOCALAPPDATA%\Nibbler` on Windows and
  `~/.local/share/nibbler` on Linux (unless you picked another folder in the setup); the app's own
  settings, its log and the Model view's learned order in `%APPDATA%\Nibbler` on Windows and
  `~/.config/nibbler` on Linux. The *App* card on Home opens the app's folders.

## Against other engines

The same coding tests, the same 4-bit model and the same laptop (the Surface Laptop Ultra), in tokens per second.
All three were measured on 2026-12-17, Nibbler as server 0.4.2 with its speed options; Nibbler's two prefill rows
are of 2026-12-19, as server 0.4.3 with its new `--prompt-hc2` on as well (*Faster hyper-connections while reading*
in the app's settings). The prose row is a second
test by script: a short story, an essay, an explanation and a letter, and a passage translated into German.

| Test (C++ / C# / JS) | Nibbler RTX Spark | Nibbler DGX Spark | Basalt 0.8.0 | llama.cpp b13358 |
| --- | ---: | ---: | ---: | ---: |
| Write new code | 224-257 | 0 | 149-166 | 57-58 |
| Rewrite a whole file | 563-1,249 | 0 | 291-358 | 74-81 |
| Edit a file as an agent does | 543-575 | 0 | 284-314 | 77-81 |
| Write tests | 235-289 | 0 | 161-206 | 51-66 |
| Think, then code | 174-182 | 0 | 99-119 | 46-51 |
| Write prose: story, essay, letter, translation | 128-160 | 0 | 77-91 | 40-48 |
| Prefill: read a 32K-token prompt | 8,298 | 0 | 7,198 | 2,547 |
| Prefill: read a 1M-token prompt | 5,582 | 0 | 4,051 | out of GPU memory |
| 8 requests at once, all together | 572 | 0 | 481 | 134 |

*Nibbler DGX Spark* is not measured yet (0): the Linux version has not been run on a DGX Spark.

Nibbler writes faster than both in every test, prose too. In prefill (reading the prompt) Nibbler and Basalt are close up to 256K tokens, with
Nibbler ahead at every length but 8K, and more than a third faster at 1M tokens. Every number, the longer reads up to 1M tokens and charts for every test
are on the server's [Benchmarks](https://github.com/HelgeMagnusKeck/Nibbler/blob/HEAD/BENCHMARKS.md) page.

## Fast without shrinking the model

This part is about the server the app controls, and it is more technical than the rest of this page.

**How other engines often get their numbers.** Some other engines reach their speed records for this model by making
it smaller than its makers shipped it: experts re-quantized to about 3 bits, whole layers in FP8, attention that reads
fewer of the past tokens, one selection shared by many rows. Their speed claims seldom come with a measurement of what
that costs in answer quality.

**What Nibbler does instead.** None of that:

- **The experts stay as shipped.** The routed experts, the bulk of the model, are read in the checkpoint's own
  4-bit NVFP4, byte for byte. Nothing is re-quantized below what NVIDIA shipped.
- **Every lossy step must pass a quality gate** against the same model run without shortcuts (NVIDIA's checkpoint as
  shipped: the experts in NVFP4, everything else in BF16), on 34,860 positions of chat, code, copy and agent traffic
  (95 % bounds): KL divergence at most 0.005 per change (0.02 for all together), the same top choice on at least
  99.9 % of the positions where that model is sure, and at most +0.003 nats of next-token loss per change. As shipped,
  all changes together measure a mean KL divergence of 0.017 and agree with its top choice on 99.88 % of those
  positions. The gate turned down 4-bit hyper-connection weights, 4-bit expert
  activations, dynamic expert skipping and 8-bit attention value and output weights in the middle layers; a
  selection shared by many rows was not built either, because it misses 6-32 % of the attention weight.
- **Measured against the original model.** Against Qwen's original BF16 model, run by llama.cpp (2026-12-17, 16,376
  positions each of wikitext-2 and of code; lower KL divergence is closer):

  | Engine | Mean KL divergence, prose / code | Same most likely token, prose / code |
  | --- | ---: | ---: |
  | Nibbler 0.4.2, as the server runs it | 0.064 / 0.027 | 89.8 % / 95.7 % |
  | Nibbler without its own shortcuts | 0.050 / 0.020 | 91.0 % / 96.4 % |
  | llama.cpp, the same NVIDIA NVFP4 weights | 0.076 / 0.030 | 88.8 % / 95.7 % |

  Nibbler runs NVIDIA's 4-bit model closer to the original than llama.cpp does; most of the distance is NVIDIA's
  4-bit format itself. Every number, how it was measured and what it does not cover:
  [Accuracy against the original BF16 model](https://github.com/HelgeMagnusKeck/Nibbler#accuracy-against-the-original-bf16-model).
- **Drafting does not change the answer.** The full model checks every drafted token: greedy answers are the same
  tokens as without drafts, sampled answers follow the same distribution (speculative sampling).
- **Speed-ups that should change nothing are tested to change nothing.** Kernel rewrites, wide copy rounds, the
  16-bit index copy and the conversation cache are checked bit for bit against the plain path.
- **What does cost precision is opt-in and documented.** A few options for faster prompt reading trade a little
  precision; they are off by default, and their measured cost is written next to them. One is on by default because
  it moves long prompts *closer* to the model without shortcuts: the two-term 4-bit expert inputs for prompts of 4,096
  tokens and more (KL divergence 0.0115 against 0.0185 without it, and reading about 4-5 % faster).

The speed comes from engineering for one chip instead: kernels that stream the 4-bit weights at the GPU's read
ceiling, one CUDA graph per round with no idle gaps, the 16-bit layers trimmed to 4 or 8 bits only where the gate
allows it, and more accepted tokens per pass from drafting
([How it gets its speed](https://github.com/HelgeMagnusKeck/Nibbler#how-it-gets-its-speed), in the server's README).

## For developers

How the app works in detail, how the code is laid out, and how to build it, its Windows installer
and its Linux archive: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## Contributing

Pull requests are welcome, against the `development` branch: the rules, the checklist and the sign-off are in
[CONTRIBUTING.md](CONTRIBUTING.md).

## License

Nibbler App is under the [MIT License](LICENSE), as the Nibbler server is. It is built with Dear ImGui, GLFW,
FreeType, NanoSVG, JSON for Modern C++ and SQLite, each under its own permissive license: see
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). The model the server runs is not part of either and keeps its own
license.
