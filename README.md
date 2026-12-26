<!-- The mark comes from the Nibbler server repo's docs/readme (mark.py): copy it again when it changes. -->
<h1><img src="docs/readme/mark.svg" height="26" alt=""> Nibbler App</h1>

**The remote control for Nibbler, the NVFP4 inference engine for NVIDIA Blackwell, with its models: Qwen4-35B-A3B,
Mistral 5 Nano and, as a preview, Nemotron Cascade-3.**

Nibbler App is a small, native app for Windows 11 and for Linux (DGX OS / Ubuntu 24.04 on arm64). On Windows there are
two versions: one for RTX Spark PCs (Windows on Arm) and one for x64 laptops with an RTX 4070, which runs Nemotron
Cascade-3 only. It sets up the Nibbler servers and the models you choose for you: **[Nibbler](https://github.com/HelgeMagnusKeck/Nibbler)** for
Qwen4-35B-A3B, **[Nibbler for Mistral 5 Nano](https://github.com/HelgeMagnusKeck/Nibbler-Mistral-5-Nano)** for
Mistral 5 Nano, **[Nibbler-Cascade](https://github.com/HelgeMagnusKeck/Nibbler-Nemotron-Labs-Cascade-3-30B-A3B)** for
Nemotron Cascade-3 (a preview), or several of them. It loads and unloads a model with one click,
switches between them, shows how fast each runs, and lets you change every setting without ever opening a config file.
The app runs no AI itself. The servers do the work, entirely on your own computer: an RTX Spark laptop or an RTX 4070
laptop under Windows, or a DGX Spark under Linux.

Nibbler is made for coding agents. On the Surface Laptop Ultra, Qwen4-35B-A3B writes new code at up to about 270
tokens a second (a token is a piece of a word) and rewrites a file at up to 1,382; Mistral 5 Nano, a larger model
(95B weights, 7B active per token), writes new code at up to about 135 and rewrites a file at up to 479; Nemotron
Cascade-3, a smaller one (30B, 3B active), writes new code at about 143 and rewrites a file at about 850, and on an RTX
4070 laptop with 8 GB of GPU memory at about 100 and 500 ([Speed](#speed)). The app itself is light: the Windows installer is about 5 MB, the Linux archive about 3 MB, and there is no browser inside.

**To start,** check [What you need](#what-you-need), then follow [Getting started](#getting-started).

<!-- The images come from the servers' repos: docs/readme/stats.svg of Nibbler (its stats.py), as stats-mistral.svg of
     Nibbler for Mistral 5 Nano (its stats.py), and as stats-cascade-n1x.svg and stats-cascade-rtx4070.svg
     Nibbler-Cascade's stats-n1x.svg and stats-rtx4070.svg (its stats.py; --alt prints the alt texts). Copy them again
     when they change. -->
<p align="center"><b>Qwen4-35B-A3B</b> · <a href="https://github.com/HelgeMagnusKeck/Nibbler">Nibbler</a></p>
<p align="center">
  <img src="docs/readme/stats.svg" alt="Qwen4 NVFP4 on the RTX Spark (Windows) and DGX Spark (Linux), 64 or 128 GB; 1,382 tok/s rewriting a C++ file, 692 tok/s editing a file, 268 tok/s writing new code, 1,089 tok/s with 32 requests at once (620 with 8), 9,170 tok/s prefill at its peak, 446 tok/s mean speed of 15 writing tests; nvidia/Qwen4-35B-A3B-NVFP4, NVIDIA&#39;s NVFP4 checkpoint, the one Nibbler runs: GPQA Diamond 86.7 (BF16 86.5), KL divergence to BF16 on code 0.0275 (llama.cpp 0.0299)" width="100%">
</p>

<p align="center"><b>Mistral 5 Nano</b> · <a href="https://github.com/HelgeMagnusKeck/Nibbler-Mistral-5-Nano">Nibbler for Mistral 5 Nano</a></p>
<p align="center">
  <img src="docs/readme/stats-mistral.svg" alt="Nibbler for Mistral 5 Nano, the best of servers 0.4.14 and 0.4.17 with the Nibbler App's fastest options, on an RTX Spark laptop with a 64 GB GPU share: rewriting a C++ file 479 tok/s, editing a file 245, new code with one request 134, 32 requests at once 615 in total (361 with 8), prefill 6,966 tok/s at 8K tokens (5,640 at 128K), mean of 15 writing tests 186 (prose 145). KL against the BF16 reference 0.0098 nats, same top token 96.5 %. Context 221,184 tokens for each of 8 slots." width="100%">
  <br><sub>Qwen4-35B-A3B's figures with Ultra mode off (quality gate on), Mistral 5 Nano's with the app's fastest options.</sub>
</p>

<p align="center"><b>Nemotron Cascade-3 (preview)</b> · <a href="https://github.com/HelgeMagnusKeck/Nibbler-Nemotron-Labs-Cascade-3-30B-A3B">Nibbler-Cascade</a></p>
<p align="center">
  <img src="docs/readme/stats-cascade-n1x.svg" alt="Nibbler-Cascade on the RTX SPARK N1X, a laptop chip with unified memory: the whole model is on the GPU. N1X RTX Spark Blackwell GPU, 48 SMs (sm_121a); 128 GB LPDDR5X, shared with Windows; 2,944 experts all of them on the GPU; 256K context about 20 GB of GPU memory. Speeds: 848 tok/s rewriting a file (800 editing one, 819 in a 40K context); 143 tok/s writing new code (166 with the draft model); 301 tok/s eight requests at once (all together, new code; 256 with four); 19,799 tok/s reading an 8K prompt (app's test, --prompt-4bit; 15,981 in cbench, default); 0.19 s to an agent's next answer (app's test: 340 to 1,320 new tokens a step); 0.06 s to the first token (0.50 s after an 8K prompt)" width="100%">
  <br><br>
  <img src="docs/readme/stats-cascade-rtx4070.svg" alt="Nibbler-Cascade on the RTX 4070 LAPTOP, 8 GB of GPU memory for a 20.9 GB model: GPU, CPU cores and PCIe share the work. RTX 4070 8 GB laptop GPU (Ada, sm_89); i7-13800H 6 P-cores + 8 E-cores, AVX-VNNI; 64 GB DDR5-5200 system memory; 853 experts of 2,944 on the GPU, 64K context. Speeds: 506 tok/s rewriting a file (524 editing one, 563 in a 40K context); 98 tok/s writing new code (about 4x Magnitude, 2x llama.cpp; prose 101); 103 tok/s thinking, then code (119 with the draft model); 4,597 tok/s reading an 8K prompt (3,785 at 60K); 5.0 s for a whole rewrite (a header file read and written; 11.9 s with 0.4.13); 1.7 s to the first token after an 8K prompt (0.15 s with a short prompt, 0.4.12)" width="100%">
  <br><sub>RTX Spark: server 0.4.12, the better of two runs. RTX 4070 laptop: server 0.4.14, means of two runs. Each with its
  defaults, except where a tile says otherwise.</sub>
</p>

## Contents

- [What it does](#what-it-does)
- [What you need](#what-you-need)
- [Getting started](#getting-started)
- [Good to know](#good-to-know)
- [Speed](#speed): [Qwen4-35B-A3B against other engines](#qwen4-35b-a3b-against-other-engines) ·
  [Mistral 5 Nano](#mistral-5-nano) · [Nemotron Cascade-3](#nemotron-cascade-3-preview)
- [Fast without shrinking the model](#fast-without-shrinking-the-model)
- [For developers](#for-developers) · [Contributing](#contributing) · [License](#license)

## What it does

- **You choose the models.** The first page of the setup asks which to set up: Qwen4-35B-A3B
  (a 35B coding model, new code at about 250 tokens a second), Mistral 5 Nano (95B, 7B active,
  new code at about 80, rewrites at 180-318), Nemotron Cascade-3 (30B, 3B active, a preview: new code at about 140, on an RTX 4070 laptop at
  about 100), or several. With more than one, you pick the *active model*, the one that starts; Home changes it later, and *Add* /
  *Remove* there sets up or forgets another one at any time. On an RTX 4070 laptop there is only Nemotron Cascade-3, so
  the setup starts with the check of your PC.
- **Sets everything up for you.** For each model you chose, a short setup checks your PC, installs
  its Nibbler server and fetches the model: Qwen4-35B-A3B about 45 GB, Mistral 5 Nano about 63 GB
  ([mistralai/NemoChonk-Nano-95B-A7B-Preview](https://huggingface.co/mistralai/NemoChonk-Nano-95B-A7B-Preview),
  Mistral's own release); the Mistral server comes from the releases of
  [Nibbler for Mistral 5 Nano](https://github.com/HelgeMagnusKeck/Nibbler-Mistral-5-Nano). Nemotron Cascade-3 is about
  21 GB ([Xylolabs/Nemotron-Labs-Cascade-3-30B-A3B-NVFP4](https://huggingface.co/Xylolabs/Nemotron-Labs-Cascade-3-30B-A3B-NVFP4)),
  its server from the releases of
  [Nibbler-Cascade](https://github.com/HelgeMagnusKeck/Nibbler-Nemotron-Labs-Cascade-3-30B-A3B). A download that stops picks up
  where it left off. If you already have the model files somewhere, it can use those instead,
  where they are: each file is checked, and one that is not the version the server needs is left
  as it is until you choose *Replace it*.
  The model is NVIDIA's own 4-bit version,
  [nvidia/Qwen4-35B-A3B-NVFP4](https://huggingface.co/nvidia/Qwen4-35B-A3B-NVFP4). Where an
  installation still has the other model files that earlier versions offered, the setup
  downloads NVIDIA's in their place.
- **Loads and unloads the model with one click.** Loading takes about ten seconds. While the
  model is loaded, its server holds GPU memory: about 29 GB for Qwen4-35B-A3B (about 31 GB with
  pictures on), 55-61 GB for Mistral 5 Nano, about 20 GB for Nemotron Cascade-3 (on an RTX 4070 laptop nearly all of its
  8 GB, and about 13 GB of the PC's memory). Unload it and that memory is free again for games or other work.
- **Switches between the models.** Only one server runs at a time, since the models need much of the
  GPU's memory: *Switch to ...* on Home stops one and starts the other, and says why if the other
  cannot start. The tray panel names the active model under its title.
- **Lives in the tray.** Click the Nibbler icon (next to the clock on Windows, in the top bar on
  Linux) for a small panel with the live speed and a play/stop button. Click the graph in it to switch between the speed chart and
  the model's experts at work, and back; the panel remembers which you chose. Closing the window
  keeps Nibbler running in the tray.
- **Shows the model at work.** The *Model view* page shows, live, which of the model's experts
  each token goes through: a grid of its 40 layers by 256 experts that light up as it writes,
  with each token's path through them. Point at a token in the line under the grid to see its
  path, click to keep it. Over time the app learns an order of the experts in each layer that
  makes the paths easier to follow (*Sorted*); *By number* shows them in their numbered order,
  *Reset order* starts the learning again. It needs Nibbler server 0.3.0 or newer, and is
  there for Qwen4-35B-A3B only.
- **Puts every setting in a plain form.** Port, access from your local network, an API key, how
  long a conversation can be (Qwen4-35B-A3B: up to 1M tokens, 192K by default; Mistral 5 Nano: as
  much as fits its GPU memory, about 200K tokens with 8 requests at once in a 64 GB share; Nemotron Cascade-3: up to
  256K, on an RTX 4070 laptop 64K by default), how many requests run at once,
  pictures and videos, thinking and the server's speed options: each with a short explanation.
  Mistakes are pointed out as you type, and *Reset to defaults* puts every setting back to its
  default. Each model has its own settings page with the options its server knows.
  Qwen4-35B-A3B's *Performance* card also has *Ultra mode*, off by default and in no preset: it
  writes new code about 6 % faster alone and 11-13 % faster with four or eight requests at once,
  but does not pass Nibbler's own quality gate, so answers can differ a little from the model's
  own. Its row opens to a switch for each of its parts (lossy acceptance for greedy requests, for
  sampled requests, and the 16-bit linear-attention state), which turns that part off again. It needs a
  server that has it. Mistral 5 Nano has an *Ultra mode* in the same place, also off by default: six more
  speed options in one switch, and its row opens to a switch for each. Unlike
  Qwen4-35B-A3B's, it has no measurable loss of quality.
- **Has a built-in benchmark.** Run real coding tasks (new code, rewriting and editing files,
  writing tests, in C++, C# and JavaScript), prose (a story, an essay, a letter, a rewrite, a
  translation), files with line numbers as agents' read tools show them, long prompts of up to
  1M tokens (as long as the context you set), the time to the first token, a coding agent's
  session turn by turn, and up to 8 requests at once, and watch the speed as it happens.
- **Keeps things up to date.** Check for a new server version, repair an installation or move
  the model to another drive, all from the Home page. The *App* card on Home shows the app's
  version and looks for a newer one when it starts. On Windows (from version 0.2.0 on) *Update*
  downloads the installer, checks it, installs it and starts the new version; on Linux *Open
  release page* takes you to the new version's download. The server keeps running meanwhile.

## What you need

Nibbler is made for the **NVIDIA RTX / DGX Spark** chip, under Windows on the RTX Spark and under
Linux on the DGX Spark. Nemotron Cascade-3 also runs on an x64 laptop with an **RTX 4070**.

**Windows on Arm** (tested on the Surface Laptop Ultra):

- An RTX Spark PC (N1X), such as the Surface Laptop Ultra, with Windows 11 on Arm and NVIDIA's
  driver 616.41 or newer
- 128 GB of memory, with at least 32 GB of it given to the GPU
  (*NVIDIA app → System → Advanced → GPU memory*), but not much more than 80 GB: the server also
  keeps about 23 GB in the memory Windows has left, and a 96 GB share leaves too little of it
- 64 GB of memory works as an experiment (run on one such PC): the setup applies the smaller
  settings for it and checks the 48 GB GPU share they need (the most the NVIDIA app gives there);
  give Windows a large pagefile (64 GB initial, 96 GB at most). Servers up to 0.4.6 may fail
  while they build their CUDA graphs

**Windows on x64** (for Nemotron Cascade-3 only; tested on one laptop, with 64 GB of memory):

- A laptop with an NVIDIA GeForce RTX 4070 Laptop GPU (8 GB), Windows 11 and an NVIDIA driver for CUDA 13.5 or newer
  (tested with 621.40). The server refuses every GPU of another generation; other RTX 40 GPUs have not been tried
- A processor with AVX2 and AVX-VNNI, such as an Intel Core of the 12th generation or newer: it computes the part of
  the model the GPU has no room for
- At least 32 GB of memory: the server keeps about 13 GB of it while it runs

**Linux** (not yet tested on a real DGX Spark):

- A DGX Spark (GB10) with DGX OS, which is Ubuntu 24.04 on arm64
- NVIDIA's driver 580 or newer (CUDA 13.0), which DGX OS 7 ships (the app's PC check and the
  server's installation check it)
- Its 128 GB of memory, shared by the CPU and the GPU: there is no GPU share to set
- For the tray icon: GNOME's AppIndicator extension, which Ubuntu's desktop has on; without it the
  app works as a normal window

**For Mistral 5 Nano** (we test it on Windows; a user runs it on a DGX Spark): the server holds 55-61 GB of GPU memory, so
it needs a **64 GB GPU share** on a 128 GB RTX Spark PC; a 64 GB PC is too small for it. There is no
memory check in its setup yet.

**For Nemotron Cascade-3** (a preview; its Linux package has not run on a real DGX Spark yet): on an RTX Spark PC about
20 GB of the GPU's share with the default 256K context, more with several requests at once; on x64 the laptop above. It reads
text only, no pictures.

On all of them:

- About 50 GB of free disk space for Qwen4-35B-A3B, about 65 GB more for Mistral 5 Nano and 22 GB for Nemotron Cascade-3, and an internet connection for the downloads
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
   - **Windows:** download `Nibbler-<version>-arm64.exe` for an RTX Spark PC, or `Nibbler-<version>-x64.exe` for an
     RTX 4070 laptop, run it, then start Nibbler. Each one installs only on its own kind of PC.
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
   Anthropic APIs can use Nibbler, with tool calls, thinking, pictures and videos. Give them:

   | Setting | Qwen4-35B-A3B | Mistral 5 Nano | Nemotron Cascade-3 |
   | --- | --- | --- | --- |
   | Address | `http://127.0.0.1:8085/v1` | `http://127.0.0.1:8086/v1` | `http://127.0.0.1:8087/v1` |
   | Model | `qwen4-35b-a3b-nibbler` | `mistral-5-nano` | `nemotron-cascade-3-30b-a3b-nibbler` |
   | API key | none, unless you set one in Settings | the same | the same |

   Each server has its own port, so a tool set up for one does not reach another by mistake.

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
- **One model at a time.** Switching stops the running server, so its model's memory is free
  before the other loads; a request to the stopped one fails until you switch back.
- **The server works without the app too.** The app just makes it easier. Both use the same
  folder, so either one can update or repair what the other installed.
- **Where things are kept:** the Qwen4-35B-A3B server and its model in `%LOCALAPPDATA%\Nibbler` on Windows and
  `~/.local/share/nibbler` on Linux, the Mistral 5 Nano server beside it in `Nibbler-Mistral` and the Nemotron Cascade-3
  server in `Nibbler-Cascade` (unless you picked other folders in the setup); the app's own
  settings, its log and the Model view's learned order in `%APPDATA%\Nibbler` on Windows and
  `~/.config/nibbler` on Linux. The *App* card on Home opens the app's folders.

## Speed

### Qwen4-35B-A3B against other engines

The same coding tests, the same 4-bit model and the same laptop (the Surface Laptop Ultra), in tokens per second.
Nibbler RTX Spark's figures are the best of the user's runs of server 0.4.2 (with its speed options), 0.4.3 (with
`--prompt-hc2` on as well), 0.4.11 (two runs;
faster prompt kernels, the server defaults, which hold those options since 0.4.9), 0.4.12, 0.4.13 and 0.4.14's development
build (2026-12-24). The prose row is a second
test by script: a short story, an essay, an explanation and a letter, and a passage translated into German.

| Test (C++ / C# / JS) | Nibbler RTX Spark | Nibbler DGX Spark | Basalt 0.8.0 | llama.cpp b13358 |
| --- | ---: | ---: | ---: | ---: |
| Write new code | 238-268 | 198-228 | 149-166 | 57-58 |
| Rewrite a whole file | 596-1,382 | 440-754 | 291-358 | 74-81 |
| Edit a file as an agent does | 585-692 | 457-499 | 284-314 | 77-81 |
| Write tests | 264-311 | 202-260 | 161-206 | 51-66 |
| Think, then code | 205-228 | 148-163 | 99-119 | 46-51 |
| Write prose: story, essay, letter, translation | 144-179 | 152 (mean) | 77-91 | 40-48 |
| Prefill: read a 32K-token prompt | 9,114 | 6,473 | 7,198 | 2,547 |
| Prefill: read a 1M-token prompt | 6,214 | 4,946 | 4,051 | out of GPU memory |
| 8 requests at once, all together | 620 | 525 | 481 | 134 |

*Nibbler DGX Spark*: the Linux version (server 0.4.8) on a DGX Spark, run by its owner (the server's README, "Speed", has the details).

Nibbler writes faster than both in every test, prose too. In prefill (reading the prompt) Nibbler is ahead of Basalt at every length:
8 to 33 % up to 512K tokens, and half again as fast at 1M tokens. Every number, the longer reads up to 1M tokens and charts for every test
are on the server's [Benchmarks](https://github.com/HelgeMagnusKeck/Nibbler/blob/HEAD/BENCHMARKS.md) page.

### Mistral 5 Nano

The same tests on the same laptop with a 64 GB GPU share, in tokens per second: server 0.4.13 with the options the app
sets by default; 0.4.14 with its fastest options (the 4-bit trunk, a little less exact, whose calibrated side file the
app downloads where the 4-bit trunk is chosen, in the setup or on the Model page; 3 MTP drafts as they pay; wide copy
rounds) and the shared attention cache; and 0.4.17 with these and its four new switches on, one run each (*Ultra mode*
turns on these four, the MTP drafts as they pay and the shared attention cache). No other engine has been measured with
this model yet.

| Test (C++ / C# / JS) | The app's default options (0.4.13) | Its fastest options (0.4.14) | With the new switches (0.4.17) |
| --- | ---: | ---: | ---: |
| Write new code | 87-90 | 129-134 | 123-132 |
| Rewrite a whole file | 212-391 | 282-452 | 269-479 |
| Edit a file as an agent does | 116-208 | 172-245 | 160-219 |
| Mean of the 15 writing tests | 143 | 186 | 184 |
| Write prose, mean of 6 | 107 | 145 | 138 |
| Prefill: read a 4K to 128K-token prompt | 4,992-5,832 | 5,005-6,168 | 5,640-6,966 |
| 1 / 2 / 4 / 8 requests at once, all together | 90 / 146 / 228 / 327 | 117 / 149 / 261 / 250 (7 slots) | 142 / 206 / 294 / 361 |
| 16 / 32 requests at once, all together | 426 / 531 | not measured | 472 / 615 |

The server fits the context to its GPU memory: in a 64 GB share about 200K tokens per request with 8 requests at once
(221K with the 4-bit trunk), the whole 256K with 6 and the fastest options. Longer prompts are refused. The details are
in [the server's README](https://github.com/HelgeMagnusKeck/Nibbler-Mistral-5-Nano).

### Nemotron Cascade-3 (preview)

On the same laptop and on an RTX 4070 laptop with 8 GB of GPU memory (a Razer Blade 15, Core i7-13800H), in tokens per
second, with the server's own benchmark (`tools/cbench.py`): with the default options, and with the optional draft model,
which the app downloads (0.8 GB). RTX Spark: server 0.4.12, the better of two runs (2026-12-25). RTX 4070 laptop: server
0.4.14, means of two runs (2026-12-26).

| Test | RTX Spark | RTX Spark, draft model | RTX 4070 laptop | RTX 4070 laptop, draft model |
| --- | ---: | ---: | ---: | ---: |
| Write new code | 143 | 166 | 98 | 102 |
| Rewrite a whole file | 848 | 880 | 506 | 448 |
| Edit a file | 800 | 820 | 524 | 485 |
| Think, then code | 152 | 188 | 103 | 119 |
| Write prose | 132 | 133 | 101 | 99 |
| Prefill: read an 8K-token prompt | 15,981 | 16,240 | 4,597 | 4,447 |
| Prefill: read a 60K-token prompt | 12,208 | 12,606 | 3,785 | 3,731 |

- **Several requests at once:** on the RTX Spark up to 8, which write 301 tokens a second together. The RTX 4070 laptop
  answers one after another.
- **Two ways to run it:** on the RTX Spark the whole model is on the GPU. On the RTX 4070 laptop the 20.9 GB model does not
  fit into 8 GB, so the GPU holds the experts used most, and the processor computes the others from the PC's memory.
- **Other engines:** on the RTX 4070 laptop Magnitude 0.3.48 writes new code at 25 tokens a second, llama.cpp at 38-52 (its own
  benchmark). None has been measured with this model on the RTX Spark.

The tests differ from the ones above, so the tables do not compare the models with each other. The details are in
[the server's README](https://github.com/HelgeMagnusKeck/Nibbler-Nemotron-Labs-Cascade-3-30B-A3B#speed).

## Fast without shrinking the model

This part is about the Qwen4-35B-A3B server, and it is more technical than the rest of this page. With the
app's options, the Mistral 5 Nano server keeps its large layers in 8 bits, closer to the original model
than with its fastest options (KL divergence 0.0098 against the BF16 reference with those, on its banner).
The Nemotron Cascade-3 server does shrink the model: it also turns the dense layers, which its checkpoint has in BF16, into
4 bits as it loads. That costs accuracy: a KL divergence of 0.182 against NVIDIA's BF16 original, and the same most likely
token at 83.5 % of the positions (2,397 positions of text;
[Accuracy](https://github.com/HelgeMagnusKeck/Nibbler-Nemotron-Labs-Cascade-3-30B-A3B#accuracy)).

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
- **Measured against the original model.** Against Qwen's original BF16 model, run by llama.cpp (16,376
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
  tokens as without drafts, sampled answers follow the same distribution (speculative sampling). The one exception
  is Qwen4-35B-A3B's *Ultra mode*, off unless you turn it on, which trades this for speed and says so next to its
  switch.
- **Speed-ups that should change nothing are tested to change nothing.** Kernel rewrites, wide copy rounds, the
  16-bit index copy and the conversation cache are checked bit for bit against the plain path.
- **What does cost precision stays inside the quality budget and can be switched off.** A few options for faster prompt reading trade a little
  precision inside the quality budget; since server 0.4.9 they are on by default, and the *8-bit prompt path* switch
  in the settings turns them off. One even moves long prompts *closer* to the model: the
  two-term 4-bit expert inputs for prompts of 4,096 tokens and more (KL divergence 0.0115 against 0.0185 without it,
  and reading about 4-5 % faster).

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
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). The models the servers run are not part of either and keep their own
licenses: Qwen's for Qwen4-35B-A3B, Mistral's open-weight license for Mistral 5 Nano,
[OpenMDW 1.1](https://openmdw.ai/license/1-1/) for Nemotron Cascade-3.
