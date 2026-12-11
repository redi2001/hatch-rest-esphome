"""A device config as ESPHome itself resolves it: packages merged, substitutions filled in, every id checked, every
component's own validation run. `esphome config` does that in about a second and prints the result; a test asks for
it here and looks at the structure, in place of looking for lines of text in a YAML file.

The config is validated in a copy of the config folder with a secrets file of made-up values, so the tests never read
the builder's secrets and run where there are none (GitHub's checks).

  resolved("hatch-release.yaml", update_unsigned="true")   -> the whole config, a dict
  entity(config, "switch", name="Travel Mode")              -> one entry of a list, by id or by name
  lambdas(node)                                             -> every lambda's text under a node, joined
"""
import functools
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

import pytest
import yaml

ROOT = pathlib.Path(__file__).resolve().parents[2]
CONFIGS = ROOT / "esphome"


class Lambda(str):
    """The text of a `!lambda`."""


class _Loader(yaml.SafeLoader):
    pass


def _tagged(loader, suffix, node):
    if isinstance(node, yaml.ScalarNode):
        value = loader.construct_scalar(node)
        return Lambda(value) if suffix == "lambda" else value
    if isinstance(node, yaml.SequenceNode):
        return loader.construct_sequence(node, deep=True)
    return loader.construct_mapping(node, deep=True)


_Loader.add_multi_constructor("!", _tagged)


@functools.lru_cache(maxsize=None)
def _folder():
    """The configs beside the firmware's components, with made-up secrets; made once a run of the tests."""
    folder = pathlib.Path(tempfile.mkdtemp(prefix="hatch-configs-"))
    names = set()
    for source in CONFIGS.glob("*.yaml"):
        if source.name == "secrets.yaml":
            continue
        text = source.read_text()
        names.update(re.findall(r"!secret\s+([A-Za-z0-9_]+)", text))
        (folder / source.name).write_text(text)
    for extra in CONFIGS.iterdir():
        if extra.is_dir() and extra.name not in (".esphome", "__pycache__"):
            os.symlink(extra, folder / extra.name)
    # (Not a key anything uses: thirty-two counted bytes, since ESPHome refuses an all-zero one.)
    key = "AQIDBAUGBwgJCgsMDQ4PEBESExQVFhcYGRobHB0eHyA="
    (folder / "secrets.yaml").write_text("".join(
        f'{name}: "{key if "key" in name else "made-up-for-tests"}"\n' for name in sorted(names)))
    import atexit
    atexit.register(shutil.rmtree, folder, ignore_errors=True)
    return folder


@functools.lru_cache(maxsize=None)
def _resolved(name, subs):
    pytest.importorskip("esphome", reason="ESPHome is not installed here")
    command = [sys.executable, "-m", "esphome"]
    for key, value in subs:
        command += ["-s", key, value]
    done = subprocess.run([*command, "config", name], cwd=_folder(), capture_output=True, text=True, timeout=300)
    assert done.returncode == 0 and "Configuration is valid" in done.stderr + done.stdout, \
        f"{name} is not a valid config:\n{(done.stdout + done.stderr)[-3000:]}"
    return _plain(yaml.load(done.stdout, Loader=_Loader))


def _plain(node):
    """ESPHome prints what looks like a password between two "do not show" marks: taken off, the value stays."""
    if isinstance(node, dict):
        return {key: _plain(value) for key, value in node.items()}
    if isinstance(node, list):
        return [_plain(value) for value in node]
    if isinstance(node, str) and "\\033[8m" in node:
        return type(node)(node.replace("\\033[8m", "").replace("\\033[28m", ""))
    return node


def resolved(name, **subs):
    return _resolved(name, tuple(sorted(subs.items())))


def entity(config, domain, id=None, name=None):
    """The one entry of config[domain] with this id or this name."""
    found = [e for e in config.get(domain) or [] if (id is not None and e.get("id") == id) or (name is not None and e.get("name") == name)]
    assert len(found) == 1, f"{domain} {id or name}: {len(found)} found"
    return found[0]


def names(config):
    """Every entity name in the config, whichever component made it."""
    out = set()

    def walk(node):
        if isinstance(node, dict):
            if isinstance(node.get("name"), str):
                out.add(node["name"])
            for value in node.values():
                walk(value)
        elif isinstance(node, list):
            for value in node:
                walk(value)
    walk(config)
    return out


def lambdas(node):
    """The text of every lambda under a node, one after the other."""
    out = []

    def walk(n):
        if isinstance(n, Lambda):
            out.append(str(n))
        elif isinstance(n, dict):
            for value in n.values():
                walk(value)
        elif isinstance(n, list):
            for value in n:
                walk(value)
    walk(node)
    return "\n".join(out)


def action(config, name):
    """One of the config's Home Assistant actions (api: actions:), by name."""
    found = [a for a in (config.get("api") or {}).get("actions") or [] if a.get("action") == name]
    assert len(found) == 1, f"action {name}: {len(found)} found"
    return found[0]
