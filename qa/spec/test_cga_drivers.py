"""The CGA drivers draw the glyph they were given, and scroll whole rows."""
import pytest

from qa.spec.cga_screen import LINES, CgaScreen, build_cga
from qa.spec.legacy_screen import ascii_glyph, hanzi_glyph

pytestmark = pytest.mark.unit
LAST = {'CGA': 24, 'CGA11': 9, 'CGA16': 14}
WORD = '汉'.encode('gb2312')


@pytest.fixture(scope='module', params=list(LINES))
def cga(request, assembler, source_dir, tmp_path_factory):
    name = request.param
    return build_cga(name, tmp_path_factory.mktemp('cga-'+name), source_dir, assembler)


def fold(name, rows):
    """Sixteen glyph rows as the driver shows them."""
    if name == 'CGA':
        return [rows[i] | rows[i+1] for i in range(0, 16, 2)]
    if name == 'CGA16':
        return [row for i in range(0, 16, 4) for row in (rows[i] | rows[i+1], *rows[i+2:i+4])]
    return [*rows, 0, 0]


def expected_hanzi(name, side, inverse):
    glyph = hanzi_glyph(WORD[0]*256+WORD[1])
    rows = fold(name, [glyph[i*2+side] for i in range(16)])
    flip = 255 if inverse else 0
    tail = 2 if name == 'CGA11' else 0
    return [byte ^ (flip if i < len(rows)-tail else 0) for i, byte in enumerate(rows)]


@pytest.mark.parametrize('left,right', [(7, 7), (0x70, 0x70), (7, 0x70), (0x70, 7)])
@pytest.mark.parametrize('column', [0, 31, 78])
def test_hanzi_pixels(cga, left, right, column):
    screen = CgaScreen(cga)
    screen.type(3, column, WORD[:1], left)
    screen.type(3, column+1, WORD[1:], right)
    rows = screen.row(3)
    if cga[0] != 'CGA':
        left = right  # These drivers draw both halves in the second color.
    for side, attribute in enumerate((left, right)):
        assert [row[column+side] for row in rows] == expected_hanzi(
            cga[0], side, attribute & 0x70), (side, attribute)
    assert all(not any(row[:column]+row[column+2:]) for row in rows)


@pytest.mark.parametrize('count', [1, 2, 79, 80, 161])
def test_repeated_character(cga, count):
    if count > 80 and cga[0] != 'CGA':
        pytest.skip('CGA11 and CGA16 repeat a character within one row only.')
    screen = CgaScreen(cga)
    screen.type(2, 0, b'A', 7, count)
    rom = list(ascii_glyph(ord('A'))[:8])
    glyph = {'CGA': rom, 'CGA16': [0]*4+rom,
             'CGA11': [0]*4+[rom[i] for i in (0, 1, 1, 2, 3, 3, 4, 5, 5, 6, 7, 7)]+[0]*2}[cga[0]]
    shown = b''.join(bytes((row[column] for row in screen.row(line)))
                     for line in range(2, 5) for column in range(80))
    assert shown == bytes(glyph)*count+bytes(len(glyph)*(240-count))


def test_xor_twice_restores_the_screen(cga):
    if cga[0] == 'CGA':
        pytest.skip('CGA.COM takes XOR from AX=1803H.')
    screen = CgaScreen(cga)
    screen.type(1, 4, b'Q')
    before = screen.pixels()
    screen.type(1, 4, b'Z', 0x87)
    assert screen.pixels() != before
    screen.type(1, 4, b'Z', 0x87)
    assert screen.pixels() == before


