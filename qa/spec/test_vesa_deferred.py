"""BIOS text output paints at most once per tick, and nothing is lost."""
import random
import struct

import pytest
from unicorn import UC_HOOK_CODE

from qa.spec.planar_memory import PlanarMemory
from qa.spec.test_font20 import FontMachine
from qa.spec.test_vesa_api import Driver, vesa_driver

pytestmark = pytest.mark.unit

PITCH, BLANK = 100, b' \x07' * 2000


class Adapter(PlanarMemory):
    """Readable sequencer and graphics registers for the state save."""

    def __init__(self, machine, planes):
        self.registers = {0x3c4: [3, 1, 15, 0, 6], 0x3ce: [0, 0, 0, 0, 0, 0, 5, 15, 255]}
        self.selected = {0x3c4: 0, 0x3ce: 0}
        super().__init__(machine, planes)

    def out(self, uc, port, size, value, user):
        base = port & ~1
        if port == base:
            self.selected[base] = value & 255
            if size == 1:
                return
            value >>= 8
        self.registers[base][self.selected[base]] = value & 255
        self.mask = self.registers[0x3c4][2]
        self.gc = self.registers[0x3ce]

    def input(self, uc, port, size, user):
        base = port & ~1
        if port == base:
            return self.selected[base]
        return self.registers[base][self.selected[base]]


class Console:
    def __init__(self, image):
        font = FontMachine(image)
        self.machine = Driver(image, lambda m: None, software_interrupt=lambda target, number:
                              font.interrupt(target.uc, number, None))
        font.uc = self.machine.uc
        m = self.machine
        m.write('font_selected', b'\1')
        m.uc.mem_write(0xf0000, b'\xcd\xf2\xcb')
        m.uc.mem_write(0xe000a, b'NO EMS!!')
        m.write('banked_text_allowed', b'\1')
        m.write('screen', struct.pack('<4H', 800, 600, PITCH, 0xa000))
        m.run('font_open', limit=10000000)
        assert m.get('AX') == 1
        m.write('active', b'\1')
        m.uc.mem_write(0xb8000, BLANK)
        self.refreshes = 0
        entry = 0x10000 + m.symbols['refresh_dirty']
        m.uc.hook_add(UC_HOOK_CODE, self.observe, begin=entry, end=entry)
        self.memory = Adapter(m, [bytes(65536)] * 4)
        self.advance(3)
        self.sync()

    def observe(self, *unused):
        self.refreshes += 1

    def call(self, **registers):
        self.machine.run(limit=50000000, **registers)

    def advance(self, ticks=1):
        count, = struct.unpack('<I', self.machine.uc.mem_read(0x46c, 4))
        self.machine.uc.mem_write(0x46c, struct.pack('<I', count + ticks))

    def tick(self):
        self.advance()
        self.machine.run('tick', limit=50000000)

    def sync(self):
        self.call(AX=0x1500, BX=0)

    def text(self):
        return bytes(self.machine.uc.mem_read(0xb8000, 4000))

    def picture_with_caret(self):
        self.sync()
        return [bytes(plane[:25 * 23 * PITCH]) for plane in self.memory.planes]

    def picture(self):
        """Pixels of the text rows with the caret removed."""
        self.call(AX=0x0100, CX=0x2000)
        self.sync()
        return [bytes(plane[:25 * 23 * PITCH]) for plane in self.memory.planes]


@pytest.fixture
def console(vesa_driver):
    return Console(vesa_driver)


def test_burst_paints_first_character_and_then_waits_for_the_tick(console):
    console.advance(3)
    console.refreshes = 0
    console.call(AX=0x0e41, BX=7)
    assert console.refreshes == 1, 'a typed character must appear at once'
    for character in b'BCDEFGH':
        console.call(AX=0x0e00 | character, BX=7)
    assert console.refreshes == 1
    assert console.text()[:16:2] == b'ABCDEFGH'
    assert console.machine.uc.mem_read(0x450, 2) == b'\x08\0'
    console.tick()
    assert console.refreshes == 2, 'one tick paints the whole burst'
    console.tick()
    console.tick()
    assert console.refreshes == 2


def test_caret_moves_draw_once_per_tick(console):
    draws = []
    entry = 0x10000 + console.machine.symbols['raster_cursor']
    console.machine.uc.hook_add(UC_HOOK_CODE, lambda *unused: draws.append(1), begin=entry, end=entry)
    console.advance(3)
    for column in range(10, 20):
        console.call(AX=0x0200, BX=0, DX=0x0500 | column)
    assert len(draws) == 2, 'the first move erases and draws at once'
    assert console.machine.uc.mem_read(0x450, 2) == bytes((19, 5))
    burst = console.picture_with_caret()
    console.advance(3)
    console.call(AX=0x0200, BX=0, DX=0)
    console.advance(3)
    console.call(AX=0x0200, BX=0, DX=0x0513)
    assert console.picture_with_caret() == burst


@pytest.mark.parametrize('function', [0x0d00, 0x1500, 0x1412])
def test_pixel_observers_see_earlier_output(console, function):
    console.advance(3)
    console.call(AX=0x0e41, BX=7)
    console.call(AX=0x0e42, BX=7)
    before = console.refreshes
    console.call(AX=function, BX=0, CX=1, DX=1, SI=0, ES=0x6000, DI=0)
    assert console.refreshes == before + 1


@pytest.mark.parametrize('seed', range(6))
def test_coalesced_scrolls_match_a_full_repaint(vesa_driver, seed):
    """Random output leaves the same pixels as drawing the final text once."""
    choose = random.Random(seed)
    console = Console(vesa_driver)
    phrase = '中文测试abc ISAS'.encode('gb2312')
    for step in range(60):
        kind = choose.randrange(6)
        if kind < 2:
            for character in phrase + b'\r\n':
                console.call(AX=0x0e00 | character, BX=7)
        elif kind == 2:
            top, bottom = sorted((choose.randrange(25), choose.randrange(25)))
            console.call(AX=choose.choice((0x0600, 0x0700)) + choose.randrange(4),
                         BX=choose.choice((0x0700, 0x1e00)), CX=top << 8, DX=bottom << 8 | 79)
        elif kind == 3:
            console.call(AX=0x0200, BX=0, DX=choose.randrange(25) << 8 | choose.randrange(79))
        elif kind == 4:
            console.call(AX=0x0900 | choose.randrange(65, 91), BX=0x1e, CX=choose.randrange(1, 9))
        else:
            console.tick()
    text = console.text()
    fresh = Console(vesa_driver)
    fresh.machine.uc.mem_write(0xb8000, text)
    picture = console.picture()
    assert any(map(any, picture))
    assert picture == fresh.picture()
    assert console.text() == text == fresh.text()
