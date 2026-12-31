"""The EGA, VGA and Hercules refresh: same screen as a full redraw, less work."""
import random
import shutil
import struct

import pytest

from qa.spec.dos import ROOT, run_dos
from qa.spec.legacy_screen import Screen, ascii_glyph, build_driver, hanzi_glyph
from qa.spec.test_application import keyboard_config
from qa.spec.test_dos_display import guest_build
from qa.spec.test_legacy_video_irq import LegacyVideo
from qa.spec.test_xms_guard import build_guest

EXTRA = ('D_XRALL', 'S_ZMXS', 'D_K', 'D_0054')
PHRASES = ['中文测试输入界面', '汉字系统的定时刷新', '最这在他屯', '制表符┌─┐│└┘']
FRAMES = ['┌────┐', '│    │', '└────┘', '╔════╗', '║ab  ║', '╚════╝', '├─┤', '▐▀▀▌', '▐  ▌', '▐▄▄▌',
          '░░▒▒▓', '├─[+] A', '└─[ ] B', '║', '▌', '▐', '[+]']


def driver(name, assembler, source_dir, tmp_path_factory):
    # Hercules draws spaces like any other glyph, so it does not keep D_0054.
    extra = EXTRA[:-1] if name == 'HGA' else EXTRA
    return build_driver(name, tmp_path_factory.mktemp(name), source_dir, assembler, extra)


@pytest.fixture(scope='module', params=['VGA', 'EGA'])
def planar(request, assembler, source_dir, tmp_path_factory):
    return driver(request.param, assembler, source_dir, tmp_path_factory)


@pytest.fixture(scope='module')
def hercules(assembler, source_dir, tmp_path_factory):
    return driver('HGA', assembler, source_dir, tmp_path_factory)


def text_page(screen):
    return bytes(screen.uc.mem_read(0xb8000, 4000))


def random_text(r):
    k = r.random()
    if k < .4:
        return r.choice(PHRASES).encode('gb2312')
    if k < .8:
        return r.choice(FRAMES).encode('cp437')
    return bytes(r.randrange(1, 256) for _ in range(r.randrange(1, 9)))


def compare(quick, full, context=None):
    full.write('D_XRALL', b'\1')
    quick.refresh()
    full.refresh()
    assert text_page(quick) == text_page(full), context
    assert quick.pixels() == full.pixels(), context


