#!/usr/bin/env python3
"""Two emulated radios talk to each other with the real firmware files. See emulator.py."""
import multiprocessing
import os
import sys
import time
import traceback

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from emulator import Air, Device, run  # noqa: E402

ST, CH = "stm32f103", "ch32v203"
BOOT = 0.6                             # both are up and quiet after this


def tone(hz=1000, volts=0.3):
    return lambda t: volts * np.sin(2 * np.pi * hz * t)


def quality(dev, t0, t1, hz):
    """Median signal-to-noise ratio (dB, 300-6000 Hz) and level of a tone, in 32 ms pieces."""
    t, v, amp = dev.sound(t0, t1)
    assert len(v) and amp.all(), "speaker is off"
    snr, level = [], []
    for i in range(0, len(v) - 2048, 2048):
        s = np.abs(np.fft.rfft(v[i:i + 2048] * np.blackman(2048))) ** 2
        f = np.fft.rfftfreq(2048, 1 / 64000)
        sig = abs(f - hz) < 110
        band = (f > 300) & (f < 6000) & ~sig
        snr.append(10 * np.log10(s[sig].sum() / s[band].sum()))
        level.append(np.sqrt(2) * np.std(v[i:i + 2048]))
    return float(np.median(snr)), float(np.median(level))


def heard(dev, t0, t1, hz):
    """First and last moment the tone is clearly audible."""
    t, v, amp = dev.sound(t0, t1)
    if not len(v):
        return None
    w = 192
    n = len(v) // w
    e = np.abs((v[:n * w].reshape(n, w) * np.exp(-2j * np.pi * hz * t[:n * w].reshape(n, w))).mean(1)) * 2
    loud = np.nonzero((e > 0.04) & amp[:n * w:w])[0]
    return (t[loud[0] * w], t[loud[-1] * w + w - 1]) if len(loud) else None


def talk(a, b, loss=0.0, ppm=50, **kw):
    air = Air(loss)
    x = Device(a, air, ppm=ppm, serial=1, **kw)
    y = Device(b, air, ppm=-ppm, serial=2)
    x.mic = y.mic = tone()
    x.press(BOOT, BOOT + 1.0, "PIN_PTT")
    run([x, y], BOOT + 1.6)
    assert "radio ok" in x.log and "radio ok" in y.log
    first, last = heard(y, BOOT, BOOT + 1.03, 1000)
    snr, level = quality(y, BOOT + 0.3, BOOT + 0.95, 1000)
    assert first - BOOT < 0.06, "heard after %.0f ms" % (1000 * (first - BOOT))
    assert last > BOOT + 1.0
    assert not any(amp for t, _, _, amp in x.played if BOOT + 0.05 < t < BOOT + 1.0), "talker hears itself"
    assert snr > 20 and level > 0.1
    assert y.radio.n_overflow == 0 and x.radio.rx_since and y.radio.rx_since
    load = max(x.max_slot_load, y.max_slot_load)
    assert load < 0.6
    line = y.log.split("heard ")[1].split("\r")[0]
    return "%.0f dB, starts %.0f ms after the button, %s, processor at most %.0f%% busy" % (
        snr, 1000 * (first - BOOT), line, 100 * load)


def reply_and_busy():
    """Talking while the other talks waits its turn, then works."""
    air = Air()
    x, y = Device(ST, air, serial=1), Device(CH, air, serial=2)
    x.mic, y.mic = tone(700), tone(1500)
    x.press(BOOT, BOOT + 0.6, "PIN_PTT")
    y.press(BOOT + 0.3, BOOT + 1.2, "PIN_PTT")        # too early: must wait for x
    run([x, y], BOOT + 1.8)
    on = [t for t, n, v in y.pin_history if n == "PIN_LED_TX" and v and t > BOOT]
    assert len(on) == 1 and BOOT + 0.6 < on[0] < BOOT + 0.65, on
    f, l = heard(x, BOOT + 0.6, BOOT + 1.8, 1500)
    assert f < BOOT + 0.72 and l > BOOT + 1.18, (f, l)
    return "second talker starts %.0f ms after the first lets go" % (1000 * (on[0] - BOOT - 0.6))


