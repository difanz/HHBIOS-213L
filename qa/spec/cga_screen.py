"""Run the CGA drivers against plain CGA memory, and count their work."""
import re
import struct
import subprocess
from collections import Counter

from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_WRITE

from qa.spec.build import asm_includes, build_mixed
from qa.spec.legacy_screen import ascii_glyph, hanzi_glyph
from qa.spec.test_legacy_video_irq import LegacyVideo

LINES = {'CGA': 8, 'CGA11': 18, 'CGA16': 12}
TEXT = 0xb8000


def build_cga(name, directory, source_dir, assembler, extra=()):
    source = (source_dir/'video'/(name+'.ASM')).read_bytes()
    if name != 'CGA':
        source = source.replace(b'INCLUDE CGATEXT.INC',
                                (source_dir/'video/CGATEXT.INC').read_bytes())
    symbols = ['INT_10', 'D_INT10', 'D_INT16', 'IN_INT10', *extra]
    marker = b'CGA-SCREEN-SYMBOLS'
    table = b'DB "'+marker+b'"\r\n'+b''.join(b'DW OFFSET '+s.encode()+b'\r\n' for s in symbols)
    # Data of the C part is named with a leading underscore.
    table = b''.join(b'EXTRN SYSCALL '+s.encode()+b':BYTE\r\n' for s in symbols
                     if s[0] == '_' and s.encode() not in source)+table
    source, found = re.subn(rb'(?m)^(?=SEG_A\s+ENDS)', lambda match: table, source)
    assert found == 1
    path, output = directory/(name+'.ASM'), directory/(name+'.COM')
    path.write_bytes(source)
    if name != 'CGA':
        binary = build_mixed(path, output, source_dir, assembler)
        at = binary.index(marker)+len(marker)
        return name, binary, dict(zip(symbols, struct.unpack_from(f'<{len(symbols)}H', binary, at)))
    result = subprocess.run([assembler, '-q', '-0', '-Zm', '-bin', *asm_includes(source_dir),
                             '-Fo'+str(output), str(path)], capture_output=True)
    assert result.returncode == 0, result.stdout+result.stderr
    binary = output.read_bytes()
    at = binary.index(marker)+len(marker)
    return name, binary, dict(zip(symbols, struct.unpack_from(f'<{len(symbols)}H', binary, at)))


class CgaScreen(LegacyVideo):
    """A mode 6 Chinese console with a hidden caret."""

    def __init__(self, fixture):
        super().__init__(fixture)
        self.count = Counter()
        self.bios = self.bios_video
        self.uc.mem_write(0xffa6e, bytes(8)+b''.join(ascii_glyph(code)[:8] for code in range(1, 128)))  # 0 is blank
        self.uc.hook_add(UC_HOOK_CODE, lambda *a: self.count.update(['instructions']))
        self.uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, self.access,
                         begin=TEXT, end=TEXT+0x3fff)
        self.call(AX=6)
        self.call(AX=0x0100, CX=0x2000)
        self.count.clear()

    def access(self, uc, access, address, size, value, user):
        self.count['write' if access == UC_MEM_WRITE else 'read'] += size

    def bios_video(self):
        """The graphics scroll of a CGA BIOS, which CGA.COM relies on."""
        function, lines = self.get('AX') >> 8, self.get('AX') & 255
        if function not in (6, 7):
            return
        top, left = divmod(self.get('CX'), 256)
        bottom, right = divmod(self.get('DX'), 256)
        rows = bottom-top+1
        lines = lines if 0 < lines < rows else rows
        order = range(top, bottom+1) if function == 6 else range(bottom, top-1, -1)
        step = lines if function == 6 else -lines
        for row in order:
            for line in range(8):
                at = self.scan(row*8+line)+left
                data = bytes([self.get('BX') >> 8])*(right-left+1)
                if top <= row+step <= bottom:
                    data = bytes(self.uc.mem_read(self.scan((row+step)*8+line)+left, len(data)))
                self.uc.mem_write(at, data)

    @staticmethod
    def scan(line):
        return TEXT+(line >> 1)*80+(line & 1)*0x2000

    def interrupt(self, uc, number, user):
        if number == 0x7f:
            self.count['font'] += 1
            uc.mem_write(0x70000, hanzi_glyph(self.get('DX')))
            self.put('DX', 0x7000)
        elif number == 0x10:
            stack = (self.get('SP')-6) & 0xffff
            uc.mem_write(self.get('SS')*16+stack, struct.pack(
                '<3H', self.get('IP'), self.get('CS'), self.get('EFLAGS') & 0xffff))
            for name, value in dict(SP=stack, EFLAGS=self.get('EFLAGS') & ~0x300,
                                    CS=0x1000, IP=self.symbols['INT_10']).items():
                self.put(name, value)
        else:
            super().interrupt(uc, number, user)

    def call(self, **registers):
        self.enter(limit=20000000, **registers)

    def type(self, row, column, text, attribute=7, count=1):
        for i, byte in enumerate(text):
            self.call(AX=0x0200, BX=0, DX=row*256+column+i)
            self.call(AX=0x0900+byte, BX=attribute, CX=count)

    def row(self, row):
        """The pixels of one text row, top to bottom."""
        lines = LINES[self.name]
        return [bytes(self.uc.mem_read(self.scan(row*lines+i), 80)) for i in range(lines)]

    def pixels(self):
        return bytes(self.uc.mem_read(TEXT, 0x4000))

    def cost(self, action):
        self.count.clear()
        action()
        return Counter(self.count)
