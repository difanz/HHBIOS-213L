"""EGA, VGA and HGA merge the scrolls between two refreshes. Nothing else may change."""
import random
import shutil
import subprocess

import pytest

from qa.spec.build import build_mixed
from qa.spec.dos import ROOT, run_dos
from qa.spec.legacy_screen import Screen, build_driver
from qa.spec.test_application import keyboard_config
from qa.spec.test_dos_display import guest_build
from qa.spec.test_legacy_refresh import near

EXTRA = ('S_SCPOST', 'S_SCSYNC', 'D_SCN', 'D_LASTMODE', 'K_INT8', 'D_0050')
WORDS = ['中文测试输入界面', '汉字系统的定时刷新', '最这在他']


@pytest.fixture(scope='module', params=['VGA', 'EGA', 'HGA'])
def driver(request, assembler, source_dir, tmp_path_factory):
    return build_driver(request.param, tmp_path_factory.mktemp('scroll'), source_dir, assembler, EXTRA)


class Console(Screen):
    def __init__(self, fixture, merge=True):
        super().__init__(fixture)
        if not merge:
            self.write('S_SCPOST', b'\xf8\xc3')         # CLC, RET: scroll now
        self.uc.mem_write(0x44a, b'\x50')
        self.bios = lambda: None

    def type(self, data):
        for byte in data:
            self.call(AX=0x0e00+byte, BX=7)

    def text(self):
        return bytes(self.uc.mem_read(self.text_base, 4000))

    def cursor(self, row, column):
        self.uc.mem_write(0x450, bytes((column, row)))

    def pending(self):
        return self.read('D_SCN')[0]

    def repaint(self):
        self.write('D_LASTMODE', b'\xff')
        self.refresh()
        return self.pixels()


def pair(driver):
    return Console(driver), Console(driver, merge=False)


def burst(machine, lines=2):
    machine.cursor(24, 0)
    for i in range(lines):
        machine.type(b'%d\r\n' % i)


def same(merged, direct, context=None):
    assert merged.text() == direct.text(), context
    assert merged.uc.mem_read(0x450, 2) == direct.uc.mem_read(0x450, 2), context


@pytest.mark.unit
@pytest.mark.parametrize('seed', range(6))
def test_any_mixture_ends_in_the_same_screen(driver, seed):
    r = random.Random(seed)
    machines = merged, direct = pair(driver)
    seen = 0
    for m in machines:
        m.cursor(20, 0)
    for step in range(14):
        kind = r.random()
        if kind < .55:
            line = b''.join(r.choice([w.encode('gb2312') for w in WORDS] + [b'C:\\>dir ', b'x'*r.randrange(1, 60)])
                            for _ in range(r.randrange(3)))[:100] + b'\r\n'*r.randrange(1, 4)
            cut = r.randrange(len(line)+1)              # may split a Hanzi
            for m in machines:
                m.type(line[:cut])
            if r.random() < .3:
                for m in machines:
                    m.refresh()
            for m in machines:
                m.type(line[cut:])
        elif kind < .75:
            top, bottom = sorted((r.randrange(25), r.randrange(25)))
            left, right = r.choice([(0, 79), (0, 79), sorted((r.randrange(80), r.randrange(80)))])
            call = dict(AX=r.choice([0x600, 0x600, 0x700])+r.randrange(4), BX=r.choice([7, 0x1f, 0]) << 8,
                        CX=top << 8 | left, DX=bottom << 8 | right)
            for _ in range(r.randrange(1, 4)):
                for m in machines:
                    m.call(**call)
        elif kind < .85:
            row, column, count = r.randrange(25), r.randrange(80), r.randrange(1, 40)
            for m in machines:
                m.cursor(row, column)
                m.call(AX=0x0941, BX=0x1e, CX=count)
        elif kind < .89:
            # EGA and HGA draw the prompt line over a text row and restore it.
            for m in machines:
                m.call(AX=0x1400, BX=0)
                m.call(AX=0x1401, BX=0x1700, CX=5, DX=0x41)
                assert m.pending() == 0 or m.name == 'VGA'
            if r.random() < .5:
                for m in machines:
                    m.refresh()
            if r.random() < .7:
                for m in machines:
                    m.call(AX=0x1404)
        elif kind < .95:
            row, column = r.randrange(25), r.randrange(70)
            for m in machines:
                m.put_text(row, column, WORDS[2].encode('gb2312'), 0x1f)
        else:
            row, column = r.randrange(25), r.randrange(80)
            for m in machines:
                m.cursor(row, column)
                m.call(AX=0x0800, BX=0)
            assert merged.get('AX') == direct.get('AX')
        seen += merged.pending() > 0
        same(merged, direct, (seed, step))
        assert direct.pending() == 0
        if r.random() < .4:
            for m in machines:
                m.refresh()
            assert merged.pending() == 0
            assert merged.pixels() == direct.pixels(), (seed, step)
            for m in machines:
                m.call(AX=0x1404)           # a redraw does not spare the prompt line
            assert merged.pixels() == merged.repaint() == direct.repaint(), (seed, step)
    assert seen, 'nothing was merged'


@pytest.mark.unit
def test_long_output_moves_the_pixels_once(driver):
    merged, direct = pair(driver)
    for m in (merged, direct):
        burst(m)
        m.refresh()
        m.cursor(24, 0)
    lines = b''.join(b'line %d\r\n' % i for i in range(12))

    def listing(machine):
        machine.type(lines)
        machine.refresh()

    quick, slow = merged.cost(lambda: listing(merged)), direct.cost(lambda: listing(direct))
    same(merged, direct)
    assert merged.repaint() == direct.repaint()
    assert quick['pixel_read'] < slow['pixel_read'] / 4


