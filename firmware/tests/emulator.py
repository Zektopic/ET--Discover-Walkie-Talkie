"""Runs the finished firmware files, unchanged, on emulated chips that share an emulated radio channel.

The processor cores come from Unicorn. The chip blocks the firmware uses, the nRF24L01+ and the air
between two radios are modelled here, from the chip manuals. This finds mistakes in the program. It
cannot prove that a real board works: analog parts, real radio range and chip quirks are not in it.
"""
import heapq
import math
import os
import random
import struct
import subprocess

import numpy as np
import unicorn as U
from unicorn import arm_const as A
from unicorn import riscv_const as R

HERE = os.path.dirname(os.path.abspath(__file__))
TRAP = 0x00F00000                      # interrupt handlers "return" here
SLOT_RAW = 108
CYCLES_PER_INSTRUCTION = 1.6           # rough, includes flash wait states

PORT = {"A": 0, "B": 1, "C": 2}


def board_pins():
    """Reads board.h, so the emulator is wired the way the firmware thinks the board is."""
    pins = {}
    for line in open(os.path.join(HERE, "..", "src", "board.h")):
        w = line.split("/*")[0].split(None, 2)
        if len(w) == 3 and w[0] == "#define" and "(" not in w[1]:
            v = w[2].strip()
            if v.startswith("PIN("):
                port, n = v[4:-1].split(",")
                pins[w[1]] = PORT[port.strip().strip("'")] * 16 + int(n)
            elif v.isdigit():
                pins[w[1]] = int(v)
    return pins


class Air:
    def __init__(self, loss=0.0, seed=1):
        self.radios, self.sent, self.loss = [], [], loss
        self.rng = random.Random(seed)
        self.jam = None                # function(time) -> True while interference covers everything

    def transmit(self, sender, start, end, key, payload):
        p = dict(sender=sender, start=start, end=end, key=key, payload=payload)
        self.sent = [q for q in self.sent if q["end"] > start - 0.05] + [p]
        for r in self.radios:
            if r is not sender:
                r.dev.at(end, lambda r=r, p=p: r.arrive(p))

    def spoiled(self, p):
        if self.jam and self.jam(p["start"]):
            return True
        if self.rng.random() < self.loss:
            return True
        return any(q is not p and q["key"][0] == p["key"][0] and q["start"] < p["end"] and q["end"] > p["start"]
                   for q in self.sent)


