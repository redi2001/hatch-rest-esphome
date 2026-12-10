# Contributing

**Build.** `pip install -r requirements-esphome.txt`, then [Building and releasing](docs/release.md).

**Layout** (`esphome/components/`):

- `hatch_plus`: the controller in parts (`hatch_plus_*.cpp`: input, light, sound, routine, stores, resume) and a
  hardware-free `scheduler`.
- `hatch_web`: `access.h` (who may ask), `api*.cpp` (requests, by subject), `hatch_web_*.cpp` (the device side),
  `page/` (the page in parts; `build_page.py` packs them).
- `sd_cache`: `card_mount`, `cache_store`, `play_session`, `library_service`.
- `hatch_update`, `hatch_fallback`: signed updates, and going back from a bad one.
- `hatch_plus_power`, `hatch_plus_indicator`, `hatch_display`: Rest+ power, status lights, clock.

**Test.** From the repository root:

```sh
python -m pytest tests -q -rs                           # firmware host tests (tests/README.md)
python -m unittest discover -s flasher -p 'test_*.py'   # flasher
node flasher/test_dashboard.cjs                         # the flasher's page
```

The card is tested where its source is kept: `node --test "test/*.test.mjs"` in that folder.

After changing a file in `esphome/components/hatch_web/page/`, run `python3 esphome/components/hatch_web/build_page.py`.
Anything kept on a Hatch (settings, files on its card) must still load after an update.

**Release.** A build goes to the early channel first, runs a day on a Hatch with Early Updates on, and only then
to stable. Scan every image with `scripts/scan_image.py`.

**Report an install** on a model or stock version not in [the table](docs/install.md#what-it-has-been-run-on):
[open an issue](https://github.com/redi2001/hatch-rest-esphome/issues/new/choose).

**Licence.** Contributions are accepted under the repository's licence, [GPL-3.0](LICENSE).
