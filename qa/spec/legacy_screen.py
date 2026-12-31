"""Run the EGA, VGA and HGA drivers against their memory, and count their work.

Bus accesses dominate the cost of these drivers on real adapters, and an
emulator's clock does not show that. Counts do.
"""
import re
import struct
from collections import Counter

from unicorn import (UC_HOOK_CODE, UC_HOOK_INSN, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE,
                     UC_MEM_WRITE)
from unicorn import x86_const as reg

from qa.spec.build import build_mixed
from qa.spec.planar_memory import PlanarMemory
from qa.spec.test_legacy_video_irq import LegacyVideo

SYMBOLS = ['INT_10', 'D_INT10', 'D_INT16', 'IN_INT10', 'INT_8', 'D_INT8', 'D_8', 'K_INT8',
           'D_B800', 'D_XPQ', 'D_A000', 'D_005A', 'D_ZBFS', 'S_XS', 'S_SETB8']
HEIGHT = {'EGA': 14, 'VGA': 18, 'HGA': 16}


def build_driver(name, directory, source_dir, assembler, extra=()):
    source = (source_dir/'video'/(name+'.ASM')).read_bytes()
    symbols = [*SYMBOLS, *extra]
    marker = b'LEGACY-SCREEN-SYMBOLS'
    table = b'DB "'+marker+b'"\r\n'+b''.join(b'DW OFFSET '+s.encode()+b'\r\n' for s in symbols)
    source, found = re.subn(rb'(?m)^(?=SEG_A\s+ENDS)', lambda match: table, source)
    assert found == 1
    path = directory/(name+'.ASM')
    path.write_bytes(source)
    binary = build_mixed(path, directory/(name+'.COM'), source_dir, assembler)
    at = binary.index(marker)+len(marker)
    return name, binary, dict(zip(symbols, struct.unpack_from(f'<{len(symbols)}H', binary, at)))


def ascii_glyph(code):
    """Sixteen distinct rows, so a wrong or repeated row is visible."""
    return bytes(0 if code == 32 else (code*37+row*29+1) & 255 for row in range(16))


def hanzi_glyph(code):
    return bytes((code*11+(code >> 8)*7+i*23+3) & 255 for i in range(32))


class Screen(LegacyVideo):
    """A direct-text Chinese console with a hidden caret."""

    def __init__(self, fixture):
        super().__init__(fixture)
        self.count = Counter()
        self.height = HEIGHT[self.name]
        self.hercules = self.name == 'HGA'
        self.text_base = 0xb0000 if self.hercules else 0xb8000
        if not self.hercules:
            self.memory = PlanarMemory(self, [bytes(65536)]*4)
            self.memory.gc[1] = 0
        self.write('D_INT8', struct.pack('<HH', 0xf000, 0x1000))
        self.uc.mem_write(0x100f4, bytes(3))
        self.uc.mem_write(0x10100, b'\1\0')
        for name, value in (('D_A000', b'\0\xb8' if self.hercules else b'\0\xa0'),
                            ('D_B800', struct.pack('<H', self.text_base >> 4)), ('D_005A', b'\1'),
                            ('D_8', b'\2'), ('K_INT8', b'\x75'), ('S_SETB8', b'\xc3')):
            self.write(name, value)
        self.uc.mem_write(0x10c, struct.pack('<HH', 0, 0xc000))
        rom = 14 if self.name == 'EGA' else 16
        self.uc.mem_write(0xc0000, b''.join(ascii_glyph(code)[:rom] for code in range(256)))
        # HGA.COM doubles the rows of the 8x8 font in the BIOS ROM.
        self.uc.mem_write(0xffa6e, b''.join(ascii_glyph(code)[:8] for code in range(128)))
        self.uc.mem_write(self.text_base, b' \7'*2000)
        self.write('D_XPQ', b' \7'*2000)
        self.uc.hook_add(UC_HOOK_CODE, lambda *a: self.count.update(['instructions']))
        self.uc.hook_add(UC_HOOK_INSN, self.port, None, 1, 0, reg.UC_X86_INS_OUT)
        self.uc.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, self.access,
                         begin=0xa0000, end=0xbffff)
        self.refresh()
        self.count.clear()

    def port(self, uc, port, size, value, user):
        self.count['out'] += size

    def access(self, uc, access, address, size, value, user):
        kind = 'text' if self.text_base <= address < self.text_base+0x8000 else 'pixel'
        self.count[kind+('_write' if access == UC_MEM_WRITE else '_read')] += size

    def interrupt(self, uc, number, user):
        if number == 0x7f:
            self.count['font'] += 1
            uc.mem_write(0x70000, hanzi_glyph(self.get('DX')))
            self.put('DX', 0x7000)
            return
        if number == 0x10:
            # Teletype output is built from nested calls to the same driver.
            stack = (self.get('SP')-6) & 0xffff
            uc.mem_write(self.get('SS')*16+stack, struct.pack(
                '<3H', self.get('IP'), self.get('CS'), self.get('EFLAGS') & 0xffff))
            for name, value in dict(SP=stack, EFLAGS=self.get('EFLAGS') & ~0x300,
                                    CS=0x1000, IP=self.symbols['INT_10']).items():
                self.put(name, value)
            return
        super().interrupt(uc, number, user)

    def call(self, **registers):
        self.enter(limit=20000000, **registers)

    def put_text(self, row, column, text, attribute=7):
        for i, byte in enumerate(text):
            self.uc.mem_write(self.text_base+(row*80+column+i)*2, bytes((byte, attribute)))

    def refresh(self):
        """One timer interrupt that scans the text page."""
        self.write('D_8', b'\1')
        self.enter('INT_8', limit=20000000)

    def cost(self, action):
        self.count.clear()
        action()
        return Counter(self.count)

    def pixels(self):
        if self.hercules:
            return [bytes(self.uc.mem_read(0xb8000+bank*0x2000, 25*4*80)) for bank in range(4)]
        return [bytes(plane[:25*self.height*80]) for plane in self.memory.planes]