class Nrf24:
    """nRF24L01+ with the features the firmware uses."""
    RESET = {0x00: 0x08, 0x01: 0x3F, 0x02: 0x03, 0x03: 0x03, 0x04: 0x03, 0x05: 0x02, 0x06: 0x0E,
             0x11: 0, 0x1C: 0, 0x1D: 0}

    def __init__(self, dev, air):
        self.dev, self.air, self.present = dev, air, True
        air.radios.append(self)
        self.power_on()

    def power_on(self):
        self.reg = dict(self.RESET)
        self.addr = {0x0A: bytes([0xE7] * 5), 0x10: bytes([0xE7] * 5)}
        self.rx, self.tx, self.flags = [], [], 0
        self.ce, self.csn, self.rx_since, self.busy_until, self.cmd = 0, 1, None, 0.0, None
        self.powered_at = None
        self.n_sent = self.n_got = self.n_overflow = 0
        self.rx_time, self.rx_mark = 0.0, None

    # --- pins
    def irq(self):
        return 0 if self.present and self.flags & ~self.reg[0] & 0x70 else 1

    def _mode(self):
        t = self.dev.time
        on = self.ce and self.reg[0] & 3 == 3
        if on and self.rx_since is None:
            assert t - self.powered_at > 0.0015, "receiver used before its crystal is running"
            self.rx_since = t
        if not on and self.rx_since is not None:
            self.rx_time += t - self.rx_since
            self.rx_since = None
        self._try_send()

    def set_ce(self, v):
        self.ce = v
        self._mode()

    def _try_send(self):
        t = self.dev.time
        if not (self.ce and self.reg[0] & 3 == 2 and self.tx) or t < self.busy_until:
            return
        payload = self.tx[0]
        rate = 250e3 if self.reg[6] & 0x20 else 2e6 if self.reg[6] & 8 else 1e6
        bits = 8 * (1 + 5 + len(payload) + (2 if self.reg[0] & 4 else 1))
        start = t + 130e-6
        end = start + bits / rate
        assert end - start < 0.004
        self.busy_until = end
        self.n_sent += 1
        self.air.transmit(self, start, end, (self.reg[5], rate, self.addr[0x10], self.reg[0] & 0x0C), payload)
        self.dev.at(end, self._sent)

    def _sent(self):
        if self.tx:
            self.tx.pop(0)
        self.flags |= 0x20
        self.busy_until = 0
        self._try_send()

    def arrive(self, p):
        rate = 250e3 if self.reg[6] & 0x20 else 2e6 if self.reg[6] & 8 else 1e6
        key = (self.reg[5], rate, self.addr[0x0A], self.reg[0] & 0x0C)
        if self.rx_since is None or self.rx_since + 130e-6 > p["start"] or key != p["key"]:
            return
        assert self.reg[1] == 0, "auto acknowledge is on"
        assert self.reg[2] & 1 and self.reg[0x11] == len(p["payload"])
        if self.air.spoiled(p):
            return
        if len(self.rx) >= 3:
            self.n_overflow += 1
            return
        self.rx.append(p["payload"])
        self.n_got += 1
        self.flags |= 0x40

    # --- bus
    def select(self, csn):
        if self.csn and not csn:
            self.cmd, self.buf = None, []
        if csn and not self.csn and self.cmd is not None:
            self._finish()
        self.csn = csn

    def _finish(self):
        c, b = self.cmd, self.buf
        if c & 0xE0 == 0x20 and b:
            r = c & 0x1F
            if r in self.addr:
                assert len(b) == 5
                self.addr[r] = bytes(b)
            elif r == 7:
                self.flags &= ~b[0]
            else:
                if r in (5, 6):
                    assert not self.ce, "frequency or rate changed while on air"
                if r == 0 and b[0] & 2 and not self.reg[0] & 2:
                    self.powered_at = self.dev.time
                self.reg[r] = b[0]
                if r == 0:
                    self._mode()
        elif c == 0xA0:
            assert len(b) == 32
            if len(self.tx) < 3:
                self.tx.append(bytes(b))
            self._try_send()
        elif c == 0x61 and self.rx:
            self.rx.pop(0)
        elif c == 0xE1:
            self.tx = []
        elif c == 0xE2:
            self.rx = []

    def transfer(self, v):
        if self.csn or not self.present:
            return 0xFF if not self.present else 0
        if self.cmd is None:
            self.cmd = v
            return self.flags | (0x0E if not self.rx else 0)
        n = len(self.buf)
        self.buf.append(v)
        c = self.cmd
        if c & 0xE0 == 0:
            r = c & 0x1F
            if r == 7:
                return self.flags | (0x0E if not self.rx else 0)
            if r == 0x17:
                return (not self.rx) | (len(self.rx) >= 3) << 1 | (not self.tx) << 4 | (len(self.tx) >= 3) << 5
            if r in self.addr:
                return self.addr[r][n]
            return self.reg[r]
        if c == 0x61:
            return self.rx[0][n] if self.rx else 0
        return 0


