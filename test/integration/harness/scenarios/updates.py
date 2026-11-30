"""The quiet update check (spec Phase N3): every sleep sync with Wi-Fi asks GitHub for the
latest release and leaves the answer in /.crosspoint/update_notice.txt ("tag\\n0|1\\n"), and
the next time Home shows, a small popup offers a newer build once. The simulator has no
GitHub: CROSSINK_SIM_LATEST_RELEASE stands in for the latest release (a tag, "none" or
"fail"), both for the sleep sync's check and for the updater Download restarts into. The
check is built for the PSRAM boards only, so these scenarios skip on the C3 profiles."""

from __future__ import annotations

import json

from server import load_seed
from sim import POWER_PRESS, UI_THEME_BOOKORBIT, SimFs, needs, run_simulator, sd_card

UPDATE_SIM_ENVS = ("x4-classic-simulator", "sticky-simulator", "x4-pro-simulator")
NOTICE = "update_notice.txt"
# Build numbers far above any the simulator names itself with (a hand build is build 0).
NEWER = "v2.0.0+bookorbit.1.build.999"
OLDER_SHOWN = "v2.0.0+bookorbit.1.build.900"
CHECKED = "Update check: build 999 available"
SHOWN = "Update popup shown for " + NEWER
SLEEP_SYNC_OVER = "Sleep sync over"


def release_env(release: str) -> dict[str, str]:
    return {"CROSSINK_SIM_LATEST_RELEASE": release}


def write_notice(fs: SimFs, tag: str, shown: bool) -> None:
    (fs.crosspoint / NOTICE).write_text(f"{tag}\n{1 if shown else 0}\n")


def read_notice(fs: SimFs) -> str | None:
    path = fs.crosspoint / NOTICE
    return path.read_text() if path.exists() else None


def skip_whats_new(fs: SimFs) -> None:
    """What's New shows over Home first on a fresh card; the update popup waits behind it."""
    path = fs.crosspoint / "state.json"
    state = json.loads(path.read_text()) if path.exists() else {}
    state["releaseNotesSeen"] = 0xFFFF
    path.write_text(json.dumps(state))


def update_sleep_sync(fs: SimFs, release: str) -> str:
    output = run_simulator(fs, POWER_PRESS, choice="none", timeout_s=90, extra_env=release_env(release))
    assert SLEEP_SYNC_OVER in output, f"the sleep sync never ran to its end:\n{output[-3000:]}"
    return output


@needs(*UPDATE_SIM_ENVS)
def scenario_sleep_sync_update_check() -> None:
    """The sleep sync notes a newer release after the Home refresh and device scan, before
    the downloads, and replaces an older notice whose popup was already shown. A failed check
    leaves the notice alone; a check that finds nothing newer removes it."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        fs.update_settings(uiTheme=UI_THEME_BOOKORBIT)
        write_notice(fs, OLDER_SHOWN, shown=True)

        output = update_sleep_sync(fs, NEWER)
        assert CHECKED in output, f"the sleep sync did not note the newer release:\n{output[-3000:]}"
        checked_at = output.index(CHECKED)
        assert "Device scan:" in output[:checked_at], "the update check ran before the device scan"
        assert output.index(CHECKED) < output.index(SLEEP_SYNC_OVER), "the update check ran after the sync"
        assert read_notice(fs) == f"{NEWER}\n0\n", f"unexpected notice: {read_notice(fs)!r}"

        # Marked shown so the next boots' Home leaves the notice alone before the sleep.
        write_notice(fs, NEWER, shown=True)
        output = update_sleep_sync(fs, "fail")
        assert "Update check failed" in output, f"the failed check was not reported:\n{output[-3000:]}"
        assert read_notice(fs) == f"{NEWER}\n1\n", "a failed check changed the notice"

        output = update_sleep_sync(fs, "none")
        assert "Update check: no newer release" in output, f"the empty check was not reported:\n{output[-3000:]}"
        assert read_notice(fs) is None, "a check without a newer release kept the notice"


@needs(*UPDATE_SIM_ENVS)
def scenario_update_popup_download() -> None:
    """Home offers the noted build in a popup; Download restarts into the updater, which
    installs it without asking again, and the popup is recorded as shown."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        skip_whats_new(fs)
        write_notice(fs, NEWER, shown=False)
        # The updater boot cannot be told to quit: the run ends on its timeout.
        output = run_simulator(fs, "6000:CONFIRM:120", choice="none", timeout_s=30,
                               extra_env=release_env(NEWER))
        assert SHOWN in output, f"Home did not show the update popup:\n{output[-3000:]}"
        assert "Update popup: Download" in output, f"Confirm did not choose Download:\n{output[-3000:]}"
        after = output[output.index("Update popup: Download"):]
        assert f"Installing {NEWER} without a second confirm" in after, \
            f"the updater asked again or never checked:\n{after[-3000:]}"
        assert read_notice(fs) == f"{NEWER}\n1\n", f"the popup was not recorded as shown: {read_notice(fs)!r}"


@needs(*UPDATE_SIM_ENVS)
def scenario_update_popup_later() -> None:
    """The popup never covers a book: a wake into one leaves it waiting until Home. Later
    closes it without a restart, and it does not come back for the same build."""
    manifest, library = load_seed()
    with sd_card(manifest) as fs:
        sim_path = fs.open_book(library[0])
        fs.set_asleep_in_book(sim_path)
        skip_whats_new(fs)
        write_notice(fs, NEWER, shown=False)
        script = ";".join([
            "8000:BACK:120",      # the book -> Home, where the popup shows on Download
            "11000:DOWN:120",     # Later
            "11800:CONFIRM:120",
            "14000:QUIT",
        ])
        output = run_simulator(fs, script, choice="none", timeout_s=40, wake_into_reader=True,
                               extra_env=release_env(NEWER))
        assert "Boot route: reader" in output, f"the wake did not open the book:\n{output[-3000:]}"
        assert SHOWN in output, f"Home did not show the update popup:\n{output[-3000:]}"
        assert output.index("Boot route: reader") < output.index(SHOWN), "the popup showed before the book"
        assert "Update popup: Later" in output, f"Later did not close the popup:\n{output[-3000:]}"
        assert "Update popup: Download" not in output, "Later restarted into the updater"
        assert read_notice(fs) == f"{NEWER}\n1\n", f"Later was not recorded: {read_notice(fs)!r}"

        output = run_simulator(fs, "8000:QUIT", choice="none", timeout_s=20, extra_env=release_env(NEWER))
        assert "Update popup shown" not in output, "the popup came back for the same build"