def nap():
    """After 20 s of quiet the receiver naps, and still catches a call."""
    air = Air()
    x, y = Device(ST, air, serial=1), Device(CH, air, serial=2)
    x.mic = tone()
    marks = {}
    y.at(21, lambda: marks.update(rx=y.radio.rx_time, fast=y.fast_time, t=y.time))
    y.at(24, lambda: marks.update(rx2=y.radio.rx_time, fast2=y.fast_time))
    x.press(24.013, 24.6, "PIN_PTT")
    run([x, y], 25)
    f, _ = heard(y, 24, 25, 1000)
    share = (marks["rx2"] - marks["rx"]) / 3
    assert share < 0.16, share
    assert marks["fast2"] == marks["fast"], "fast clock while napping"
    assert f - 24.013 < 0.13, f
    return "receiver on %.0f%% of the time, call heard %.0f ms after the button" % (share * 100, 1000 * (f - 24.013))


def settings(chip):
    """Volume and channel buttons, saving, switching off and on, and channel separation."""
    air = Air()
    x, y = Device(chip, air, serial=1), Device(ST, air, serial=2)
    for i in range(2):
        x.press(BOOT + i * 0.2, BOOT + 0.1 + i * 0.2, "PIN_UP")
    x.press(BOOT + 0.5, BOOT + 0.6, "PIN_CH")
    y.mic = tone()
    y.press(BOOT + 1.2, BOOT + 1.6, "PIN_PTT")
    run([x, y], BOOT + 5)
    assert "channel 2" in x.log and "heard" not in x.log, x.log
    nv = x.saved()
    assert nv[0:2] == bytes([0x81, 0x5A]), nv[:4].hex()
    air = Air()
    x, y = Device(chip, air, serial=1, flash=nv), Device(ST, air, serial=2, flash=None)
    y.mic = tone()
    y.press(BOOT, BOOT + 0.1, "PIN_CH")
    y.press(BOOT + 0.7, BOOT + 1.2, "PIN_PTT")
    run([x, y], BOOT + 1.7)
    assert "volume 8, channel 2" in x.log and "heard" in x.log, x.log
    return "kept over a restart"


def radio_faults():
    """No radio at switch-on, then plugged in, then a supply dip that wipes its settings."""
    air = Air()
    x, y = Device(CH, air, serial=1), Device(ST, air, serial=2)
    x.mic = y.mic = tone()
    x.radio.present = False

    def back():
        x.radio.power_on()
        x.radio.present, x.radio.ce = True, x.level("PIN_NRF_CE")

    x.at(1.5, back)
    x.at(2.5, back)
    y.press(5, 5.4, "PIN_PTT")
    x.press(6, 6.4, "PIN_PTT")
    run([x, y], 7)
    assert "radio not found" in x.log and x.log.count("radio ok") == 2, x.log
    assert "lost its settings" in x.log and "heard" in x.log and "heard" in y.log
    return "found again both times"


def battery():
    air = Air()
    out = []
    for volts, can_talk in ((3.4, True), (3.2, False), (0.0, True)):
        x, y = Device(ST, air, serial=1), Device(CH, air, serial=2)
        x.battery = volts
        x.press(BOOT, BOOT + 0.3, "PIN_PTT")
        x.press(12, 12.3, "PIN_PTT")
        run([x, y], 13)
        assert "battery %d mV" % round(volts * 100) in x.log.replace("0 mV", " mV") or volts == 0 or \
            abs(int(x.log.split("battery ")[1].split()[0]) - volts * 1000) < 30, x.log
        n = x.log.count("talk\r\n")
        assert n == (2 if can_talk else 1), (volts, n)
        out.append("%.1f V %s" % (volts, "talks" if can_talk else "refuses"))
        air.radios.clear()
    return ", ".join(out)


