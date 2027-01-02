"""The CGA drivers draw the glyph they were given, and scroll whole rows."""
import random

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


class Console:
    """What the 25 recorded rows and the window on them should be."""

    def __init__(self, screen):
        self.screen, self.last, self.top = screen, LAST[screen.name], 0
        self.cells = [[None]*80 for _ in range(25)]

    def move(self, row, column):
        self.screen.call(AX=0x200, BX=0, DX=row*256+column)
        self.top = max(min(self.top, row), row-self.last)

    def write(self, row, column, text, attribute):
        at, size = row*80+column, 0
        while size < len(text) and at < 2000:
            size = 2 if text[0] > 0xa0 else 1
            if at+size > 2000:
                break
            for i in range(size):
                # Overwriting half a Hanzi leaves the other half without a meaning.
                for beside in (-1, 1):
                    if 0 <= at+i+beside < 2000 and not 0 <= i+beside < size:
                        other = self.cells[(at+i+beside)//80][(at+i+beside) % 80]
                        mine = self.cells[(at+i)//80][(at+i) % 80]
                        if mine and mine[2] == -beside and other and other[2] == beside:
                            self.cells[(at+i+beside)//80][(at+i+beside) % 80] = 'half'
                self.move((at+i)//80, (at+i) % 80)
                self.screen.call(AX=0x900+text[i], BX=attribute, CX=1)
            for i in range(size):
                side = 0 if size == 1 else 1 if i else -1
                self.cells[(at+i)//80][(at+i) % 80] = (text[:size], attribute, -side)
            at, text, size = at+size, text[size:], 0

    def scroll(self, down, lines, top, left, bottom, right):
        self.screen.call(AX=0x700+lines if down else 0x600+lines, BX=0x700,
                         CX=top*256+left, DX=bottom*256+right)
        old = [row[:] for row in self.cells]
        for row in range(top, bottom+1):
            source = row-lines if down else row+lines
            for column in range(left, right+1):
                self.cells[row][column] = (old[source][column] if lines and
                                           top <= source <= bottom else (b' ', 7, 0))
            for a, b in ((left-1, left), (right, right+1)):
                if a >= 0 and b < 80:
                    pair = self.cells[row][a], self.cells[row][b]
                    if old[row][a] and old[row][a] != 'half' and old[row][a][2] == 1 or \
                            pair[0] and pair[0] != 'half' and pair[0][2] == 1 or \
                            pair[1] and pair[1] != 'half' and pair[1][2] == -1:
                        self.cells[row][a] = self.cells[row][b] = 'half'

    def glyph(self, cell):
        text, attribute, side = cell
        name = self.screen.name
        flip = 255 if attribute & 0x70 else 0
        if len(text) == 2:
            dots = hanzi_glyph(text[0]*256+text[1])
            rows = [dots[i*2+(side == -1)] for i in range(16)]
        else:
            rom = ascii_glyph(text[0])[:8]
            rows = [0]*4+[rom[i] for i in (0, 1, 1, 2, 3, 3, 4, 5, 5, 6, 7, 7)]
            if name == 'CGA16':
                return bytes(byte ^ flip for byte in [0]*4+list(rom))
        rows = fold(name, rows)
        tail = 2 if name == 'CGA11' else 0
        return bytes(byte ^ (flip if i < len(rows)-tail else 0) for i, byte in enumerate(rows))

    def check(self):
        compared = 0
        for line in range(self.last+1):
            shown = self.screen.row(line)
            for column, cell in enumerate(self.cells[self.top+line]):
                if cell == 'half':
                    continue
                wanted = self.glyph(cell) if cell else bytes(len(shown))
                assert bytes(row[column] for row in shown) == wanted, (
                    self.top, line, column, cell)
                compared += 1
        return compared


@pytest.mark.parametrize('seed', range(4))
def test_random_console_work_matches_the_record(cga, seed):
    """Writes, scrolls and window moves in any order, all through INT 10h."""
    screen, choose = text_drivers(cga), random.Random(seed)
    console, compared = Console(screen), 0
    for _ in range(45):
        kind = choose.random()
        if kind < .5:
            text = b''.join(choose.choice((WORD*choose.randrange(1, 5), b'a', b'  ', b'Quick'))
                            for _ in range(choose.randrange(1, 9)))
            console.write(choose.randrange(25), choose.randrange(80), text,
                          choose.choice((7, 7, 0x70)))
        elif kind < .7:
            console.move(choose.randrange(25), choose.randrange(80))
        else:
            top, bottom = sorted(choose.randrange(25) for _ in range(2))
            left, right = (0, 79) if choose.random() < .6 else sorted(
                choose.randrange(80) for _ in range(2))
            console.scroll(choose.random() < .5, choose.choice((0, 1, 1, 2, 7, 30)),
                           top, left, bottom, right)
        compared += console.check()
    assert compared > 20000


def test_hanzi_across_two_rows(cga):
    screen = text_drivers(cga)
    screen.type(3, 79, WORD[:1])
    screen.type(4, 0, WORD[1:])
    for _ in range(2):
        for row, column, side in ((3, 79, 0), (4, 0, 1)):
            assert [line[column] for line in screen.row(row)] == expected_hanzi(cga[0], side, 0)
        screen.call(AX=0x200, BX=0, DX=24*256)
        screen.call(AX=0x200, BX=0, DX=0)


def test_terminal_output_wraps_to_the_next_row(cga):
    """A full row moves the cursor down. It scrolls only from the last row."""
    screen = text_drivers(cga)
    screen.type(0, 0, b'top')
    top = screen.row(0)
    screen.call(AX=0x200, BX=0, DX=2*256)
    for byte in b'x'*81:
        screen.call(AX=0xe00+byte, BX=7)
    screen.call(AX=0x300, BX=0)
    assert screen.get('DX') == 3*256+1
    assert screen.row(0) == top


def test_string_output_keeps_positions_in_a_moved_window(cga):
    screen = text_drivers(cga)
    screen.call(AX=0x200, BX=0, DX=24*256+5)
    text = b'ab\r\ncd'
    screen.uc.mem_write(0x60000, text)
    for mode, cursor in ((0, 24*256+5), (1, 21*256+2)):
        screen.call(AX=0x1300+mode, BX=7, CX=len(text), DX=20*256, ES=0x6000, BP=0)
        screen.call(AX=0x300, BX=0)
        assert screen.get('DX') == cursor
    for row, expected in ((20, b'ab'), (21, b'cd')):
        for column, byte in enumerate(expected):
            screen.call(AX=0x200, BX=0, DX=row*256+column)
            screen.call(AX=0x800, BX=0)
            assert screen.get('AX') == 0x700+byte


def test_marked_cell_follows_the_window(cga):
    """AX=1408h inverts the dots of one recorded position, and back."""
    screen, last = text_drivers(cga), LAST[cga[0]]
    screen.call(AX=0x200, BX=0, DX=24*256)
    before = screen.pixels()
    screen.call(AX=0x1408, DX=23*256+9)
    for row in range(last+1):
        changed = [any(line) for line in screen.row(row)]
        assert sum(changed) == ({'CGA11': 16, 'CGA16': 12}[cga[0]] if row == last-1 else 0)
    screen.call(AX=0x1408, DX=23*256+9)
    assert screen.pixels() == before
    screen.call(AX=0x1408, DX=3*256)  # above the window
    assert screen.pixels() == before


def test_cursor_size_option_returns_to_its_caller(cga):
    screen = text_drivers(cga)
    screen.call(AX=0x100, CX=0x607)
    screen.call(AX=0x180d, BX=4)
    screen.call(AX=0x100, CX=0x607)  # ignored now
    screen.call(AX=0x200, BX=0, DX=0)
    assert sum(any(line) for line in screen.row(0)) == 4
    screen.call(AX=0x180d, BX=0x100)
    screen.call(AX=0x100, CX=0x607)
    assert sum(any(line) for line in screen.row(0)) == 2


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


def test_hint_line_repeats_a_character(cga):
    """The keyboard module clears the rest of the line with AX=1401h."""
    screen = text_drivers(cga)
    for byte in b'hint text':
        screen.call(AX=0x1403, BX=7, DX=byte)
    assert any(screen.pixels())
    screen.call(AX=0x1402, BX=7, DX=0)
    screen.call(AX=0x1401, BX=7, CX=76, DX=32)
    assert not any(screen.pixels())
