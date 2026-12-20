<!-- Pull requests go against `development`, not `main`. The rules: CONTRIBUTING.md -->

## What and why

<!-- What does this change, and why? Link the issue: "Fixes #N" or "Refs #N". -->

## Screenshots

<!-- Before and after, for every visible change (Windows, and Linux where it differs). -->

## Checklist

- [ ] The pull request goes against `development`, and it holds one change
- [ ] Built and tested on: [ ] Windows (`tools\build.cmd debug --test`) [ ] Linux (`tools/build.sh debug --test`)
- [ ] New behaviour has a test, which uses `tests/fake_nibbler`, never the real server
- [ ] docs/DEVELOPMENT.md (and README.md, if users notice) is updated
- [ ] Any new third-party code is MIT-compatible and listed in THIRD-PARTY-NOTICES.md
- [ ] No binaries, model files, or paths and names from my machine
- [ ] Every commit is signed off (`git commit -s`)
