"""The disk, vector and 16-dot printer font readers, run on small fonts."""
import re
import struct
import subprocess

import pytest
from unicorn import UC_ARCH_X86, UC_HOOK_INTR, UC_MODE_16, Uc
from unicorn import x86_const as reg

from qa.spec.build import asm_includes, source_file

pytestmark = pytest.mark.unit
CODE, STACK = 0x10000, 0x80000


class Reader:
    """A reader assembled with a table of its symbols, entered as an interrupt."""

    def __init__(self, name, symbols, assembler, source_dir, directory):
        source = source_file(source_dir, name).read_bytes()
        table = b'DB "HHREADER"\r\n'+b''.join(b'DW OFFSET '+s.encode()+b'\r\n' for s in symbols)
        source, count = re.subn(rb'(?m)^(?=\w+\s+ENDS)', lambda _: table, source)
        assert count == 1
        path, output = directory/name, directory/(name+'.COM')
        path.write_bytes(source)
        result = subprocess.run([assembler, '-q', '-Zm', '-bin', *asm_includes(source_dir),
                                 '-Fo'+str(output), str(path)], capture_output=True)
        assert result.returncode == 0, result.stdout+result.stderr
        binary = output.read_bytes()
        at = binary.rindex(b'HHREADER')+8
        self.symbols = dict(zip(symbols, struct.unpack_from(f'<{len(symbols)}H', binary, at)))
        self.uc = Uc(UC_ARCH_X86, UC_MODE_16)
        self.uc.mem_map(0, 0x110000)
        self.uc.mem_write(CODE+0x100, binary)
        self.uc.hook_add(UC_HOOK_INTR, lambda uc, number, _: self.interrupt(number))

    def get(self, name):
        return self.uc.reg_read(getattr(reg, 'UC_X86_REG_'+name))

    def put(self, **values):
        for name, value in values.items():
            self.uc.reg_write(getattr(reg, 'UC_X86_REG_'+name), value)

    def word(self, name, *values):
        self.uc.mem_write(CODE+self.symbols[name], struct.pack(f'<{len(values)}H', *values))

    def call(self, entry, **registers):
        self.uc.mem_write(STACK+0xf000, struct.pack('<3H', 0xff00, CODE//16, 0x202))
        self.put(**dict(dict(CS=CODE//16, DS=0x2000, ES=0x3000, SS=STACK//16, SP=0xf000,
                             BP=0, SI=0, DI=0, EFLAGS=0x202), **registers))
        self.uc.emu_start(CODE+self.symbols[entry], CODE+0xff00, count=5000000)
        assert (self.get('IP'), self.get('SP')) == (0xff00, 0xf006)


def disk_glyph(index):
    return struct.pack('<16H', *(index*17+word*0x0911 & 0xffff for word in range(16)))


class DiskReader(Reader):
    """HZK16 lies in two runs of sectors on a disk of 17 sectors and 4 heads."""
    RUNS = ((100, 30), (900, 0xffff))

    def __init__(self, name, *args):
        super().__init__(name, ('INT_7F', 'D_JT', 'D_FT', 'D_020C', 'D_020E', 'D_0226',
                                'D_0228', 'D_BUF'), *args)
        self.reads, self.fail = [], False
        for pointer, at in (('D_JT', 0), ('D_FT', 12)):
            self.word(pointer, self.symbols['D_BUF']+at)
        runs = [value for start, count in self.RUNS for value in (start, 0, count)]
        self.word('D_BUF', *runs, *(runs[0]+4000, *runs[1:3], runs[3]+4000, *runs[4:]))
        self.word('D_020C', 17)
        self.word('D_020E', 4)
        self.word('D_0226', 1)
        self.word('D_0228', 0)

    def interrupt(self, number):
        assert number == 0x13 and self.get('AX') == 0x201
        cx, dx = self.get('CX'), self.get('DX')
        sector = (((cx >> 8) | (cx & 0xc0) << 2)*4+(dx >> 8))*17+(cx & 63)-1
        self.reads.append(sector)
        self.put(EFLAGS=self.get('EFLAGS') & ~1 | self.fail)
        if self.fail:
            return
        traditional, sector = divmod(sector, 4000)
        start, skipped = (100, 0) if sector < 900 else (900, 30)
        first = (sector-start+skipped)*16+traditional*9000
        self.uc.mem_write(self.get('ES')*16+self.get('BX'),
                          b''.join(disk_glyph(first+i) for i in range(16)))

    def glyph(self, index, traditional=False):
        row, column = divmod(index, 94)
        self.call('INT_7F', AX=0 if traditional else 0x100,
                  DX=(row+0xa1)*256+column+0xa1)
        return bytes(self.uc.mem_read(self.get('DX')*16, 32))


@pytest.fixture(params=['READ0.ASM', 'READ1.ASM'])
def disk(request, assembler, source_dir, tmp_path):
    return DiskReader(request.param, assembler, source_dir, tmp_path)


def test_disk_reader_reads_a_sector_once(disk):
    first = 9*94//16*16+32  # Rows 10 to 15 are on disk for both readers.
    for index in (first+1, first+2, first+15, first+2):
        assert disk.glyph(index) == disk_glyph(index)
    assert len(disk.reads) == 1
    for index in (first, first+3, first, first+16, first+1):
        assert disk.glyph(index) == disk_glyph(index)


def test_disk_reader_keeps_the_fonts_apart(disk):
    for index in (901, 902):
        for traditional in (False, True, True):
            assert disk.glyph(index, traditional) == disk_glyph(index+9000*traditional)


def test_disk_reader_retries_a_failed_sector(disk):
    assert disk.glyph(901) == disk_glyph(901)
    disk.fail = True
    disk.glyph(950)
    disk.fail = False
    assert disk.glyph(950) == disk_glyph(950)
    assert disk.glyph(902) == disk_glyph(902)
    assert len(disk.reads) == 4


class VectorReader(Reader):
    """READSL reading outlines through DOS. Every character has one glyph."""

    def __init__(self, *args):
        super().__init__('READSL.ASM', ('INT_7E', 'K_W', 'SET_NAME', 'SET_PATH',
                                         'CHANGE_TO_DOT'), *args)
        self.word('SET_NAME', self.symbols['SET_PATH']+4)
        self.uc.mem_write(CODE+self.symbols['K_W'], b'W')
        self.outline, self.position = b'', 0

    def draw(self, *polygons):
        self.outline = b''
        for polygon in polygons:
            (x, y), *rest = polygon
            self.outline += struct.pack('>H', 0xc000 | x << 7 | y)
            for to_x, to_y in rest:
                self.outline += bytes([0xb0, *(abs(d) | (d < 0) << 7
                                               for d in (to_x-x, to_y-y))])
                x, y = to_x, to_y

    def interrupt(self, number):
        assert number == 0x21
        function = self.get('AX') >> 8
        self.put(EFLAGS=self.get('EFLAGS') & ~1)
        if function == 0x3d:
            self.put(AX=5)
        elif function == 0x42:
            self.position = self.get('CX')*65536+self.get('DX')
        elif function == 0x3f:
            index = self.position < 48006
            data = struct.pack('<IH', 50000, len(self.outline)) if index else self.outline
            data = data[:self.get('CX')]
            self.uc.mem_write(self.get('DS')*16+self.get('DX'), data)
            self.put(AX=len(data))
        else:
            assert function in (0x3e, 0x51, 0x62)

    def dots(self, width, height, first, last, vertical=False, style=0,
             code=0xb0a1):
        """The rows from first to last as strings of 0 and 1."""
        self.call('INT_7E', AX=width, BX=0, CX=height, DX=code, SI=first, DI=last,
                  BP=style | vertical)
        at, lines = self.get('DX')*16+self.get('BX'), last-first
        if not vertical:
            step = (width+7)//8
            data = bytes(self.uc.mem_read(at, step*lines))
            return [''.join(f'{b:08b}' for b in data[i*step:(i+1)*step])[:width]
                    for i in range(lines)]
        step = (lines+7)//8
        data = bytes(self.uc.mem_read(at, step*width))
        columns = [''.join(f'{b:08b}' for b in data[i*step:(i+1)*step]) for i in range(width)]
        return [''.join(column[i] for column in columns) for i in range(lines)]


@pytest.fixture
def vector(assembler, source_dir, tmp_path):
    return VectorReader(assembler, source_dir, tmp_path)


def box(left, top, right, bottom):
    return [(left, top), (left, bottom), (right, bottom), (right, top)]


STAR = [(48, 4), (60, 40), (92, 44), (64, 60), (80, 92), (48, 70), (12, 90), (30, 58), (4, 30)]


def test_vector_outline_is_filled(vector):
    vector.draw(box(5, 3, 70, 9), box(20, 30, 24, 47), box(8, 20, 90, 26))
    rows = vector.dots(96, 96, 0, 48)
    boxes = ((5, 3, 70, 9), (20, 30, 24, 47), (8, 20, 90, 26))
    assert rows == [''.join('1' if any(l <= x <= r and t <= y <= b for l, t, r, b in boxes)
                            else '0' for x in range(96)) for y in range(48)]


@pytest.mark.parametrize('width,height', [(24, 24), (48, 48), (36, 48), (96, 96), (192, 72)])
def test_vector_columns_match_the_rows(vector, width, height):
    vector.draw(STAR, box(2, 80, 93, 84))
    rows = [row for first in range(0, height, 24)
            for row in vector.dots(width, height, first, first+24)]
    assert sum(row.count('1') for row in rows) > width*height//10
    assert rows == [row for first in range(0, height, 24)
                    for row in vector.dots(width, height, first, first+24, True)]


@pytest.mark.parametrize('lines', [1, 7, 16, 33, 48])
def test_vector_columns_of_a_part_block(vector, lines):
    vector.draw(STAR, box(2, 2, 93, 6))
    assert vector.dots(48, 48, 0, lines, True) == vector.dots(48, 48, 0, lines)


def test_vector_stroke_on_the_left_edge(vector):
    """A turned superscript marks the dot before the buffer, which was code."""
    vector.outline = bytes.fromhex(
        'e031b08302b09301b09581b09000b08582b00682b01081b01501b01201d539b0878ab0878fb08892'
        'b0828eb00400b00707b00816b00513d0a5b00e00b00002b08e00')
    code = bytes(vector.uc.mem_read(CODE+vector.symbols['CHANGE_TO_DOT'], 64))
    first = vector.dots(20, 72, 48, 72, True, 0x9000, 0xa1a1)
    assert vector.dots(20, 72, 48, 72, True, 0x9000, 0xa1a1) == first
    assert bytes(vector.uc.mem_read(CODE+vector.symbols['CHANGE_TO_DOT'], 64)) == code


class PrinterReader(Reader):
    def __init__(self, glyph, *args):
        super().__init__('READ16.ASM', ('INT_7A',), *args)
        self.glyph = glyph

    def interrupt(self, number):
        assert number == 0x10 and self.get('AX') >> 8 == 0x16
        self.uc.mem_write(self.get('BP')*16+self.get('BX'), self.glyph)


@pytest.mark.parametrize('code,halves', [(0x41, 1), (0xb0a1, 2)])
def test_printer_columns_of_a_screen_glyph(assembler, source_dir, tmp_path, code, halves):
    glyph = bytes((i*73+i*i*5+9) & 255 for i in range(32))
    reader = PrinterReader(glyph, assembler, source_dir, tmp_path)
    reader.call('INT_7A', AX=0, BX=0, DX=code)
    assert reader.get('CX') == 8*halves
    at = reader.get('DS')*16+reader.get('SI')
    columns = bytes(reader.uc.mem_read(at, 24*halves))
    rows = [int.from_bytes(glyph[i:i+1]+glyph[i+16:i+17]*(halves-1), 'big') for i in range(16)]
    expected = b''
    for column in range(8*halves):
        bits = sum((row >> (8*halves-1-column) & 1) << (15-y) for y, row in enumerate(rows))
        expected += b'\0'+bits.to_bytes(2, 'big')
    assert columns == expected
