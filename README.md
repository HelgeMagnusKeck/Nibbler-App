# Nibbler App

**A friendly Windows helper for the Nibbler server.** It installs the server, starts and stops
it with one click, shows how fast it runs, and lets you change its settings without ever opening
a config file.

The app doesn't run any AI itself. The real work is done by the
**[Nibbler server](https://github.com/HelgeMagnusKeck/Nibbler)**: a very fast AI model for coding
that runs entirely on your own laptop. On the Surface Laptop Ultra it writes new code at about
250 tokens a second (a token is a piece of a word) and reads about 6,000. Think of this app as
its remote control.

---

## What it does

- **Sets everything up for you.** On the first start, a short setup checks your PC, downloads
  the latest Nibbler server and fetches the model (about 45 GB). A download that stops picks up
  where it left off. If you already have the model files somewhere, it can use those instead.
- **Loads and unloads the model with one click.** Loading takes about ten seconds. While the
  model is loaded, the server holds about 29 GB of GPU memory (about 31 GB with pictures on); unload it and that memory is free
  again for games or other work.
- **Lives in the tray.** Click the Nibbler icon next to the clock for a small panel with the
  live speed and a play/stop button. Click the graph in it to switch between the speed chart and
  the model's experts at work, and back; the panel remembers which you chose. Closing the window
  keeps Nibbler running in the tray.
- **Shows the model at work.** The *Model view* page shows, live, which of the model's experts
  each token goes through: a grid of its 40 layers by 256 experts that light up as it writes,
  with each token's path through them. Point at a token in the line under the grid to see its
  path, click to keep it. Over time the app learns an order of the experts in each layer that
  makes the paths easier to follow (*Sorted*); *By number* shows them in their numbered order,
  *Reset order* starts the learning again. It needs Nibbler server 0.3.0 or newer.
- **Puts every setting in a plain form.** Port, access from your local network, an API key, how
  long a conversation can be, how many requests run at once, pictures, thinking: each with a
  short explanation. Mistakes are pointed out as you type, and an arrow next to a setting puts it
  back to its default.
- **Has a built-in benchmark.** Run real coding tasks (new code, rewriting and editing files,
  writing tests, in C++, C# and JavaScript), long prompts of up to 128,000 tokens, and up to 8
  requests at once, and watch the speed as it happens.
- **Keeps things up to date.** Check for a new server version, repair an installation or move
  the model to another drive, all from the Home page. The app updates itself too, from version
  0.2.0 on: the *App* card on Home shows its version, looks for a newer one when it starts, and
  *Update* downloads the installer, checks it, installs it and starts the new version. The
  server keeps running meanwhile.

## Getting started

1. **Install the app:** download `Nibbler-<version>-arm64.exe` from the
   [releases](https://github.com/HelgeMagnusKeck/Nibbler-App/releases), run it, then start Nibbler.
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
> clock. Drag Nibbler from there onto the taskbar to keep it in view.

## What you need

Nibbler is made for one kind of machine: a **Windows 11 on Arm laptop with the NVIDIA RTX Spark
(N1X) chip**. It has been tested on the Surface Laptop Ultra with 128 GB of memory.

- Windows 11 on Arm
- The NVIDIA N1X chip, with driver 616.41 or newer
- 128 GB of memory, with at least 32 GB of it given to the GPU
  (*NVIDIA app → System → Advanced → GPU memory*)
- About 50 GB of free disk space, and an internet connection for the downloads
- For the *Model view*: Nibbler server 0.3.0 or newer (the setup installs the latest; with an
  older server the page says to update it)

You don't have to check any of this yourself: the setup does, and tells you what's missing. The
details are on the [server's page](https://github.com/HelgeMagnusKeck/Nibbler#requirements).

## Good to know

- **Your code stays on your PC.** The server runs on your laptop and answers only this computer,
  unless you turn on local network access in Settings. The app goes online only to download the
  server and the model (from GitHub and Hugging Face), and to check GitHub for updates: of the
  server when you ask, of the app itself also when it starts (unless you turn that off on Home).
- **The dashboard.** *Open dashboard* on Home shows the server's own page in your browser: what
  each request is doing while it runs.
- **Quitting the app** (right-click the tray icon, then *Quit*) leaves the server running, so
  your coding tools keep working. Start the app again and it picks the server up; *Unload the
  model* stops it and frees the GPU memory.
- **The server works without the app too.** The app just makes it easier. Both use the same
  folder, so either one can update or repair what the other installed.
- **Where things are kept:** the server and the model in `%LOCALAPPDATA%\Nibbler` (unless you
  picked another folder in the setup), the app's own settings, its log and the Model view's
  learned order in `%APPDATA%\Nibbler`. The *App* card on Home opens the app's folders.

## For developers

How the app works in detail, how the code is laid out, and how to build it and its installer:
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

## License

Nibbler App is under the [MIT License](LICENSE), as the Nibbler server is. It is built with Dear ImGui, GLFW,
FreeType, NanoSVG, JSON for Modern C++ and SQLite, each under its own permissive license: see
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). The model the server runs is not part of either and keeps its own
license.
