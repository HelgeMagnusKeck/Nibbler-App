# Contributing to Nibbler App

Thank you for wanting to help. Nibbler App is the desktop front end of the
[Nibbler server](https://github.com/HelgeMagnusKeck/Nibbler): it installs the server and its model, starts and
stops it, shows how fast it runs and edits its settings. It runs on Windows 11 on Arm (the RTX Spark laptops), on
Windows 11 on x64 (laptops with an RTX 4070, for Nemotron Cascade-3 only) and on Linux arm64 (DGX OS, the DGX Spark). Changes to the server itself go to the server's repository, which has its own
[contribution rules](https://github.com/HelgeMagnusKeck/Nibbler/blob/main/CONTRIBUTING.md).

## Before you start

- **Bug fixes:** open a pull request straight away, or an issue first if you are not sure it is a bug.
- **Anything bigger** (a new page, a new setting, a change to how it looks or behaves): open an issue first and say
  what you want to change. Agreeing on it first saves you work.
- **Questions:** open an issue.

## Branches

- **Pull requests go against `development`**, never `main`.
- `main` holds what has been released. The owner merges `development` into `main` and makes the releases;
  pre-releases come from `development`.
- Pull requests are squash-merged: one pull request becomes one commit, with you as its author.

## What a pull request needs

1. **One change.** A fix and a refactor are two pull requests.
2. **Both builds and both test runs pass:** `tools\build.cmd debug --test` on Windows and `tools/build.sh debug
   --test` on Linux (WSL 2 works; see [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md), Building). If you could only test
   one, say so and the owner tests the other.
3. **Tests for new behaviour**, in `tests/`. A test never starts the real server (it would take the GPU's memory):
   use `tests/fake_nibbler`, the stand-in that answers as the server does.
4. **Screenshots** of every visible change, before and after, on Windows and, where it differs, on Linux.
5. **Docs:** update [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) where the layout or behaviour it describes changes,
   and [README.md](README.md) where users would notice.
6. **Nothing private or large:** no binaries, no model files, no paths or names from your machine.

The pull request template lists these as a checklist.

## Code

- C++20, on Dear ImGui and the app's own widget toolkit (`src/ui`, `src/widgets`): Direct3D 11 on Windows, OpenGL
  on Linux. Platform code stays in `src/platform` and the places [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) names.
- No warnings: `/W4` on Windows, and `-Wall -Wextra -Werror` on Linux.
- The look follows Windows 11 (WinUI) and the flat dark palette in `src/theme`; new colours, sizes and glyphs go
  there, not into a page.
- Code by others only where its license lets the app stay MIT, listed in
  [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md). The app must stay small (the Windows installer is under 5 MB):
  say what a new library adds to the download.
- Comments say why, not what.

## License and sign-off

Nibbler App is MIT-licensed, and so is your contribution. Sign off each commit to confirm the
[Developer Certificate of Origin](https://developercertificate.org/), that you have the right to contribute the code
under this license:

```
git commit -s
```

This adds a `Signed-off-by: Your Name <your address>` line. A GitHub noreply address is fine.

Code written with an AI assistant is welcome, as long as you have read it, tested it and stand behind it like your own.

## Security

Please don't describe a security problem in a public issue. Open an issue that asks for a private contact, without
details, and the owner will get back to you.

## After you open a pull request

The owner reviews it, may ask for changes, and merges it into `development`. It ships in the next release.