@pytest.mark.parametrize('function', [6, 7])
@pytest.mark.parametrize('window', ['all', 'part', 'row'])
@pytest.mark.parametrize('lines', [0, 1, 2, 'rows-1', 'rows', 'rows+1'])
def test_scroll_moves_whole_rows(cga, function, window, lines):
    screen, last = CgaScreen(cga), LAST[cga[0]]
    for row in range(last+1):
        screen.type(row, 0, bytes([65+row]), 7, 80)
    before = [screen.row(row) for row in range(last+1)]
    top, bottom, left, right = {'all': (0, last, 0, 79), 'part': (2, last-2, 5, 70),
                                'row': (4, 4, 0, 79)}[window]
    rows = bottom-top+1
    amount = {'rows-1': rows-1, 'rows': rows, 'rows+1': rows+1}.get(lines, lines)
    screen.call(AX=function*256+amount, BX=0x700, CX=top*256+left, DX=bottom*256+right)
    if not 0 < amount < rows:
        amount = rows
    for row in range(last+1):
        wanted = before[row]
        if top <= row <= bottom:
            source = row+amount if function == 6 else row-amount
            moved = before[source] if top <= source <= bottom else [bytes(80)]*len(wanted)
            wanted = [old[:left]+new[left:right+1]+old[right+1:]
                      for old, new in zip(before[row], moved)]
        assert screen.row(row) == wanted, row
        screen.call(AX=0x200, BX=0, DX=row*256+left)
        screen.call(AX=0x800, BX=0)
        code = screen.get('AX') & 255
        source = row+amount if function == 6 else row-amount
        if top <= row <= bottom:
            assert code == (65+source if top <= source <= bottom else 32), row
        else:
            assert code == 65+row, row


def text_drivers(cga):
    if cga[0] == 'CGA':
        pytest.skip('CGA.COM shows all 25 rows.')
    return CgaScreen(cga)


def test_moving_the_window_draws_the_recorded_rows(cga):
    """Rows that come into view look as they did when they were written."""
    screen, last = text_drivers(cga), LAST[cga[0]]
    text = [((b'   line %2d ' % row)+WORD*(row+1)+b'  ===').ljust(80) for row in range(25)]
    for row in range(last+1):
        screen.type(row, 0, text[row], 0x70 if row % 3 == 0 else 7)
    screen.type(4, 60, b' ', 0x70, 9)
    first = [screen.row(row) for row in range(last+1)]
    screen.call(AX=0x0200, BX=0, DX=24*256)
    for row in range(25-last-1, 25):
        if row > last:
            screen.type(row, 0, text[row], 0x70 if row % 3 == 0 else 7)
    cost = screen.cost(lambda: screen.call(AX=0x0200, BX=0, DX=0))
    assert [screen.row(row) for row in range(last+1)] == first
    assert cost['instructions'] < 140000


def test_cleared_rows_forget_their_attribute(cga):
    screen, last = text_drivers(cga), LAST[cga[0]]
    for row in range(last+1):
        screen.type(row, 0, b' ', 0x70, 80)
    screen.call(AX=0x0600, BX=0x0700, CX=0, DX=0x184f)
    screen.call(AX=0x0200, BX=0, DX=24*256)
    screen.call(AX=0x0200, BX=0, DX=0)
    assert not any(any(line) for row in range(last+1) for line in screen.row(row))


def test_wide_mode_places_rows_and_colors(cga):
    """320x200: two bytes to a column, the same scan lines to a row."""
    screen = text_drivers(cga)
    screen.call(AX=4)
    screen.call(AX=0x0100, CX=0x2000)
    for row in (2, 6):
        screen.type(row, 4, WORD, 2)
        screen.type(row, 4, WORD, 2)  # Writing again must not combine the dots.
        rows = screen.row(row)
        for side in range(2):
            glyph = expected_hanzi(cga[0], side, 0)
            shown = [int.from_bytes(line[8+2*side:10+2*side], 'big') for line in rows]
            assert shown == [sum((byte >> bit & 1) << 2*bit+1 for bit in range(8))
                             for byte in glyph]
        assert all(not any(line[:8]+line[12:]) for line in rows)


def test_hint_line_gives_back_the_screen(cga):
    if cga[0] != 'CGA':
        pytest.skip('Only CGA.COM covers text with the hint line.')
    screen = CgaScreen(cga)
    for row in range(25):
        screen.type(row, 0, WORD*40)
    screen.call(AX=0x0200, BX=0, DX=0)
    before = screen.pixels()
    screen.call(AX=0x1400)
    assert screen.pixels() != before
    screen.call(AX=0x1404)
    assert screen.pixels() == before
