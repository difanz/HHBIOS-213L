"""Run the actual linked font loader/cache with observable XMS/EMS managers."""
import random
import struct

import pytest
from unicorn import Uc, UC_ARCH_X86, UC_MODE_16, UC_HOOK_INTR, UC_HOOK_CODE
from unicorn import x86_const as reg

from qa.spec.dos import ROOT
from qa.spec.pixels import native_rows
from qa.spec.test_vesa_api import place_text_buffer, vesa_driver

pytestmark=pytest.mark.unit


class FontMachine:
    def __init__(self,image,kind='xms',data=None,failure=None):
        raw,self.symbols=image
        self.uc=Uc(UC_ARCH_X86,UC_MODE_16); self.uc.mem_map(0,0x100000)
        self.uc.mem_write(0x10100,raw)
        # The COM image now ends near the top of the segment. Park the near
        # output buffer and the call stack in the upper half of the 8000-byte
        # text shadow; font tests that snapshot text use only the lower 4000.
        shadow = self.symbols['shadow']
        self.buffer = shadow + 8000 - 528
        self.stack = self.buffer - 64
        assert self.stack >= shadow + 4000, 'font output overlaps the text shadow'
        self.kind,self.failure=kind,failure
        self.data=data if data is not None else (ROOT/'fonts/HH20.FNT').read_bytes()
        self.position=0; self.moves=0; self.closed=0; self.allocated=False
        self.payload=bytearray()
        self.write('resident_segment',struct.pack('<H',0x1000))
        self.write('font_selected', b'\1')
        self.write('banked_text_allowed', b'\1')
        self.write('screen', struct.pack('<HH', 4096, 2160))
        self.uc.mem_write(0xf0000,b'\xcd\xf2\xcb')
        self.uc.mem_write(0xe000a,b'EMMXXXX0' if kind=='ems' else b'NO EMS!!')
        self.uc.hook_add(UC_HOOK_INTR,self.interrupt)

    def get(self,n): return self.uc.reg_read(getattr(reg,'UC_X86_REG_'+n))
    def put(self,n,v): self.uc.reg_write(getattr(reg,'UC_X86_REG_'+n),v)
    def write(self,n,v): self.uc.mem_write(0x10000+self.symbols[n],v)
    def word(self,n): return struct.unpack('<H',self.uc.mem_read(0x10000+self.symbols[n],2))[0]

    def interrupt(self,uc,number,_):
        ax=self.get('AX'); self.put('EFLAGS',self.get('EFLAGS') & ~1)
        if number==0x21:
            if ax==0x3d00:
                assert uc.mem_read(self.get('DS')*16+self.get('DX'),9)==b'HH20.FNT\0'
                self.position=0
                self.put('AX',5)
            elif ax==0x4202:
                assert self.get('BX')==5 and self.get('CX')==self.get('DX')==0
                self.position=len(self.data)
                self.put('DX',self.position>>16); self.put('AX',self.position&65535)
            elif ax==0x3f00:
                assert self.get('BX')==5
                chunk=self.data[self.position:self.position+self.get('CX')]
                uc.mem_write(self.get('DS')*16+self.get('DX'),chunk)
                self.position+=len(chunk); self.put('AX',len(chunk))
            elif ax==0x3e00:
                assert self.get('BX')==5; self.closed+=1
            elif ax==0x3567: self.put('ES',0xe000); self.put('BX',0)
            else: pytest.fail(f'unexpected DOS {ax:04x}')
        elif number==0x2f:
            if ax==0x4300: self.put('AX',0x4380 if self.kind=='xms' else 0x4300)
            elif ax==0x4310: self.put('ES',0xf000); self.put('BX',0)
            else: pytest.fail(f'unexpected multiplex {ax:04x}')
        elif number==0xf2:
            if ax==0x0900:
                self.allocated=True; self.payload=bytearray(self.get('DX')*1024)
                self.put('DX',0x1234); self.put('AX',1)
            elif ax==0x0a00:
                assert self.get('DX')==0x1234; self.allocated=False; self.put('AX',1)
            elif ax==0x0b00:
                packet=bytes(uc.mem_read(self.get('DS')*16+self.get('SI'),16))
                size,source,so,destination,do=struct.unpack('<IHIHI',packet)
                assert not size % 2
                self.move(size,source,so,destination,do)
                self.put('AX',0 if self.failure=='move' else 1)
            else: pytest.fail(f'unexpected XMS {ax:04x}')
        elif number==0x67:
            if ax==0x4600: self.put('AX',0x40)
            elif ax==0x4300:
                self.allocated=True; self.payload=bytearray(self.get('BX')*16384)
                self.put('DX',0x1234); self.put('AX',0)
            elif ax==0x4500:
                assert self.get('DX')==0x1234; self.allocated=False; self.put('AX',0)
            elif ax==0x5700:
                packet=bytes(uc.mem_read(self.get('DS')*16+self.get('SI'),18))
                size,st,sh,so,sp,dt,dh,do,dp=struct.unpack('<IBHHHBHHH',packet)
                assert st in (0,1) and dt in (0,1) and st!=dt
                self.move(size,sh if st else 0,sp*16384+so if st else sp*65536+so,
                          dh if dt else 0,dp*16384+do if dt else dp*65536+do)
                self.put('AX',0x8000 if self.failure=='move' else 0)
            else: pytest.fail(f'unexpected EMS {ax:04x}')
        else: pytest.fail(f'unexpected interrupt {number:02x}')

    def move(self,size,source,so,destination,do):
        self.moves+=1
        assert (source,destination) in ((0x1234,0),(0,0x1234))
        if self.failure=='move': return
        if source:
            assert so+size<=len(self.payload)
            self.uc.mem_write((do >> 16)*16+(do & 65535),bytes(self.payload[so:so+size]))
        else:
            assert do+size<=len(self.payload)
            self.payload[do:do+size]=self.uc.mem_read((so >> 16)*16+(so & 65535),size)

    def call(self,name,*args):
        if name not in ('font_open', 'initialize'):
            place_text_buffer(self)
        for n,v in dict(CS=0x1000,DS=0x1000,ES=0x7890,SS=0x1000,SP=self.stack,EFLAGS=0x202).items(): self.put(n,v)
        self.uc.mem_write(0x10000+self.stack,struct.pack('<'+'H'*(len(args)+1),0xff00,*args))
        self.uc.emu_start(0x10000+self.symbols[name],0x1ff00,count=3000000)
        assert self.get('IP')==0xff00 and self.get('SP')==self.stack+2
        assert self.get('DS')==self.get('SS')==0x1000
        return self.get('AX')

    def patch(self, address, data):
        self.uc.mem_write(address, data)
        self.uc.ctl_remove_cache(address, address + len(data))

    def glyph(self, code):
        """Rows of both cells as the store hands them to the strip renderer.

        Pixels are left aligned in 32-bit rows, 64 per half; missing rows and
        the right half of a western character are zero.
        """
        rows = [0] * 128
        entry = 0x10000 + self.symbols['raster_packed_cell']
        width, height = self.word('font_width'), self.word('font_height')

        def observe(uc, address, size, _):
            source, _, position, pitch, bit = struct.unpack(
                '<5H', uc.mem_read(0x10000 + self.get('SP') + 2, 10))
            assert position in (0, 1)
            if not source:
                return
            data = bytes(uc.mem_read(0x10000 + source, pitch * height))
            for y in range(height):
                row = int.from_bytes(data[y * pitch:(y + 1) * pitch], 'big')
                bits = row >> (pitch * 8 - bit - width) & ((1 << width) - 1)
                rows[position * 64 + y] = bits << (32 - width)

        first = bytes(self.uc.mem_read(entry, 1))
        self.patch(entry, b'\xc3')
        hook = self.uc.hook_add(UC_HOOK_CODE, observe, begin=entry, end=entry)
        self.call('font_draw', code, 0x0707, 0, 1)
        self.uc.hook_del(hook)
        self.patch(entry, first)
        return tuple(rows)

    def native(self, code):
        """The 10x23 view used with pixels.native_rows."""
        rows = self.glyph(code)
        assert not any(rows[23:64]) and not any(rows[87:])
        return tuple(row >> 22 for row in rows[:23] + rows[64:87])


