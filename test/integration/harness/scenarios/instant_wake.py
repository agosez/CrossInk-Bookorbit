"""Instant Wake (spec Phase J), driven on the X4 Classic simulator: a sleep waits in light
sleep for the chosen minutes, so a Power press wakes the running device in place, and only
once that window runs out does the sleep finish the ordinary way (the sleep sync, then deep
sleep). The simulator has no light sleep: it polls Power for the window instead, which
CROSSINK_SIM_INSTANT_WAKE_MS shortens to seconds. Instant Wake is built for the X4 Classic
only, so these scenarios skip on the other profiles."""

from __future__ import annotations

from scenarios.device import enter_pin, write_pin
from server import FRESH_BOOK, load_seed
from sim import SHORT_PWRBTN_SLEEP, UI_THEME_BOOKORBIT, needs, run_simulator, sd_card

X4_CLASSIC = "x4-classic-simulator"
WAKE_BOOK = FRESH_BOOK["instant_wake"]
RUN_TIMEOUT_S = 40
SLEPT = "Instant Wake: light sleep for up to"
WOKEN = "Instant Wake: woken in place"
WINDOW_OVER = "Instant Wake: window over"
BOOTED = "Reset diagnostic:"


def instant_wake_env(window_ms: int) -> dict[str, str]:
    return {"CROSSINK_SIM_INSTANT_WAKE_MS": str(window_ms)}


@needs(X4_CLASSIC)
def scenario_instant_wake_wakes_in_place() -> None:
    """A Power press in the light sleep brings the device back without a restart, into the
    book it went to sleep in, and Battery Use sees the wake."""
    manifest, library = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(shortPwrBtn=SHORT_PWRBTN_SLEEP, instantWakeMinutes=60)
        sim_path = fs.open_book(library[WAKE_BOOK], progress=(1, 0, 10))
        fs.set_asleep_in_book(sim_path)
        output = run_simulator(fs, "8000:POWER:120;12000:POWER:120;18000:QUIT", choice="none",
                               timeout_s=RUN_TIMEOUT_S, wake_into_reader=True, extra_env=instant_wake_env(60000))
        assert SLEPT in output, f"the sleep did not end in light sleep:\n{output[-3000:]}"
        assert WOKEN in output, f"Power did not wake the device in place:\n{output[-3000:]}"
        assert output.count(BOOTED) == 1, "the wake restarted the device"
        after_wake = output[output.index(WOKEN):]
        assert "Boot route: reader" in after_wake, f"the wake did not reopen the book:\n{after_wake[-3000:]}"
        assert "Battery use: wake" in after_wake, f"Battery Use did not record the wake:\n{after_wake[-3000:]}"
        assert WINDOW_OVER not in output and "Entering deep sleep" not in output, "the sleep went on past the wake"


@needs(X4_CLASSIC)
def scenario_instant_wake_pin_lock() -> None:
    """With a Device PIN set, a wake from the light sleep asks for it again before Home."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(shortPwrBtn=SHORT_PWRBTN_SLEEP, instantWakeMinutes=15)
        write_pin(fs, "3142")
        first, at = enter_pin(6000, "3142")
        steps = first + [f"{at + 3000}:POWER:120", f"{at + 7000}:POWER:120"]
        second, end = enter_pin(at + 11000, "3142")
        output = run_simulator(fs, ";".join(steps + second + [f"{end + 4000}:QUIT"]), choice="none",
                               timeout_s=RUN_TIMEOUT_S + 20, extra_env=instant_wake_env(60000))
        assert WOKEN in output, f"Power did not wake the device in place:\n{output[-3000:]}"
        after_wake = output[output.index(WOKEN):]
        assert "Device PIN: locked" in after_wake, f"the wake did not lock:\n{after_wake[-3000:]}"
        locked_at = after_wake.index("Device PIN: locked")
        assert "Boot route:" not in after_wake[:locked_at], "Home opened before the PIN was asked"
        assert "Device PIN: unlocked" in after_wake[locked_at:], f"the PIN did not unlock:\n{after_wake[-3000:]}"
        assert "Boot route: home" in after_wake[locked_at:], f"the unlock did not open Home:\n{after_wake[-3000:]}"
        assert output.count(BOOTED) == 1, "the wake restarted the device"


@needs(X4_CLASSIC)
def scenario_instant_wake_auto_sleep() -> None:
    """The auto-sleep timer ends in the light sleep too, and Power wakes it in place."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(shortPwrBtn=SHORT_PWRBTN_SLEEP, instantWakeMinutes=30, sleepTimeoutMinutes=1)
        output = run_simulator(fs, "70000:POWER:120;76000:QUIT", choice="none", timeout_s=RUN_TIMEOUT_S + 60,
                               extra_env=instant_wake_env(60000))
        assert SLEPT in output, f"the auto-sleep did not end in light sleep:\n{output[-3000:]}"
        assert WOKEN in output, f"Power did not wake the device in place:\n{output[-3000:]}"
        assert "Boot route: home" in output[output.index(WOKEN):], "the wake did not open Home"
        assert output.count(BOOTED) == 1, "the wake restarted the device"


@needs(X4_CLASSIC)
def scenario_instant_wake_hands_off_to_sleep_sync() -> None:
    """When the window runs out untouched, the sleep goes on to the BookOrbit sleep sync,
    behind the same sleep screen."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.enable_sync_on_sleep()
        fs.update_settings(uiTheme=UI_THEME_BOOKORBIT, instantWakeMinutes=15)
        output = run_simulator(fs, "6000:POWER:120", choice="none", timeout_s=90, extra_env=instant_wake_env(3000))
        assert SLEPT in output, f"the sleep did not end in light sleep:\n{output[-3000:]}"
        assert WINDOW_OVER in output, f"the window never ran out:\n{output[-3000:]}"
        over_at = output.index(WINDOW_OVER)
        assert "Restarting into the BookOrbit sleep sync" not in output[:over_at], "the sync ran before the window"
        assert "Restarting into the BookOrbit sleep sync" in output[over_at:], "the window did not hand off"
        assert "Sleep sync over" in output[over_at:], f"the sleep sync never ran to its end:\n{output[-3000:]}"
        assert WOKEN not in output, "the device woke without a press"


@needs(X4_CLASSIC)
def scenario_instant_wake_hands_off_to_deep_sleep() -> None:
    """Without Sync on Sleep, a window that runs out ends in deep sleep, and the next Power
    press is an ordinary wake: a fresh boot."""
    manifest, _ = load_seed()
    with sd_card(manifest) as fs:
        fs.write_settings(shortPwrBtn=SHORT_PWRBTN_SLEEP, instantWakeMinutes=15)
        # The second boot cannot be told to quit: the run ends on its timeout.
        output = run_simulator(fs, "6000:POWER:120;14000:POWER:120", choice="none", timeout_s=24,
                               extra_env=instant_wake_env(3000))
        assert SLEPT in output, f"the sleep did not end in light sleep:\n{output[-3000:]}"
        assert WINDOW_OVER in output, f"the window never ran out:\n{output[-3000:]}"
        over_at = output.index(WINDOW_OVER)
        assert "Entering deep sleep" in output[over_at:], f"the window did not end in deep sleep:\n{output[-3000:]}"
        assert output.count(BOOTED) == 2, f"the press after the window was not a fresh boot:\n{output[-3000:]}"
        assert "Wake route: PowerButton" in output[over_at:], "the second boot was not a power-button wake"
        assert WOKEN not in output, "the device woke in place after the window"
