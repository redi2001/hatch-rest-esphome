# Host tests

Native unit tests for the custom ESPHome components. They compile the real component C++ against small stub ESPHome
headers with the host C++ compiler and assert on behavior. No ESP32 or ESP-IDF is needed.

## Running

```bash
pip install -r requirements-esphome.txt
python -m pytest tests/ -rs -n auto
```

`-n auto` runs the tests side by side, one per processor (each builds in a folder of its own). About a hundred small
host programs are compiled in a run; `tests/conftest.py` stands in for the compiler with `tests/tools/cxx_cache.py`,
which keeps each program it has made (under `~/.cache/hatch-host-tests`, or `HATCH_TEST_CACHE=<folder>`) and hands it
back when the same preprocessed source is compiled again with the same flags. `HATCH_TEST_CACHE=off` compiles
everything afresh. On four processors: about four minutes the first time, two and a half after that (ten before
either). What is left is mostly the browser test of the page, which runs in real time
(about a minute and a half: it goes in named, timed sections, waits for the page's requests to be answered instead of a
fixed time after each press, and goes on after a section that failed, so one broken step does not hide the rest).

| Needed | For | Without it |
|---|---|---|
| a host C++ compiler (`c++`, C++20) | every compiled test | those tests fail |
| the ESPHome Python package | the schema tests and the speaker pipeline test | the schema tests fail to load; the pipeline test skips |
| ArduinoJson and the micro-wav decoder | the page's request tests (`test_hatch_web.py`), the simulator, the speaker pipeline test | those tests skip |
| `node` | the page's script check | that test skips |

ArduinoJson and micro-wav are looked for in `esphome/.esphome/build/*/managed_components/`, where a firmware build
leaves them. Without a build, fetch them as [the workflow](../.github/workflows/tests.yml) does. `-rs` lists what
skipped and why.

CI runs the suite against the pinned ESPHome release (the gate) and the latest release (early warning, allowed to
fail), with both libraries and `node` present, and runs the page in a real browser against the simulator
(`tests/browser/hatch_web_page.mjs`). `tests/validate_hatch_blueprints.py` needs a Home Assistant environment and
has [its own workflow](../.github/workflows/blueprints.yml).

## Layout

Each `tests/test_<area>.py` compiles `tests/host/<area>/<name>_test.cpp` together with the component sources, using
the stub headers under `tests/host/<area>/`. Include paths are per-area on purpose: every area stubs exactly the
ESPHome surface its component needs. For example, the display area's `uart.h` records every frame written to the
display MCU.

## Adding a test

1. Create `tests/host/<area>/` with the stub headers the component includes.
2. Add a `<name>_test.cpp` with plain `assert()`s and a `main()`.
3. Add `tests/test_<area>.py` that compiles and runs it (copy `test_hatch_display.py`).

## What a config says

`tests/test_configs_validated.py` asks ESPHome itself to resolve each shipped config (`esphome config`, about a second
each: `tests/tools/esphome_config.py`) and looks at the result: packages merged, substitutions filled in, every id
found, every component's own validation run. What the design relies on in a config (which switch keeps travel mode,
that the release image has one updater, that no config programs the power chip) is looked up in that structure. A
config is validated in a copy of the config folder with made-up secrets, so it runs where there are none.

Some tests still read the firmware's C++ source as text. They pin the order of steps in the code that only runs on the
device (who is asked to sign in before an upload is taken, what the web server's task may touch): there is no
stand-in for the device's web server to run that code on a computer yet.