def sized_font(width, height):
    """Small format fixture: blank, asymmetric ASCII A and Chinese 中."""
    stride = (2 * width + 7) // 8
    record_size = (stride * height + 1) & ~1
    maps = [0] * (8434 * 2)
    slot = 256 + (0xd6 - 0xa1) * 94 + 0xd0 - 0xa1
    for bank in (0, 8434):
        maps[bank + 65] = 1
        maps[bank + slot] = 2
    records = [bytes(record_size)]
    for columns in (width, 2 * width):
        rows = [sum(1 << (stride * 8 - 1 - x) for x in range(columns)
                    if (x * 3 + y * 5) % 11 < 4)
                for y in range(height)]
        records.append(b''.join(row.to_bytes(stride, 'big') for row in rows).ljust(record_size, b'\0'))
    payload = struct.pack(f'<{len(maps)}H', *maps) + b''.join(records)
    return struct.pack('<8s4HI12x', b'HHFONT2\n', width, height, 8434, 3, len(payload)) + payload


class CatalogMachine(FontMachine):
    def __init__(self, image, limit=None):
        super().__init__(image)
        self.files = {'HH20.FNT': self.data, **{
            f'F{width:02}{height:02}.FNT': sized_font(width, height)
            for width, height in ((16, 39), (16, 23), (16, 20))}}
        self.write('font_selected', b'\0')
        self.write('screen', struct.pack('<HH', 1280, 1024))
        self.dta = (0x5678, 0x80)
        self.limit = limit
        self.requests = []

    def interrupt(self, uc, number, context):
        ax = self.get('AX')
        self.put('EFLAGS', self.get('EFLAGS') & ~1)
        if number == 0x21:
            if ax == 0x3d00:
                address = self.get('DS') * 16 + self.get('DX')
                name = bytes(uc.mem_read(address, 64)).split(b'\0')[0].decode()
                self.data = self.files[name]
                self.position = 0
                self.put('AX', 5)
                return
            if ax == 0x2f00:
                self.put('ES', self.dta[0]); self.put('BX', self.dta[1])
                return
            if ax == 0x1a00:
                self.dta = (self.get('DS'), self.get('DX'))
                return
            if ax in (0x4e00, 0x4f00):
                if ax == 0x4e00:
                    self.matches = iter(name for name in self.files if name.startswith('F'))
                name = next(self.matches, None)
                if name is None:
                    self.put('AX', 18); self.put('EFLAGS', self.get('EFLAGS') | 1)
                else:
                    uc.mem_write(self.dta[0] * 16 + self.dta[1] + 30,
                                 name.encode() + b'\0')
                return
        if number == 0xf2 and ax == 0x0900:
            self.requests.append(self.get('DX'))
            if self.limit is not None and self.get('DX') > self.limit:
                self.put('AX', 0); self.put('BX', 0xa0)
                return
        super().interrupt(uc, number, context)