class Device:
    def __init__(self, chip, air, ppm=0.0, crystal=True, serial=1, flash=None, build="build"):
        self.chip, self.arm = chip, chip == "stm32f103"
        self.pins = board_pins()
        self.speed = 1 + ppm * 1e-6
        self.crystal = crystal
        self.serial = serial
        base = os.path.join(HERE, "..", build, chip, "walkie-talkie")
        self.image = open(base + ".bin", "rb").read()
        nm = ("arm-none-eabi-" if self.arm else "riscv64-unknown-elf-") + "nm"
        self.sym = {}
        for line in subprocess.check_output([nm, base + ".elf"], text=True).splitlines():
            w = line.split()
            if len(w) == 3:
                self.sym[w[2]] = int(w[0], 16)
        blank = b"\xff\xff" if self.arm else b"\x39\xe3"
        self.blank = blank
        self.nv = flash if flash is not None else bytearray(blank * 2048)
        self.time = 0.0
        self.queue, self.qn = [], 0
        self.radio = Nrf24(self, air)
        self.mic = lambda t: np.zeros_like(t)      # volts at the microphone pin, around the bias
        self.battery = 4.0
        self.pressed = set()
        self.log = ""
        self.played = []                           # (time, pwm values, top)
        self.pin_history = []
        self.resets = 0
        self.reset()

    # ------------------------------------------------------------------ core
    def reset(self):
        self.queue = [e for e in self.queue if e[3] is None]
        if self.arm:
            self.uc = U.Uc(U.UC_ARCH_ARM, U.UC_MODE_THUMB | U.UC_MODE_MCLASS)
        else:
            self.uc = U.Uc(U.UC_ARCH_RISCV, U.UC_MODE_RISCV32)
        uc = self.uc
        image = self.image
        if not self.arm:
            # Two registers only WCH has. Everything else runs as built.
            # The same goes for WCH's interrupt table mode, which standard RISC-V calls reserved:
            # the value written is caught here and checked at every interrupt.
            for word in (0xBC029073, 0x80401073, 0x30529073):
                w = struct.pack("<I", word)
                assert image.count(w) == 1
                self.mtvec_at = image.index(w)
                image = image.replace(w, struct.pack("<I", 0x13))
            self.mtvec = 0
        self.flash_base = 0x08000000 if self.arm else 0
        uc.mem_map(0x08000000, 0x10000)
        if not self.arm:
            uc.mem_map(0, 0x10000)
        uc.mem_write(self.flash_base, image)
        uc.mem_write(0x0800F000, bytes(self.nv))
        uc.mem_map(0x20000000, 0x5000)
        uc.mem_write(0x20000000, os.urandom(0x5000))    # real memory starts with rubbish
        uc.mem_map(TRAP, 0x1000)
        uc.mem_map(0x1FFFF000, 0x1000)
        uc.mem_write(0x1FFFF7E8, struct.pack("<III", 0x12340000 + self.serial * 7919, 0x5678, self.serial))
        uc.mmio_map(0x40000000, 0x24000, self._rd, 0x40000000, self._wr, 0x40000000)
        uc.mmio_map(0xE000E000, 0x2000, self._rd, 0xE000E000, self._wr, 0xE000E000)
        uc.hook_add(U.UC_HOOK_BLOCK, self._block)
        uc.hook_add(U.UC_HOOK_MEM_WRITE, self._flash_write, begin=0x08000000, end=0x0800FFFF)
        if not self.arm:
            uc.hook_add(U.UC_HOOK_CODE, self._mtvec, begin=self.mtvec_at, end=self.mtvec_at)
        self.reg = {}
        self.odr = [0, 0, 0]
        self.cr = [[0x44444444, 0x44444444] for _ in range(3)]
        self.hz = 8e6
        self.tick_period = None
        self.next_tick = self.next_half = math.inf
        self.half = 0
        self.flash_cr, self.flash_keys = 0x80, []
        self.wdt = None
        self.spi_in = 0
        self.dma_isr = 0
        self.max_slot_load = 0.0
        self.busy = 0.0
        self.fast_time, self.fast_since = 0.0, None
        self.sleeping = False
        self.pending = []
        self.started = False
        self.error = None
        if self.arm:
            sp, pc = struct.unpack("<II", image[:8])
            uc.reg_write(A.UC_ARM_REG_SP, sp)
            self.pc = pc
        else:
            self.pc = 0

    def _mtvec(self, uc, *_):
        self.mtvec = uc.reg_read(R.UC_RISCV_REG_T0)

    def word(self, name, size=4):
        return int.from_bytes(self.uc.mem_read(self.sym[name], size), "little")

    def poke(self, name, value, size=4):
        self.uc.mem_write(self.sym[name], int(value).to_bytes(size, "little"))

    def at(self, t, fn):
        """Things outside the program: button presses, arriving packets."""
        self.qn += 1
        heapq.heappush(self.queue, (t, self.qn, fn, None))

    def _spend(self, cycles):
        self.time += cycles / (self.hz * self.speed)

    def _next_event(self):
        q = self.queue[0][0] if self.queue else math.inf
        return min(q, self.next_tick, self.next_half)

    def _block(self, uc, address, size, _):
        if address == self.sleep_at:
            self.sleeping = True
            uc.emu_stop()
            return
        self._spend(size / (2.6 if self.arm else 2.9) * CYCLES_PER_INSTRUCTION)
        if self.time >= self.stop_at:
            self.resume = address
            uc.emu_stop()

    def _pc(self):
        return self.uc.reg_read(A.UC_ARM_REG_PC if self.arm else R.UC_RISCV_REG_PC)

    def _run(self, pc, stop_at):
        self.stop_at, self.resume, self.sleeping = stop_at, None, False
        self.sleep_at = self.sym["hal_sleep"] & ~1
        self.uc.emu_start(pc | 1 if self.arm else pc, TRAP)
        if self.error:
            raise self.error
        return self._pc() & ~1

    def step(self, limit):
        """Run until the next event, or skip to it when the program sleeps."""
        ev = min(self._next_event(), limit)
        if self.sleeping:
            self.time = max(self.time, ev)
        elif self.time < ev:
            t0 = self.time
            self.pc = self._run(self.pc, ev)
            self.busy += self.time - t0
            if self.sleeping:
                self.busy_done = self.time
            return
        self._events()

    def _events(self):
        while self.queue and self.queue[0][0] <= self.time:
            heapq.heappop(self.queue)[2]()
        if self.wdt is not None and self.time - self.wdt > 2.0:
            raise AssertionError("%s: watchdog bites at %.3f s" % (self.chip, self.time))
        if self.next_half <= self.time:
            self._audio_half()
            self._interrupt(27)
        if self.next_tick <= self.time:
            self.next_tick += self.tick_period / self.speed
            self._interrupt(12 if not self.arm else 15)

    def _interrupt(self, n):
        uc = self.uc
        if self.arm:
            handler = struct.unpack("<I", uc.mem_read(self.flash_base + 4 * n, 4))[0]
            en = self.reg.get(0xE000E100, 0)
            assert n == 15 or en >> (n - 16) & 1
        else:
            table = self.sym["vectors"]
            assert self.mtvec == table | 3
            handler = struct.unpack("<I", uc.mem_read(table + 4 * n, 4))[0]
            assert self.reg.get(0xE000E100, 0) >> n & 1
            assert uc.reg_read(R.UC_RISCV_REG_MSTATUS) & 8, "interrupts are off"
        ctx = uc.context_save()
        was = self.sleeping
        t0 = self.time
        if self.arm:
            uc.reg_write(A.UC_ARM_REG_SP, (uc.reg_read(A.UC_ARM_REG_SP) - 32) & ~7)
            uc.reg_write(A.UC_ARM_REG_LR, TRAP | 1)
        else:
            before = [uc.reg_read(R.UC_RISCV_REG_X0 + i) for i in range(1, 32)]
            uc.reg_write(R.UC_RISCV_REG_MEPC, TRAP)
            uc.reg_write(R.UC_RISCV_REG_MSTATUS, 0x1880)
        end = self._run(handler, math.inf)
        assert end == TRAP, "handler ended at %x" % end
        if not self.arm:
            assert before == [uc.reg_read(R.UC_RISCV_REG_X0 + i) for i in range(1, 32)], "handler broke a register"
        uc.context_restore(ctx)
        self._spend(24)
        self.busy += self.time - t0
        if was:                        # a sleeping program returns from hal_sleep
            lr = uc.reg_read(A.UC_ARM_REG_LR if self.arm else R.UC_RISCV_REG_X1)
            self.pc = lr & ~1
        self.sleeping = False

    # ------------------------------------------------------------------ sound
    def _audio_half(self):
        r = self.reg
        period = self.slot_time
        assert r[0x40012408] >> 17 & 7 == 4
        ram = r[0x40020014]
        n = np.arange(SLOT_RAW)
        t = self.next_half - period + n * period / SLOT_RAW
        mic_on = self.level("PIN_MIC_EN") == self.pins["MIC_EN_ON"]
        assert self.mode("PIN_MIC_EN") == 2
        v = 1.23 + self.mic(t) * mic_on
        code = np.clip(np.rint(v / 3.3 * 4095), 0, 4095).astype("<u2")
        self.uc.mem_write(ram + 2 * SLOT_RAW * self.half, code.tobytes())
        self.dma_isr |= 4 if self.half == 0 else 2
        # The other half starts playing now. If the program was late it holds old sound.
        other = 1 - self.half
        pwm = np.frombuffer(bytes(self.uc.mem_read(r[0x40020064] + 2 * SLOT_RAW * other, 2 * SLOT_RAW)), "<u2")
        self.played.append((self.next_half, pwm, r[0x40012C2C], self.amp_on()))
        self.max_slot_load = max(self.max_slot_load, self.busy / period)
        self.busy = 0.0
        self.half = other
        self.next_half += period

    def _audio_check(self):
        """The sound hardware runs when timer, converter and both DMA channels are set up."""
        r = self.reg
        g = lambda a: r.get(a, 0)
        on = g(0x40000400) & 1 and g(0x40012C00) & 1 and g(0x40020008) & 1 and g(0x40020058) & 1
        if on and self.next_half == math.inf:
            assert self.hz > 60e6, "sound started at the slow clock"
            assert g(0x4000042C) == g(0x40012C2C)
            assert g(0x40000404) == 0x20 and g(0x40012408) & 0x1E0101 == 0x180101
            assert g(0x40020008) == 0x25A7 and g(0x40020058) == 0x05B1
            assert g(0x4002000C) == g(0x4002005C) == 2 * SLOT_RAW
            assert g(0x40020010) == 0x4001244C
            ch = self.pins["PWM_CHANNEL"]
            assert g(0x40020060) == 0x40012C34 + 4 * (ch - 1)
            assert g(0x40012C44) == 0x8000 and g(0x40012C0C) == 0x100 and g(0x40012C20) == 1 << 4 * (ch - 1)
            assert r[0x4002101C] & 2 and r[0x40021018] & 0x5A00 == 0x5A00, "a block has no clock"
            assert self.mode("PIN_PWM") in (0xA, 0xB) and self.mode("PIN_MIC") == 0
            assert g(0x40012434) == self.pins["ADC_CH_MIC"]
            assert (self.hz / 6) <= 14e6
            rate = self.hz / (g(0x40012C2C) + 1)
            assert abs(rate - 64000) < 1, rate
            self.slot_time = SLOT_RAW / rate / self.speed
            self.busy = 0.0
            self.half = 0
            self.next_half = self.time + self.slot_time
        if not on:
            self.next_half = math.inf

    def amp_on(self):
        return self.level("PIN_AMP_EN") == self.pins["AMP_EN_ON"]

    def sound(self, t0, t1):
        """What the speaker wire carries, after the output filter: (times, value -1..1)."""
        t, v, a = [], [], []
        for when, pwm, top, amp in self.played:
            if t0 <= when < t1:
                t.append(when + np.arange(SLOT_RAW) / 64000 / self.speed)
                v.append(pwm / (top + 0.0) * 2 - 1)
                a.append(np.full(SLOT_RAW, amp))
        if not t:
            return np.zeros(0), np.zeros(0), np.zeros(0, bool)
        t, v, a = map(np.concatenate, (t, v, a))
        k = 1 - math.exp(-2 * math.pi * 7000 / 64000)
        out, y1, y2 = np.empty_like(v), 0.0, 0.0
        for i, x in enumerate(v):
            y1 += k * (x - y1)
            y2 += k * (y1 - y2)
            out[i] = y2
        return t, out, a.astype(bool)

    # ------------------------------------------------------------------ pins
    def mode(self, name):
        p = self.pins[name]
        return self.cr[p >> 4][p >> 3 & 1] >> 4 * (p & 7) & 15

    def level(self, name):
        p = self.pins[name]
        return self.odr[p >> 4] >> (p & 15) & 1

    def _pins_changed(self, port, old):
        for name in ("PIN_NRF_CSN", "PIN_NRF_CE", "PIN_AMP_EN", "PIN_LED_TX", "PIN_LED_RX"):
            p = self.pins[name]
            if p >> 4 == port and (old ^ self.odr[port]) >> (p & 15) & 1:
                v = self.level(name)
                if name == "PIN_NRF_CSN":
                    self.radio.select(v)
                elif name == "PIN_NRF_CE":
                    self.radio.set_ce(v)
                else:
                    self.pin_history.append((self.time, name, v))

    def _idr(self, port):
        v = self.odr[port]
        for name in ("PIN_PTT", "PIN_UP", "PIN_DOWN", "PIN_CH"):
            p = self.pins[name]
            if p >> 4 == port:
                assert self.mode(name) == 8 and self.level(name), name + " has no pull-up"
                if name in self.pressed:
                    v &= ~(1 << (p & 15))
        p = self.pins["PIN_NRF_IRQ"]
        if p >> 4 == port:
            v = v & ~(1 << (p & 15)) | self.radio.irq() << (p & 15)
        return v

    def press(self, t0, t1, name):
        self.at(t0, lambda: self.pressed.add(name))
        self.at(t1, lambda: self.pressed.discard(name))

    # ------------------------------------------------------------------ registers
    def _rd(self, uc, offset, size, base):
        try:
            return self._read(base + offset)
        except Exception as e:                       # Unicorn swallows errors in callbacks
            self.error = e
            uc.emu_stop()
            return 0

    def _wr(self, uc, offset, size, value, base):
        try:
            self._write(base + offset, value)
        except Exception as e:
            self.error = e
            uc.emu_stop()

    def _read(self, a):
        r = self.reg
        self._spend(2)
        if 0x40010800 <= a < 0x40011400:
            port, off = divmod(a - 0x40010800, 0x400)
            if off < 8:
                return self.cr[port][off >> 2]
            return self._idr(port) if off == 8 else self.odr[port]
        if a == 0x40021000:
            v = r.get(a, 0x81) & ~(1 << 25 | 1 << 17)      # the ready flags are not writable
            return v | 2 | (v & 1 << 16 and self.crystal) << 17 | (v >> 24 & 1) << 25
        if a == 0x40021004:
            v = r.get(a, 0)
            return v & ~0xC | (v & 3) << 2
        if a == self.spi + 8:
            return 3
        if a == self.spi + 12:
            return self.spi_in
        if a == 0x40012408:                          # self-clearing converter bits
            return r.get(a, 0) & ~0x40000C
        if a == 0x40012400:
            return 2 if self.adc_done else 0
        if a == 0x4001244C:
            ch = r[0x40012434]
            if ch == 17:
                return round(1200 / 3300 * 4095)
            assert ch == self.pins["ADC_CH_BAT"]
            ratio = self.pins["BAT_DIV_NUM"] / self.pins["BAT_DIV_DEN"]
            return min(4095, round(self.battery / ratio / 3.3 * 4095))
        if a == 0x40020000:
            return self.dma_isr
        if a == 0x40013800:
            return 0x80
        if a == 0x4002200C:
            return 0
        if a == 0x40022010:
            return self.flash_cr
        return r.get(a, 0)

    adc_done = False
    spi = 0x40013000

    def _write(self, a, v):
        r = self.reg
        self._spend(1)
        if 0x40010800 <= a < 0x40011400:
            assert r.get(0x40021018, 0) & 0xC == 0xC, "pins used before their clock is on"
            port, off = divmod(a - 0x40010800, 0x400)
            if off < 8:
                self.cr[port][off >> 2] = v
            elif off == 0x10:
                old = self.odr[port]
                self.odr[port] = (old | v & 0xFFFF) & ~(v >> 16)
                self._pins_changed(port, old)
            else:
                raise AssertionError("pin register %x" % off)
            return
        old = r.get(a, 0)
        r[a] = v
        if a in (0x40021000, 0x40021004):
            self._clock()
        elif a == self.spi + 12:
            cr = r[self.spi]
            assert cr & 0x344 == 0x344 and cr & 3 == 0, "radio bus settings"
            div = 2 << (cr >> 3 & 7)
            bus = self.hz if self.spi == 0x40013000 else self.hz / (2 if r.get(0x40021004, 0) >> 10 & 1 else 1)
            assert bus / div <= 10e6, "radio bus too fast"
            for p, m in (("PIN_NRF_SCK", 0xB), ("PIN_NRF_MOSI", 0xB), ("PIN_NRF_MISO", 4)):
                assert self.mode(p) == m
            self.spi_in = self.radio.transfer(v & 0xFF)
            self._spend(8 * div * self.hz / bus)
        elif a == 0x40012408:
            if v & 1 << 22:
                assert v & 0x9E0001 == 0x9E0001, hex(v)
                self.adc_done = True
            self._audio_check()
        elif a == 0x40012400:
            self.adc_done = False
        elif a == 0x40020004:
            self.dma_isr &= ~v
        elif a in (0x40000400, 0x40012C00, 0x40020008, 0x40020058):
            self._audio_check()
        elif a == 0x40013804:
            baud = self.hz / r[0x40013808]
            assert abs(baud / 115200 - 1) < 0.02 and self.mode("PIN_UART_TX") in (0xA, 0xB)
            self.log += chr(v & 0xFF)
        elif a == 0x40003000:
            if v == 0xCCCC:
                assert r[0x40003004] == 4 and r[0x40003008] == 1250
            if v in (0xCCCC, 0xAAAA) and (v == 0xCCCC or self.wdt is not None):
                self.wdt = self.time
        elif a == 0x40022004:
            self.flash_keys = (self.flash_keys + [v])[-2:]
            if self.flash_keys == [0x45670123, 0xCDEF89AB]:
                self.flash_cr &= ~0x80
        elif a == 0x40022010:
            if v & 0x80:
                self.flash_cr = 0x80
            else:
                assert not self.flash_cr & 0x80, "flash is locked"
                self.flash_cr = v & ~0x40
                if v & 0x42 == 0x42:
                    self._erase(r[0x40022014])
        elif a == 0xE000E010 and self.arm:
            assert v == 7
            self._tick(r[0xE000E014] + 1)
        elif a == 0xE000F000 and not self.arm and v & 1:
            assert v == 0xF
            self._tick(r[0xE000F010] + 1)
        elif a == 0xE000F000 and not self.arm:
            self.next_tick = math.inf
        del old

    def _tick(self, n):
        self.tick_period = n / self.hz
        assert abs(self.tick_period - 0.001) < 1e-6, "tick is %f ms" % (self.tick_period * 1000)
        self.next_tick = self.time + self.tick_period / self.speed

    def _clock(self):
        r = self.reg
        cr, cfg = r.get(0x40021000, 0x81), r.get(0x40021004, 0)
        hse = 8e6 if cr & 1 << 16 and self.crystal else 0
        src = cfg & 3
        if src == 0:
            hz = 8e6
        elif src == 1:
            hz = hse
        else:
            assert cr & 1 << 24
            mul = min((cfg >> 18 & 15) + 2, 16)
            hz = (hse if cfg & 1 << 16 else 4e6) * mul
            if self.arm:
                assert r.get(0x40022000) == 0x12, "flash too slow for this clock"
                assert hz <= 72e6
            assert cfg >> 8 & 7 >= 4 or hz <= 36e6, "slow bus too fast"
        assert hz > 0, "switched to a clock that is not running"
        if hz > 60e6 and self.fast_since is None:
            self.fast_since = self.time
        if hz < 60e6 and self.fast_since is not None:
            self.fast_time += self.time - self.fast_since
            self.fast_since = None
        self.hz = hz

    # ------------------------------------------------------------------ flash
    def _erase(self, a):
        size = 1024 if self.arm else 4096
        assert 0x0800F000 <= a < 0x08010000 and a % size == 0
        self.uc.mem_write(a, self.blank * (size // 2))
        self._spend(self.hz * 0.03)

    def _flash_write(self, uc, access, a, size, value, _):
        try:
            assert self.flash_cr & 0x81 == 1 and size == 2 and a >= 0x0800F000, "bad flash write at %x" % a
            assert bytes(uc.mem_read(a, 2)) == self.blank, "flash written twice at %x" % a
        except AssertionError as e:
            self.error = e
            uc.emu_stop()

    def saved(self):
        return bytearray(self.uc.mem_read(0x0800F000, 4096))


def run(devices, until):
    while True:
        d = min(devices, key=lambda x: x.time)
        if d.time >= until:
            return
        d.step(min(until, d.time + 0.0002) if not d.sleeping else until)
