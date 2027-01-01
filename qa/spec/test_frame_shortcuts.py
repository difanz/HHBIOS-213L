"""The shortcuts around the frame classifier give the answers of the full work."""
import random

import pytest

from qa.spec.legacy_screen import Screen, build_driver

pytestmark = pytest.mark.unit
CORNERS = (b'\xda\xc4\xbf\xb3\xc0\xd9', b'\xc9\xcd\xbb\xba\xc8\xbc', b'\xd6\xc4\xb7\xba\xd3\xbd',
           b'\xd5\xcd\xb8\xb3\xd4\xbe')
NOISE = [*range(0xb3, 0xdf), 0x12, 0x14, 0x18, 0x1e, 0x8a, 0x8d, 0x95, 0xc4, 0xcd, *b' +-[]', 0xa1]
RAILS = b'\xb3\xb3\xb3\xba\xba\xc4\xcd\xda\xbf\xc0\xd9\xc3\xb4\xc2\xc1\xc5\xc9\xbb\xc8\xbc\xcc\xb9'


@pytest.fixture(scope='module')
def driver(assembler, source_dir, tmp_path_factory):
    return build_driver('EGA', tmp_path_factory.mktemp('shortcuts'), source_dir, assembler,
                        ('S_CORNER', 'TextIsFrame', 'D_XRALL'))


def ask(screen, routine, row, column):
    """ZF or AX of a near routine, and every register it must preserve."""
    screen.uc.mem_write(0x8fefe, b'\x00\xff')
    values = dict(CS=0x1000, DS=0xb800, ES=0xb800, SS=0x8000, SP=0xfefe, AX=0x1234,
                  BX=(row*80+column)*2, CX=24, DX=row*256+column, SI=0x9abc, DI=0x1111, BP=0x2222)
    if routine == 'TextIsFrame':
        values['DS'] = 0x1000  # C runs with DS=CS.
    for name, value in values.items():
        screen.put(name, value)
    screen.uc.emu_start(screen.address(routine), 0x1ff00, count=100000)
    if routine == 'TextIsFrame':
        return screen.get('AX') == 1
    for name, value in values.items():
        assert screen.get(name) == (0xff00 if name == 'SP' else value), name
    return bool(screen.get('EFLAGS') & 0x40)


@pytest.mark.parametrize('seed', range(3))
def test_corner_test_agrees_with_the_classifier(driver, seed):
    rng, screen = random.Random(seed), Screen(driver)
    page = [rng.choice(NOISE) for _ in range(2000)]
    for _ in range(40):
        top, left = rng.randrange(23), rng.randrange(76)
        bottom, right = rng.randrange(top+2, 25), rng.randrange(left+2, 80)
        a, bar, b, side, c, d = rng.choice(CORNERS)
        for column in range(left, right):
            page[top*80+column] = page[bottom*80+column] = bar
        for row in range(top, bottom):
            page[row*80+left] = page[row*80+right] = side
        for row, column, byte in ((top, left, a), (top, right, b), (bottom, left, c),
                                  (bottom, right, d)):
            page[row*80+column] = byte
    for row, text in ((3, b'\xc3\xc4[+]'), (4, b'\xb3'), (5, b'\xc3\xc4[-]'), (6, b'\xc0\xc4[ ]')):
        page[row*80+9:row*80+9+len(text)] = text
    screen.uc.mem_write(screen.text_base, bytes(x for byte in page for x in (byte, 7)))
    found = 0
    for row in range(25):
        for column in range(80):
            wanted = ask(screen, 'TextIsFrame', row, column)
            assert ask(screen, 'S_CORNER', row, column) == wanted, (row, column)
            found += wanted
    assert found > 50


@pytest.mark.parametrize('seed', range(4))
def test_vertical_scan_of_changed_columns_equals_a_full_one(driver, seed):
    rng = random.Random(seed)
    partial, full = Screen(driver), Screen(driver)
    columns = [0, 79, *(rng.randrange(80) for _ in range(5))]
    converted = 0
    for step in range(40):
        edits = {}
        for _ in range(rng.randrange(1, 5)):
            column = min(79, max(0, rng.choice(columns)+rng.choice((0, 0, 0, 1, -1))))
            row, kind = rng.randrange(25), rng.random()
            if kind < .4:
                byte = rng.choice(b'\xb3\xba')
                for line in range(row, min(25, row+rng.randrange(1, 9))):
                    edits[line*80+column] = byte
            elif kind < .85:
                edits[row*80+column] = rng.choice(RAILS)
            else:
                for at in range(column, min(80, column+6)):
                    edits[row*80+at] = rng.choice(b' \xd6')
        pages = []
        for screen in (partial, full):
            for at, byte in edits.items():
                screen.uc.mem_write(screen.text_base+at*2, bytes((byte, 7)))
            if screen is full:
                screen.write('D_XRALL', b'\1')
            screen.refresh()
            pages.append(bytes(screen.uc.mem_read(screen.text_base, 4000)))
        assert pages[0] == pages[1], step
        converted += any(pages[0][at*2] != byte for at, byte in edits.items())
    assert converted > 5
    assert partial.pixels() == full.pixels()


def test_one_change_in_a_chinese_page_is_cheap(driver):
    screen = Screen(driver)
    for row in range(25):
        screen.put_text(row, 0, bytes(x for i in range(40)
                                      for x in (0xb0+(row*40+i)*7 % 40, 0xa1+(row*40+i)*13 % 94)))
    screen.refresh()
    screen.put_text(12, 20, b'\xc4\xe3')
    assert screen.cost(screen.refresh)['instructions'] < 40000
