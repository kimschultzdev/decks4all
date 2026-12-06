# Contributing to decks4all

Thank you for wanting to help! Bug reports, ideas, fixes and ports to new
devices are all welcome.

## Reporting a bug
The quickest way is a message on Instagram to **@kimschultz.jpg**
(Kim Schultz, [kimschultz.com.br](https://kimschultz.com.br)). Please say:

- which device or computer you're on,
- what you were doing when it happened,
- and, if you can, attach `log.txt` (the README says where to find it).

## Changing the code
1. Read [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md). Its ground rules matter most:
   - 720x720 stays pixel-identical.
   - The default pad mapping doesn't change.
   - The audio thread never waits.
   - It stays light on a Cortex-A35.
2. Build and test with [`docs/BUILDING.md`](docs/BUILDING.md): `make host && make test`,
   and the screenshot comparison described in ARCHITECTURE.md.
3. Keep `docs/CHANGELOG.md`, the in-app credits (`CREDITS[]` in `src/ui.c`)
   and `THIRD_PARTY.md` up to date when you add something.
4. Open a pull request that says what changed and how you tested it.

Be kind to each other. This is a project made for the love of mixing music
on small devices.