def stuck_button():
    air = Air()
    x, y = Device(CH, air, serial=1), Device(ST, air, serial=2)
    x.press(BOOT, 9, "PIN_PTT")
    x.at(1.0, lambda: x.poke("talk_time", (x.word("hal_ms") - 59900) & 0xFFFFFFFF))
    run([x, y], 2)
    assert x.log.count("talk\r\n") == 1 and x.radio.rx_since and "heard" in y.log
    end = [t for t, n, v in x.pin_history if n == "PIN_LED_TX" and not v and t > BOOT][0]
    assert 1.05 < end < 1.2, end
    return "stops, and does not start again until the button is let go"


def mic_test(chip):
    air = Air()
    x = Device(chip, air, serial=1)
    x.mic = tone()
    x.press(0, 0.4, "PIN_CH")
    run([x], 1.6)
    snr, _ = quality(x, 0.6, 1.5, 1000)
    assert x.radio.n_sent == 0 and "microphone test" in x.log and snr > 20
    return "%.0f dB, nothing sent on air" % snr


def interference():
    """Whole bursts vanish: 4 ms every 60 ms, like a busy Wi-Fi neighbour."""
    air = Air()
    air.jam = lambda t: t % 0.06 < 0.004
    x, y = Device(ST, air, serial=1), Device(CH, air, serial=2)
    x.mic = tone()
    x.press(BOOT, BOOT + 1.0, "PIN_PTT")
    run([x, y], BOOT + 1.5)
    frames, lost = [int(w) for w in y.log.split("heard ")[1].replace(",", "").split()[0:3:2]]
    assert lost <= frames * 0.02, (frames, lost)
    snr, _ = quality(y, BOOT + 0.3, BOOT + 0.95, 1000)
    return "%d of %d frames missing, %.0f dB" % (lost, frames, snr)


CASES = [
    ("STM32 talks to CH32V203", talk, (ST, CH), {}),
    ("CH32V203 talks to STM32", talk, (CH, ST), {}),
    ("same chip both ends (CH32V203)", talk, (CH, CH), {}),
    ("10% of packets lost", talk, (ST, CH), dict(loss=0.1)),
    ("STM32 without its crystal, 1% off", talk, (ST, CH), dict(crystal=False, ppm=5000)),
    ("CH32V203 without its crystal, 1% off", talk, (CH, ST), dict(crystal=False, ppm=-5000)),
    ("interference bursts", interference, (), {}),
    ("both want to talk", reply_and_busy, (), {}),
    ("napping while idle", nap, (), {}),
    ("volume and channel, STM32", settings, (ST,), {}),
    ("volume and channel, CH32V203", settings, (CH,), {}),
    ("radio missing or upset", radio_faults, (), {}),
    ("battery levels", battery, (), {}),
    ("stuck talk button", stuck_button, (), {}),
    ("microphone test, STM32", mic_test, (ST,), {}),
    ("microphone test, CH32V203", mic_test, (CH,), {}),
]


def one(i):
    name, fn, args, kw = CASES[i]
    t = time.time()
    try:
        return True, name, fn(*args, **kw), time.time() - t
    except Exception:
        return False, name, "\n" + "".join(traceback.format_exc().splitlines(True)[-7:]), time.time() - t


if __name__ == "__main__":
    want = [i for i, c in enumerate(CASES) if len(sys.argv) < 2 or sys.argv[1] in c[0]]
    ok = True
    with multiprocessing.Pool(min(len(want), os.cpu_count() or 1)) as pool:
        for good, name, text, sec in pool.imap(one, want):
            ok &= good
            print("%s %-38s %s (%.0f s)" % ("ok  " if good else "FAIL", name, text, sec), flush=True)
    sys.exit(not ok)
