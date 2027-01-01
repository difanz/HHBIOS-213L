"""Color setup is shared by a run of cells, and never leaks into the next one."""
import itertools

import pytest

from qa.spec.legacy_screen import Screen, ascii_glyph, build_driver, hanzi_glyph

pytestmark = pytest.mark.unit
WORDS = '中文汉字'.encode('gb2312')
COLORS = [0x07, 0x1f, 0x70, 0x3e, 0x55, 0x00]


@pytest.fixture(scope='module', params=['VGA', 'EGA'])
def planar(request, assembler, source_dir, tmp_path_factory):
    return build_driver(request.param, tmp_path_factory.mktemp('runs-'+request.param),
                        source_dir, assembler)


def fold(height, rows):
    if height == 14:
        return [rows[0] | rows[1], *rows[2:14], rows[14] | rows[15]]
    return [*rows, 0, 0]


def cell(height, rows, color):
    """Four planes of one cell, from the glyph and the attribute alone."""
    return [[(row if color >> plane & 1 else 0) | (~row & 255 if color >> plane+4 & 1 else 0)
             for row in fold(height, rows)] for plane in range(4)]


def shown(screen, row, column):
    top = row*screen.height*80+column
    return [[plane[top+line*80] for line in range(screen.height)] for plane in screen.pixels()]


def hanzi_sides(lead, trail):
    glyph = hanzi_glyph(lead*256+trail)
    return glyph[::2], glyph[1::2]


@pytest.mark.parametrize('left,right', itertools.product(COLORS, repeat=2))
def test_refresh_draws_each_color_from_its_attribute(planar, left, right):
    screen = Screen(planar)
    # The same color, a change inside a word, and blanks in between.
    line = [(WORDS[0], left), (WORDS[1], left), (WORDS[2], left), (WORDS[3], right),
            (32, right), (32, left), (65, left), (66, right), (WORDS[4], right), (WORDS[5], right)]
    for column, (code, color) in enumerate(line):
        screen.put_text(6, 10+column, bytes([code]), color)
    screen.refresh()
    glyphs = [*hanzi_sides(*WORDS[:2]), *hanzi_sides(*WORDS[2:4]), ascii_glyph(32),
              ascii_glyph(32), ascii_glyph(65), ascii_glyph(66), *hanzi_sides(*WORDS[4:6])]
    for column, ((_, color), glyph) in enumerate(zip(line, glyphs)):
        rows = glyph
        if screen.height == 14 and line[column][0] < 128:
            rows = bytes([0, *glyph[:14], 0])  # The EGA BIOS font has 14 rows.
        assert shown(screen, 6, 10+column) == cell(screen.height, rows, color), column
    assert screen.memory.gc[1] == 0, 'set/reset is off for other programs'


@pytest.mark.parametrize('color', [0x07, 0x3e, 0x87])
@pytest.mark.parametrize('code', [32, 65])
@pytest.mark.parametrize('column,count', [(0, 80), (70, 25), (79, 2), (5, 1)])
def test_repeated_character_equals_single_ones(planar, color, code, column, count):
    run, single = Screen(planar), Screen(planar)
    run.call(AX=0x0200, BX=0, DX=0x500+column)
    run.call(AX=0x0900+code, BX=color, CX=count)
    for i in range(count):
        row, at = divmod(column+i, 80)
        single.call(AX=0x0200, BX=0, DX=(5+row)*256+at)
        single.call(AX=0x0900+code, BX=color, CX=1)
    assert run.pixels() == single.pixels()
    assert run.memory.gc[1] == 0


def test_a_page_of_one_color_sets_it_up_once(planar):
    screen = Screen(planar)
    for row in range(25):
        screen.put_text(row, 0, WORDS*10)
    assert screen.cost(screen.refresh)['out'] < 64
    screen.put_text(0, 0, b' '*2000)
    screen.refresh()
    assert screen.cost(lambda: screen.call(AX=0x0920, BX=7, CX=80))['out'] < 64