@pytest.mark.parametrize('limit', [None, 80])
def test_catalog_preserves_dta_and_trims_only_optional_sizes(vesa_driver, limit):
    machine = CatalogMachine(vesa_driver, limit)
    assert machine.call('font_open') == 1
    assert machine.dta == (0x5678, 0x80)
    assert (machine.word('font_width'), machine.word('font_height')) == (16, 39)
    assert machine.allocated
    if limit is None:
        assert len(machine.requests) == 1
        assert machine.call('font_choose', 1280, 1024, 50, 1)
        assert machine.word('font_height') == 20
        assert machine.call('font_choose', 1280, 1024, 25, 1)
        assert machine.word('font_height') == 39
    else:
        assert len(machine.requests) == 4
        assert machine.requests == sorted(machine.requests, reverse=True)
        assert not machine.call('font_choose', 1280, 1024, 50, 0)
    machine.call('font_close')
    assert not machine.allocated


@pytest.mark.parametrize('kind', ['xms', 'ems'])
@pytest.mark.parametrize('width,height', [(8, 16), (9, 23), (10, 20), (12, 29), (16, 39), (23, 63), (24, 64)])
def test_variable_font_cache_and_half_boundaries(vesa_driver, kind, width, height):
    m = FontMachine(vesa_driver, kind, sized_font(width, height))
    assert m.call('font_open') == 1 and m.closed == 2
    assert (m.word('font_width'), m.word('font_height')) == (width, height)
    for code in (32, 65, 0xd6d0):
        result = m.glyph(code)
        expected = []
        for half in range(2):
            for y in range(64):
                expected.append(sum(1 << (31 - x) for x in range(width)
                    if y < height and code != 32 and (half == 0 or code >= 256)
                    and ((x + half * width) * 3 + y * 5) % 11 < 4))
        assert result == tuple(expected)
        moves = m.moves
        m.glyph(code)
        assert m.moves == moves