@pytest.mark.unit
@pytest.mark.parametrize('first,later', [
    # A corner becomes one when the next row supplies its vertical stroke.
    ([(5, 10, '┌─')], [(6, 10, '│')]),
    ([(6, 10, '└─')], [(5, 10, '│')]),
    # The first pass converts the corner. Only then can the junction to its
    # left, already passed, join it: that is due whenever the next pass runs.
    ([(5, 10, '┴┐')] + [(y, 11, '│') for y in range(6, 9)], [(20, 0, 'x')]),
], ids=['below', 'above', 'next-pass'])
def test_unchanged_row_follows_its_context(planar, first, later):
    quick, full = Screen(planar), Screen(planar)
    for group in (first, later):
        before = text_page(quick)
        for row, column, text in group:
            for machine in (quick, full):
                machine.put_text(row, column, text.encode('cp437'))
        compare(quick, full)
    changed = {i//160 for i in range(4000) if before[i] != text_page(quick)[i]}
    assert changed - {row for row, _, _ in later}, 'the case must affect an unchanged row'


@pytest.mark.unit
@pytest.mark.parametrize('seed', range(6))
def test_refresh_shortcuts_change_nothing_visible(planar, seed):
    """One machine keeps its marks. The other forgets them before every tick,
    so it classifies all 25 rows and repaints every changed row."""
    r = random.Random(seed)
    machines = quick, full = Screen(planar), Screen(planar)
    for step in range(14):
        operation = r.random()
        row, column, attribute = r.randrange(25), r.randrange(80), r.choice([7, 0x1f, 0x70, 0x3e, 0x87])
        if operation < .75:
            for _ in range(r.randrange(1, 5)):
                text = random_text(r)[:80-column]
                rows = range(row, min(25, row+r.choice([1, 1, 4])))
                for machine in machines:
                    for y in rows:
                        machine.put_text(y, column, text, attribute)
                row, column = min(24, row+1), r.choice([column, r.randrange(80)])
        elif operation < .85:
            call = dict(AX=r.choice([0x0601, 0x0702]), BX=attribute << 8, CX=0, DX=0x184f)
            for machine in machines:
                machine.call(**call)
        else:
            for machine in machines:
                for i, byte in enumerate('字'.encode('gb2312')):
                    machine.uc.mem_write(0x450, bytes((min(column, 78)+i, row)))
                    machine.call(AX=0x0900+byte, BX=attribute, CX=1)
        compare(quick, full, (seed, step))
        # A change far away starts another pass over the aliases just written.
        for machine in machines:
            machine.put_text((row+12) % 25, 0, bytes((65+step,)))
        compare(quick, full, (seed, step, 'again'))


@pytest.mark.unit
def test_one_changed_hanzi_costs_one_glyph(planar):
    screen = Screen(planar)
    for row in range(25):
        screen.put_text(row, 0, ('汉字系统的定时刷新程序'*4)[:40].encode('gb2312'))
    screen.refresh()
    screen.put_text(10, 0, '改'.encode('gb2312'))
    cost = screen.cost(screen.refresh)
    # Before: 40 glyphs and 400000 instructions.
    assert cost['font'] == 1
    assert cost['instructions'] < 90000
    assert cost['pixel_write'] == 2*screen.height


@pytest.mark.unit
def test_hanzi_typed_through_bios_is_joined_by_the_next_refresh_of_its_row(planar):
    """Pixels painted by INT 10h say nothing about how the scan would pair
    the same bytes, so an unchanged prefix is not proof of a correct one."""
    screen, reference = Screen(planar), Screen(planar)
    screen.uc.mem_write(0x450, bytes((10, 5)))
    screen.call(AX=0x09d6, BX=7, CX=1)
    screen.call(AX=0x0900, BX=7, CX=1, DX=0)      # breaks the pending pair
    screen.put_text(5, 10, b'\xd6\xd0')
    screen.write('D_XPQ', text_page(screen))
    screen.put_text(5, 40, b'x')
    screen.refresh()
    reference.put_text(5, 10, b'\xd6\xd0')
    reference.put_text(5, 40, b'x')
    reference.refresh()
    assert screen.pixels() == reference.pixels()


def near(machine, entry, **registers):
    machine.uc.mem_write(0x8ff00, struct.pack('<H', 0xff00))
    for name, value in dict(CS=0x1000, SS=0x8000, SP=0xff00, EFLAGS=2, **registers).items():
        machine.put(name, value)
    machine.uc.emu_start(machine.address(entry), 0x1ff00, count=10000)
    assert machine.get('SP') == 0xff02


def rows_of(name, glyph):
    if name == 'EGA':
        return [glyph[0] | glyph[1], *glyph[2:14], glyph[14] | glyph[15]]
    return [*glyph, 0, 0]


def doubled(byte):
    return sum(3 << 2*i for i in range(8) if byte >> i & 1)


@pytest.mark.unit
@pytest.mark.parametrize('wide', [0, 1])
@pytest.mark.parametrize('xor', [0, 1])
def test_glyph_colors(planar, wide, xor):
    screen = Screen(planar)
    glyph = hanzi_glyph(0xd6d0)[:16]
    screen.uc.mem_write(0x70000, glyph)
    screen.write('D_K', bytes((1+wide,)))
    screen.write('D_0054', b'A')
    width = 8 << wide
    full = (1 << width)-1
    for attribute in range(256):
        before = 0x5a5a & full
        for plane in screen.memory.planes:
            for y in range(20):
                plane[1000+y*80:1003+y*80] = b'\x5a'*3
        near(screen, 'S_ZMXS', DS=0x7000, ES=0xa000, SI=0, DI=1000, BX=attribute, BP=0xffff*xor)
        assert screen.get('SI') == 16 and screen.get('DI') == 1000
        assert screen.memory.gc[1] == screen.memory.gc[3] == 0 and screen.memory.mask == 15
        for p, plane in enumerate(screen.memory.planes):
            ink, paper = attribute >> p & 1, attribute >> 4+p & 1
            if xor:
                ink ^= paper
            for y, byte in enumerate(rows_of(screen.name, glyph)):
                mask = doubled(byte) if wide else byte
                want = (mask if ink else 0) | (full ^ mask if paper else 0)
                if xor:
                    want ^= before
                got = int.from_bytes(plane[1000+y*80:1000+y*80+1+wide], 'big')
                assert got == want, (attribute, p, y)
            assert plane[1000+screen.height*80] == 0x5a, 'wrote below the cell'
            assert plane[1001+wide] == 0x5a, 'wrote beside the cell'


@pytest.mark.unit
@pytest.mark.parametrize('attribute', [7, 0x0f, 0x70, 0x1f, 0x80])
def test_hercules_glyph(hercules, attribute):
    machine = LegacyVideo(hercules)
    glyph = ascii_glyph(65)
    machine.uc.mem_write(0x70000, glyph)
    machine.write('D_K', b'\1')
    near(machine, 'S_ZMXS', DS=0x7000, ES=0xb800, SI=0, DI=500, BX=attribute, BP=0)
    assert machine.get('SI') == 16
    for y, byte in enumerate(glyph):
        at = 0xb8000 + 500 + y//4*80 + y % 4*0x2000
        assert machine.uc.mem_read(at, 1)[0] == byte ^ (255 if attribute & 0x70 else 0)


@pytest.mark.unit
@pytest.mark.parametrize('marker,depth,busy', [(0x5835, 1, True), (0x5835, 0, False), (0x1234, 1, False)])
def test_timer_waits_for_the_xms_driver(planar, marker, depth, busy):
    screen = Screen(planar)
    screen.uc.mem_write(0x7f*4, struct.pack('<HH', 0x200, 0x6000))
    screen.uc.mem_write(0x60107, struct.pack('<HB', marker, depth))
    screen.put_text(5, 5, '中'.encode('gb2312'))
    cost = screen.cost(screen.refresh)
    assert cost['font'] == (0 if busy else 1)
    if busy:
        assert screen.read('D_8') == b'\1', 'try again on the next tick'
        screen.uc.mem_write(0x60109, b'\0')
        assert screen.cost(lambda: screen.enter('INT_8', limit=20000000))['font'] == 1


@pytest.mark.dos
@pytest.mark.parametrize('display', ['VGA', 'EGA'])
def test_dos_read5_restores_the_xms_driver(dosbox_binary, guest_build, tmp_path, display):
    build_guest(guest_build, tmp_path)
    files = run_dos(dosbox_binary, tmp_path, [
        'MEMORY BEFORE.TXT', 'XMSENTRY BEFORE.BIN', 'READ5', 'CKBD', display,
        'XMSENTRY LOADED.BIN', 'MEMORY off', 'XMSENTRY FREE.BIN'], timeout=40)
    before, loaded, freed = (files[n+'.BIN'].read_bytes() for n in ('BEFORE', 'LOADED', 'FREE'))
    assert before[0] == 0xeb
    assert loaded[0] == 0xea and loaded[5:] == before[5:]
    assert freed == before