@pytest.mark.unit
@pytest.mark.parametrize('call', [dict(AX=0x0701, BX=0x700, CX=0, DX=0x184f), dict(AX=0x140c),
                                  dict(AX=0x1813), dict(AX=0x0c0f, CX=1, DX=1)],
                         ids=['scroll down', 'shadow address', 'redraw', 'pixel'])
def test_functions_that_need_the_pixels_get_them(driver, call):
    machine = Console(driver)
    burst(machine)
    assert machine.pending()
    machine.type(b'later \xd6\xd0')
    machine.call(**call)
    assert machine.pending() == 0 and machine.read('IN_INT10') == b'\0'
    if call['AX'] != 0x0701:
        pixels = machine.pixels()
        redrawn = machine.repaint()
        if call['AX'] == 0x0c0f:        # the pixel itself is not text
            pixels, redrawn = ([plane[80:] for plane in planes] for planes in (pixels, redrawn))
        assert pixels == redrawn


@pytest.mark.unit
def test_first_scroll_after_quiet_is_visible_at_once(driver):
    machine = Console(driver)
    machine.put_text(10, 3, b'up')
    machine.refresh()
    before = machine.pixels()
    machine.cursor(24, 0)
    machine.type(b'\n')
    assert machine.pending() == 0 and machine.pixels() != before
    machine.type(b'\n')
    assert machine.pending() == 1
    machine.refresh()               # draws
    machine.refresh()               # quiet
    machine.type(b'\n')
    assert machine.pending() == 0


@pytest.mark.unit
def test_prompt_line_saves_the_scrolled_pixels(driver):
    merged, direct = pair(driver)
    for m in (merged, direct):
        for row in range(25):
            m.put_text(row, 0, b'line %d' % row)
        m.refresh()
        burst(m, 3)
        m.call(AX=0x1400, BX=0)
        m.call(AX=0x1401, BX=0x1700, CX=5, DX=0x41)
        m.refresh()
        m.call(AX=0x1404)
    assert any(map(any, merged.pixels()))
    assert merged.pixels() == direct.pixels()


@pytest.mark.unit
@pytest.mark.parametrize('attribute', [0x07, 0x1f, 0x70, 0x87])
def test_blank_rows_have_the_background_of_a_space(driver, attribute):
    machine = Console(driver, merge=False)
    for call in (0x0603, 0x0702, 0x0600):
        machine.call(AX=call, BX=attribute << 8, CX=0x0203, DX=0x1040)
        assert machine.pixels() == machine.repaint()


@pytest.mark.unit
def test_no_merging_without_a_refresh(driver):
    machine = Console(driver)
    machine.write('K_INT8', b'\xeb')
    burst(machine, 4)
    assert machine.pending() == 0


@pytest.mark.unit
def test_mode_set_forgets_pending_scrolls(driver):
    machine = Console(driver)
    burst(machine)
    assert machine.pending()
    assert machine.cost(lambda: near(machine, 'S_SCSYNC', AX=3))['pixel_read'] == 0
    assert machine.pending() == 0


@pytest.mark.unit
@pytest.mark.parametrize('scrolled', [False, True])
def test_split_hanzi_survives_a_refresh_between_its_bytes(driver, scrolled):
    machine = Console(driver)
    if scrolled:
        burst(machine)
    machine.put_text(3, 0, b'x')            # gives the refresh something to paint
    machine.type(b'\xd6')
    assert machine.read('D_0050') == b'\xd6'
    machine.refresh()
    assert machine.read('D_0050') == b'\xd6'
    machine.type(b'\xd0\xce\xc4')
    assert machine.read('D_0050') == b'\0'
    pixels = machine.pixels()
    assert pixels == machine.repaint()


@pytest.mark.dos
@pytest.mark.parametrize('name,machine,size', [
    ('VGA', None, 18), ('EGA', 'ega', 14), ('HGA', 'hercules', 4)])
def test_dos_listing_matches_a_full_redraw(dosbox_binary, guest_build, assembler, source_dir,
                                           tmp_path, name, machine, size):
    for path in guest_build.glob('*.COM'):
        shutil.copy2(path, tmp_path)
    build_mixed(source_dir/'video'/(name+'.ASM'), tmp_path/(name+'.COM'), source_dir, assembler)
    subprocess.run(['bash', 'tools/build-watcom-com.sh', 'qa/harness/scroll.c',
                    str(tmp_path/'SCROLL.COM')], cwd=ROOT, check=True, capture_output=True)
    shutil.copy2(ROOT/'fonts/HZK16', tmp_path)
    keyboard_config(tmp_path)
    files = run_dos(dosbox_binary, tmp_path, ['READ5', 'CKBD', name, 'SCROLL'], timeout=40,
                    **({'settings': f'\n[dosbox]\nmachine={machine}\n'} if machine else {}))
    merged = files['MERGED.BIN'].read_bytes()
    assert len(merged) == 4*25*size*80 and any(merged)
    assert merged == files['REDRAWN.BIN'].read_bytes()
    # Lines 0 to 199 and the cursor's empty row; 183 and 199 wrap once.
    text = files['TEXT.BIN'].read_bytes()[::2]
    assert text[:15] == b'178 plain text ' and text[80:84] == b'179 '