@pytest.mark.parametrize('offset,value', [(8, 7), (8, 25), (10, 15), (10, 65), (20, 1), (14, 0), (16, 0)])
def test_invalid_variable_font_is_rejected_before_allocation(vesa_driver, offset, value):
    data = bytearray(sized_font(12, 29))
    struct.pack_into('<H', data, offset, value)
    m = FontMachine(vesa_driver, data=bytes(data))
    assert m.call('font_open') == 0 and m.closed == 1 and not m.allocated


@pytest.mark.parametrize('width,height', [(12, 29), (16, 39), (24, 64)])
def test_variable_font_downloaded_bitmap_fills_cell(vesa_driver, width, height):
    m = FontMachine(vesa_driver, data=sized_font(width, height))
    assert m.call('font_open') == 1
    code = 65
    bitmap = bytes((y * 13 + 0x81) & 255 for y in range(16))
    offset = len(m.data) - 32 + 32768 + code * 16
    m.payload[offset:offset + 16] = bitmap
    m.uc.mem_write(0x10000 + m.symbols['font_custom'] + code, b'\1')
    result = m.glyph(code)
    expected = [sum(1 << (31 - x) for x in range(width)
                    if bitmap[y * 16 // height] & (128 >> (x * 8 // width)))
                for y in range(height)]
    assert result == tuple(expected + [0] * (128 - height))


@pytest.mark.parametrize('kind',['xms','ems'])
def test_font_load_cache_and_traditional_bank(vesa_driver,kind):
    m=FontMachine(vesa_driver,kind)
    assert m.call('font_open')==1 and m.closed==2
    assert m.word('font_kind')==({'xms':1,'ems':2}[kind])
    assert m.payload[:len(m.data)-32]==m.data[32:]
    for traditional in (False,True):
        m.write('traditional',bytes([not traditional]))
        for code in (32,65,0xba,0xc9,0xa6a1,0xa6c1,0xbaba,0xd6d0,0xcec4,0xd7d6):
            for repeated in range(2):
                before=m.moves
                expected=native_rows(code,traditional=traditional)+native_rows(code,1,traditional)
                assert m.native(code)==tuple(expected)
                if repeated: assert m.moves==before
    assert m.word('font_fault')==0
    m.call('font_close'); assert not m.allocated


@pytest.mark.parametrize('kind',['xms','ems'])
@pytest.mark.parametrize('corruption',['signature','geometry','truncated','trailing','move'])
def test_font_failed_install_closes_file_and_releases_storage(vesa_driver,kind,corruption):
    raw=bytearray((ROOT/'fonts/HH20.FNT').read_bytes())
    if corruption=='signature': raw[0]=0
    elif corruption=='geometry': raw[8]=8
    elif corruption=='truncated': raw=raw[:-2]
    elif corruption=='trailing': raw+=b'junk'
    m=FontMachine(vesa_driver,kind,bytes(raw),failure=corruption)
    assert m.call('font_open')==0 and m.closed==(2 if corruption=='move' else 1)
    assert not m.allocated and m.word('font_kind')==0


@pytest.mark.parametrize('kind',['xms','ems'])
def test_runtime_font_failure_is_not_cached(vesa_driver,kind):
    m=FontMachine(vesa_driver,kind); assert m.call('font_open')==1
    m.failure='move'; assert not any(m.native(65)) and m.word('font_fault')==1
    m.failure=None; before=m.moves
    assert m.native(65)[:23]==tuple(native_rows(65))
    assert m.moves==before+2


@pytest.mark.parametrize('kind', ['xms', 'ems'])
def test_alphabet_fits_cache_and_batches_record_map_reads(vesa_driver, kind):
    m = FontMachine(vesa_driver, kind)
    assert m.call('font_open') == 1
    before = m.moves
    for code in range(65, 91):
        assert m.native(code)[:23] == tuple(native_rows(code))
    assert m.moves-before == 27  # one map page and 26 glyphs
    before = m.moves
    for _ in range(3):
        for code in range(65, 91):
            m.glyph(code)
    assert m.moves == before


@pytest.mark.parametrize('kind', ['xms', 'ems'])
@pytest.mark.parametrize('filename,count', [('F1639.FNT', 26), ('F2441.FNT', 26)])
def test_large_native_working_set_reuses_cached_pixels(vesa_driver, kind, filename, count):
    data = (ROOT / 'fonts/large' / filename).read_bytes()
    width, height = struct.unpack_from('<HH', data, 8)
    stride = (width * 2 + 7) // 8
    record_bytes = (stride * height + 1) & ~1
    m = FontMachine(vesa_driver, kind, data)
    assert m.call('font_open') == 1
    snapshot = bytes((i * 17 + 3) & 255 for i in range(8192))
    m.write('text_transfer', snapshot)
    before = m.moves
    for cycle in range(3):
        for code in range(65, 65 + count):
            pixels_seen = m.glyph(code)
            record = struct.unpack_from('<H', data, 32 + code * 2)[0]
            pixels = data[32 + 33736 + record * record_bytes:]
            expected = []
            for half in range(2):
                for y in range(64):
                    bits = 0
                    if y < height:
                        row = int.from_bytes(pixels[y * stride:(y + 1) * stride], 'big')
                        for x in range(width):
                            bits |= ((row >> (stride * 8 - 1 - x - half * width)) & 1) << (31 - x)
                    expected.append(bits)
            assert pixels_seen == tuple(expected)
        assert m.moves - before == count + 1, 'A warmed working set must not fetch glyphs again'
        assert bytes(m.uc.mem_read(0x10000 + m.symbols['text_transfer'], 8192)) == snapshot


def test_cropped_alphabet_stays_resident_without_repacking(vesa_driver):
    m = FontMachine(vesa_driver, data=(ROOT / 'fonts/large/F2441.FNT').read_bytes())
    assert m.call('font_open') == 1
    instructions = [0]

    def count_instruction(*unused):
        instructions[0] += 1

    for code in range(65, 91):
        m.glyph(code)
    m.patch(0x10000 + m.symbols['raster_packed_cell'], b'\xc3')
    m.uc.hook_add(UC_HOOK_CODE, count_instruction)
    instructions[0] = 0
    moves = m.moves
    for code in range(65, 91):
        m.call('font_draw', code, 7, 0, 1)
    assert m.moves == moves
    # Leave room for compiler variation, but catch a return to a per-pixel
    # fetch/repack loop (over 140,000 instructions for this working set).
    assert 0 < instructions[0] < 60000


@pytest.mark.parametrize('kind', ['xms', 'ems'])
@pytest.mark.parametrize('width,height', [(9, 23), (24, 64)])
def test_mixed_glyph_cache_wrap_keeps_every_pixel(vesa_driver, kind, width, height):
    stride = (width * 2 + 7) // 8
    record_bytes = (stride * height + 1) & ~1
    random_bytes = random.Random(213)
    records = [bytes(random_bytes.randrange(256) for _ in range(record_bytes))
               for _ in range(61)]
    if width == 24:
        for index in range(0, len(records), 3):
            pixels = bytearray(record_bytes)
            first = index % 40
            for row in range(first, first + 20):
                pixels[row * stride:row * stride + 3] = records[index][row * stride:row * stride + 3]
            records[index] = bytes(pixels)
    mapping = [slot % len(records) for slot in range(8434)] * 2
    payload = struct.pack('<16868H', *mapping) + b''.join(records)
    data = struct.pack('<8s4HI12x', b'HHFONT2\n', width, height, 8434,
                       len(records), len(payload)) + payload
    m = FontMachine(vesa_driver, kind, data)
    assert m.call('font_open') == 1
    # Repeated arena wraps interleave raw, cropped and downloaded 16-byte
    # glyphs; their unequal sizes and format flags must not alias.
    custom_code = 200
    custom = bytes([0x81, 0x42, 0x24, 0x18] * 4)
    offset = len(payload) + 32768 + custom_code * 16
    m.payload[offset:offset + 16] = custom
    m.uc.mem_write(0x10000 + m.symbols['font_custom'] + custom_code, b'\1')
    for code in list(range(61)) + list(range(60, -1, -1)):
        seen = m.glyph(code)
        pixels = records[code]
        expected = []
        for half in range(2):
            for y in range(64):
                bits = 0
                if y < height:
                    row = int.from_bytes(pixels[y * stride:(y + 1) * stride], 'big')
                    # Western text is one cell and a space is always blank.
                    bits = 0 if code == 32 or half and code < 256 else ((row >> (stride * 8 - (half + 1) * width)) &
                            ((1 << width) - 1)) << (32 - width)
                expected.append(bits)
        assert seen == tuple(expected)
        expected_custom = [sum(1 << (31 - x) for x in range(width)
                           if custom[y * 16 // height] & (128 >> (x * 8 // width)))
                           for y in range(height)]
        assert m.glyph(custom_code) == tuple(
            expected_custom + [0] * (128 - height))


def test_font_row_switch_discards_compact_cache(vesa_driver):
    m = CatalogMachine(vesa_driver)
    assert m.call('font_open') == 1
    for rows, height in ((25, 39), (50, 20), (43, 23), (25, 39)):
        assert m.call('font_choose', 1280, 1024, rows, 1)
        assert m.word('font_height') == height
        for code in (65, 0xd6d0, 65):
            seen = m.glyph(code)
            expected = [sum(1 << (31 - x) for x in range(16)
                            if y < height and (half == 0 or code >= 256) and
                            ((x + half * 16) * 3 + y * 5) % 11 < 4)
                        for half in range(2) for y in range(64)]
            assert seen == tuple(expected)


@pytest.mark.parametrize('kind', ['xms', 'ems'])
def test_record_map_tail_and_failed_replacement(vesa_driver, kind):
    m = FontMachine(vesa_driver, kind)
    assert m.call('font_open') == 1
    for code in (0xf7fe, 65, 0xf7fd):
        assert m.native(code) == tuple(native_rows(code)+native_rows(code, 1))
    m.failure = 'move'
    assert not any(m.glyph(66))
    m.failure = None
    assert m.native(66)[:23] == tuple(native_rows(66))
    assert m.native(0xf7fc) == tuple(native_rows(0xf7fc)+native_rows(0xf7fc, 1))


@pytest.mark.parametrize('kind',['xms','ems'])
def test_downloaded_glyph_updates_without_invalidating_unrelated_cells(vesa_driver,kind):
    m=FontMachine(vesa_driver,kind); assert m.call('font_open')==1
    invalidations=[]
    entry=0x10000+m.symbols['invalidate_prompt']
    m.uc.hook_add(UC_HOOK_CODE,lambda uc,address,size,data: invalidations.append(address),
                 begin=entry,end=entry)
    # Replace only the hardware observation boundary; execute the real cache,
    # change detection, external-memory transfers and bitmap raster preparation.
    m.uc.mem_write(0x10000+m.symbols['font_snapshot'],b'\xb8\x01\x00\xc3')
    rom=bytes((i*13+i//16)&255 for i in range(4096))
    m.uc.mem_write(0x30000,rom); m.write('font_segment',struct.pack('<H',0x3000))
    m.write('font_offset',b'\0\0'); m.write('text_cells',struct.pack('<H',2000))
    bitmap=bytearray(rom); code=0xb9
    bitmap[code*16:code*16+16]=bytes([0x81]*16)
    address=0x10000+m.symbols['text_transfer']+4096
    m.uc.mem_write(address,bytes(bitmap)); m.call('font_sync')
    flags=bytes(m.uc.mem_read(0x10000+m.symbols['font_custom'],256))
    assert [i for i,f in enumerate(flags) if f&1]==[code]
    expected=sum(((0x81>>(7-x*8//10))&1)<<(9-x) for x in range(10))
    assert m.native(code)==(expected,)*23+(0,)*23
    moves=m.moves
    assert len(invalidations)==1
    invalidations.clear()
    instructions=[]
    trace=m.uc.hook_add(UC_HOOK_CODE,lambda uc,pc,size,data: instructions.append(pc))
    m.uc.mem_write(address,bytes(bitmap)); m.call('font_sync')
    m.uc.hook_del(trace)
    # An unchanged 4 KiB snapshot needs one dword comparison per four bytes,
    # not a per-character ROM comparison and another walk over the text page.
    assert len(instructions)<4096
    m.glyph(code)
    assert m.moves==moves+1, 'Unchanged glyph must reuse its decoded cache entry'
    assert invalidations==[]
    screen=bytes([code,7,65,7])*1000
    m.write('shadow',screen)
    bitmap[code*16:code*16+16]=bytes([0xff]*16)
    m.uc.mem_write(address,bytes(bitmap)); m.call('font_sync')
    assert len(invalidations)==1
    shadow=bytes(m.uc.mem_read(0x10000+m.symbols['shadow'],4000))
    assert shadow[2::4]==screen[2::4] and shadow[3::4]==screen[3::4]
    assert shadow[1::4]==bytes([0xf8])*1000
    assert m.native(code)[:23]==(0x3ff,)*23
    m.uc.mem_write(address,rom); m.call('font_sync')
    assert m.native(code)[:23]==tuple(native_rows(code))


@pytest.mark.parametrize('kind', ['xms', 'ems'])
def test_downloaded_font_is_compared_in_small_passes(vesa_driver, kind):
    """/25 leaves 4000 bytes for the comparison instead of 8192."""
    m = FontMachine(vesa_driver, kind)
    assert m.call('font_open') == 1
    buffer = m.symbols['shadow'] + 4000
    m.write('transfer', struct.pack('<H', buffer))
    m.write('font_pass', struct.pack('<H', 64))
    rom = bytes((i * 13 + i // 16) & 255 for i in range(4096))
    m.uc.mem_write(0x30000, rom)
    m.write('font_segment', struct.pack('<H', 0x3000))
    m.write('font_offset', b'\0\0')
    m.write('text_cells', struct.pack('<H', 2000))
    plane = bytearray(rom)
    entry = 0x10000 + m.symbols['font_snapshot']
    m.uc.mem_write(entry, b'\xb8\x01\x00\xc3')
    passes = []

    def snapshot(uc, address, size, data):
        stack = uc.reg_read(reg.UC_X86_REG_SS) * 16 + uc.reg_read(reg.UC_X86_REG_SP)
        first = struct.unpack('<H', uc.mem_read(stack + 2, 2))[0]
        passes.append(first)
        uc.mem_write(0x10000 + buffer + 1024, bytes(plane[first * 16:first * 16 + 1024]))
    m.uc.hook_add(UC_HOOK_CODE, snapshot, begin=entry, end=entry)
    guard = bytes(m.uc.mem_read(0x10000 + buffer + 2048, 1000))

    def sync():
        passes.clear()
        m.call('font_sync')
        assert passes == [0, 64, 128, 192]
        assert bytes(m.uc.mem_read(0x10000 + buffer + 2048, 1000)) == guard
        flags = bytes(m.uc.mem_read(0x10000 + m.symbols['font_custom'], 256))
        return [i for i, f in enumerate(flags) if f & 1]

    assert sync() == []
    for code in (3, 63, 64, 0xb9, 0xff):
        plane[code * 16:code * 16 + 16] = bytes([code ^ 0x5a] * 16)
    assert sync() == [3, 63, 64, 0xb9, 0xff]
    assert sync() == [3, 63, 64, 0xb9, 0xff]
    plane[64 * 16:65 * 16] = rom[64 * 16:65 * 16]
    assert sync() == [3, 63, 0xb9, 0xff]
