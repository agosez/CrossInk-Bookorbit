"""Wi-Fi at Home on the PSRAM boards: the saved network joins in the background outside a
book, the web page answers there, and the radio stays off in a book or with the setting
off. The simulator's Wi-Fi stub joins at once, so each run checks the page itself."""

from __future__ import annotations

import contextlib
import os
import subprocess
import time
import urllib.error
import urllib.request

from server import load_seed
from sim import PROGRAM, VERBOSE, SimFs, free_portal_port, needs, sd_card

# The simulator profiles built with CROSSINK_APP_HOME_WIFI (!FREEINK_MCU_C3).
HOME_WIFI_SIM_ENVS = ("x4-classic-simulator", "sticky-simulator", "x4-pro-simulator")
# Boot, the first Home paint and the join are done well inside this.
PAGE_TIMEOUT_S = 30
# How long a run that must not serve the page is watched before it is called quiet.
QUIET_S = 12


@contextlib.contextmanager
def booted(fs: SimFs, input_script: str = "", wake_into_reader: bool = False):
    """The simulator booted normally on the card, its port 80 on a free local port. Yields
    (base URL, a function returning the log so far)."""
    port = free_portal_port()
    env = os.environ.copy()
    env.update(SDL_VIDEODRIVER="dummy", CROSSPOINT_SIM_SD=str(fs.fs), CROSSPOINT_SIM_HTTP_PORT=str(port))
    for name in ("CROSSINK_SIMULATOR_SMOKE_TEST", "CROSSINK_SIM_BOOKORBIT_CHOICE",
                 "CROSSINK_SIM_BOOKORBIT_QUIT_AFTER_SYNC"):
        env.pop(name, None)
    env["CROSSPOINT_SIM_INPUT_SCRIPT"] = input_script
    if wake_into_reader:
        env["CROSSPOINT_SIM_WAKE_REASON"] = "power"
    log_path = fs.root / "simulator.log"
    with log_path.open("w") as log:
        process = subprocess.Popen([str(PROGRAM)], cwd=fs.root, env=env, stdout=log, stderr=subprocess.STDOUT)
        try:
            yield f"http://127.0.0.1:{port}", lambda: log_path.read_text(errors="replace")
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            if VERBOSE:
                print(log_path.read_text(errors="replace"))


def page_answers(url: str) -> bool:
    try:
        with urllib.request.urlopen(url + "/", timeout=1) as response:
            return response.status == 200
    except (OSError, urllib.error.URLError):
        return False


def wait_for_page(url: str, log, timeout_s: float = PAGE_TIMEOUT_S) -> None:
    deadline = time.monotonic() + timeout_s
    while not page_answers(url):
        assert time.monotonic() < deadline, f"the web page never answered:\n{log()[-3000:]}"
        time.sleep(0.2)


def assert_quiet(url: str, log, what: str) -> None:
    deadline = time.monotonic() + QUIET_S
    while time.monotonic() < deadline:
        assert not page_answers(url), f"the web page answered {what}:\n{log()[-3000:]}"
        time.sleep(0.5)


@needs(*HOME_WIFI_SIM_ENVS)
def scenario_home_wifi_serves_web_page() -> None:
    """From a boot to Home, the saved network joins without a screen of its own and the web
    page answers, named library.local, with the file list served from the card."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs, booted(fs) as (url, log):
        wait_for_page(url, log)
        with urllib.request.urlopen(url + "/api/files?path=/", timeout=5) as response:
            assert response.status == 200, f"file list failed: {response.status}"
        output = log()
        assert "HOMEWIFI" in output and "-> connected" in output, "Wi-Fi at Home never reported its join"
        assert "http://library.local/" in output, "the web page was not announced as library.local"
        assert "WifiSelection" not in output, "a Wi-Fi screen opened for the background join"


@needs(*HOME_WIFI_SIM_ENVS)
def scenario_home_wifi_off_in_book() -> None:
    """Waking into a book leaves the radio off: no join, no web page."""
    manifest, library = load_seed()
    with sd_card(manifest) as fs:
        sim_path = fs.open_book(library[0])
        fs.set_asleep_in_book(sim_path)
        with booted(fs, wake_into_reader=True) as (url, log):
            assert_quiet(url, log, "inside a book")
            assert "-> connected" not in log(), "Wi-Fi at Home joined inside a book"


@needs(*HOME_WIFI_SIM_ENVS)
def scenario_home_wifi_returns_after_book() -> None:
    """Back from a book to Home brings Wi-Fi at Home and the web page back."""
    manifest, library = load_seed()
    with sd_card(manifest) as fs:
        sim_path = fs.open_book(library[0])
        fs.set_asleep_in_book(sim_path)
        with booted(fs, input_script="8000:BACK:120", wake_into_reader=True) as (url, log):
            wait_for_page(url, log, timeout_s=PAGE_TIMEOUT_S + 8)
            assert "-> connected" in log(), "Wi-Fi at Home did not rejoin on Home"


@needs(*HOME_WIFI_SIM_ENVS)
def scenario_home_wifi_setting_off() -> None:
    """With Wi-Fi at Home switched off, Home leaves the radio alone and serves no page."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.update_settings(wifiAtHome=0)
        with booted(fs) as (url, log):
            assert_quiet(url, log, "with Wi-Fi at Home off")
            assert "-> connected" not in log(), "Wi-Fi at Home joined while switched off"
