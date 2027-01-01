"""The VESA refresh classifies only rows near a change: same screen, less work."""
import random

import pytest
from unicorn import UC_HOOK_CODE

from qa.spec.test_legacy_refresh import random_text
from qa.spec.test_vesa_api import vesa_driver
from qa.spec.test_vesa_deferred import Console

pytestmark = pytest.mark.unit


def put(console, row, column, text, attribute=7):
    for i, byte in enumerate(text[:80 - column]):
        console.machine.uc.mem_write(0xb8000 + (row * 80 + column + i) * 2, bytes((byte, attribute)))


def forget(console):
    """Classify all rows in every refresh, as before rows were tracked."""
    entry = 0x10000 + console.machine.symbols['refresh_dirty']
    console.machine.uc.hook_add(UC_HOOK_CODE, lambda *unused: console.machine.write('all_marked', b'\1'),
                                begin=entry, end=entry)


@pytest.mark.parametrize('seed', range(8))
def test_row_marks_change_nothing_visible(vesa_driver, seed):
    r = random.Random(seed)
    consoles = quick, full = Console(vesa_driver), Console(vesa_driver)
    forget(full)
    for step in range(24):
        kind, row, column = r.random(), r.randrange(25), r.randrange(80)
        attribute = r.choice([7, 0x1f, 0x70])
        if kind < .6:
            for _ in range(r.randrange(1, 6)):
                text = random_text(r)
                for console in consoles:
                    put(console, row, column, text, attribute)
                row, column = min(24, row + 1), r.choice([column, r.randrange(80)])
        else:
            first, last = (0, 24) if r.random() < .5 else sorted((row, r.randrange(25)))
            call = dict(AX=r.choice([0x0600, 0x0700]) + r.choice([1, 1, 2, 5]), BX=attribute << 8,
                        CX=first << 8, DX=last << 8 | 79)
            for console in consoles:
                console.call(**call)
        for console in consoles:
            console.sync()
        assert quick.text() == full.text(), (seed, step)
        # A scroll moves the text and its shadow together, so its edges are
        # classified by the next change, wherever that is.
        for console in consoles:
            put(console, (row + 12) % 25, 0, '中'.encode('gb2312'), 7 + step % 2)
            console.sync()
        assert quick.text() == full.text(), (seed, step, 'again')
        assert quick.picture() == full.picture(), (seed, step)


@pytest.mark.parametrize('down', [0, 1])
def test_scroll_edges_are_classified_again(vesa_driver, down):
    """A corner becomes a frame when the scroll moves a converted rail next to
    it. Neither row differs from the shadow then."""
    quick, full = Console(vesa_driver), Console(vesa_driver)
    forget(full)
    corner, rail = '└─'.encode('cp437'), '│'.encode('cp437')
    for console in (quick, full):
        if down:
            # Row 10 waits below the block; the rail arrives in its last row.
            put(console, 10, 20, corner)
            put(console, 7, 20, '┌─'.encode('cp437'))
            put(console, 8, 20, rail)
            console.sync()
            console.call(AX=0x0701, BX=0x0700, CX=0, DX=9 << 8 | 79)
        else:
            put(console, 5, 20, '┌─'.encode('cp437'))
            put(console, 7, 20, rail)
            put(console, 8, 20, '└─'.encode('cp437'))
            console.sync()
            console.call(AX=0x0601, BX=0x0700, CX=6 << 8, DX=24 << 8 | 79)
        before = console.text()
        put(console, 18, 0, '中'.encode('gb2312'))
        console.sync()
    row = 10 if down else 5
    assert before[row * 160:(row + 1) * 160] != full.text()[row * 160:(row + 1) * 160]
    assert quick.text() == full.text()
    assert quick.picture() == full.picture()


def test_one_changed_hanzi_classifies_three_rows(vesa_driver):
    console = Console(vesa_driver)
    for row in range(25):
        put(console, row, 0, ('汉字系统的定时刷新程序' * 4)[:40].encode('gb2312'))
    console.sync()
    put(console, 12, 20, '你'.encode('gb2312'))
    count = [0]

    def step(*unused):
        count[0] += 1

    console.machine.uc.hook_add(UC_HOOK_CODE, step)
    console.sync()
    # Before rows were tracked: 337000.
    assert count[0] < 130000
