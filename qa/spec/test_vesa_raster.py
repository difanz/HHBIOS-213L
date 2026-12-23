"""Exercise linked 386 raster loops against a per-pixel memory oracle."""
import struct

import pytest
from unicorn import UC_HOOK_INSN, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MEM_WRITE
from unicorn import x86_const as reg

from qa.spec.test_vesa_api import Driver, vesa_driver
from qa.spec.planar_memory import PlanarMemory

pytestmark = pytest.mark.unit


@pytest.mark.parametrize('column', [0, 70])
@pytest.mark.parametrize('width', [8, 10])
@pytest.mark.parametrize('style', [1, 2])
@pytest.mark.parametrize('inset', [0, 1])
def test_status_panel_edges_preserve_glyph_area_and_neighbors(vesa_driver, column,
                                                            width, style, inset):
    initial = bytes((i * 53 + 17) & 255 for i in range(131072))
    def bios(machine):
        assert machine.get('AX') == 0x4f05
        memory.bank = machine.get('DX')
        machine.put('AX', 0x004f)
    machine = Driver(vesa_driver, bios)
    memory = PlanarMemory(machine, [initial] * 4)
    machine.write('screen', struct.pack('<4H', 1920, 1080, 240, 0xa000))
    for name, value in dict(viewport_x=0, viewport_y=43, text_rows=10,
                            raster_height=23, font_width=24, pixel_scale=1,
                            display_pitch=240, bank_step=1).items():
        machine.write(name, struct.pack('<H', value))
    machine.write('active', b'\1')
    # Args sit above the return address and below the stack canary.
    sp = machine.symbols['stack_bottom'] - 2 - 8
    machine.uc.mem_write((0x1000 << 4) + sp,
                         struct.pack('<5H', 0xff00, column, width, style, inset))
    for name, value in dict(CS=0x1000, DS=0x1000, SS=0x1000, SP=sp,
                            EFLAGS=0x202).items():
        machine.put(name, value)
    machine.uc.emu_start(0x10000 + machine.symbols['raster_status_panel'],
                         0x1ff00, count=1000000)
    assert machine.get('IP') == 0xff00
    assert machine.read('stack_bottom', 2) == b'\x5a\xa5'
    left, right = column * 24 + 1, (column + width) * 24 - 2
    top, bottom = 273, 295 + 2 * inset
    light, dark = (8, 15) if style == 2 else (15, 0)
    pixels = {}
    if inset:
        pixels.update({(x, top): light for x in range(left, right + 1)})
        pixels.update({(x, bottom): dark for x in range(left, right + 1)})
    for y in range(top + inset, bottom - inset + 1):
        pixels.update({(left, y): light, (left + 1, y): light,
                       (right - 1, y): dark, (right, y): dark})
    for plane in range(4):
        expected = bytearray(initial)
        for (x, y), color in pixels.items():
            offset, mask = y * 240 + x // 8, 128 >> (x & 7)
            expected[offset] = (expected[offset] & ~mask) | (mask if color & (1 << plane) else 0)
        assert memory.planes[plane] == expected


@pytest.mark.parametrize('shift', [0, 1, 3, 7])
@pytest.mark.parametrize('color', [0, 7, 8, 15])
def test_status_frame_preserves_neighbors_across_banks(vesa_driver, shift, color):
    initial = bytes((i * 53 + 17) & 255 for i in range(131072))

    def bios(machine):
        assert machine.get('AX') == 0x4f05
        memory.bank = machine.get('DX')
        machine.put('AX', 0x004f)

    machine = Driver(vesa_driver, bios)
    memory = PlanarMemory(machine, [initial] * 4)
    machine.write('screen', struct.pack('<4H', 1920, 1080, 240, 0xa000))
    for name, value in dict(viewport_x=shift, font_width=10, pixel_scale=1,
                            display_pitch=240, bank_step=1).items():
        machine.write(name, struct.pack('<H', value))
    machine.write('active', b'\1')
    # Scanline 273 crosses the 64 KiB aperture after sixteen bytes.
    machine.uc.mem_write(0x1fe02, struct.pack('<2H', 273, color))
    machine.run('raster_status_edge')
    for plane in range(4):
        expected = bytearray(initial)
        for x in range(shift, shift + 800):
            offset, mask = 273 * 240 + x // 8, 128 >> (x & 7)
            expected[offset] = (expected[offset] & ~mask) | (mask if color & (1 << plane) else 0)
        assert memory.planes[plane] == expected
    assert memory.gc[1] == 0 and memory.gc[8] == 255


@pytest.mark.parametrize('count', [0, 1, 2, 3, 79, 80, 81, 3920])
@pytest.mark.parametrize('destination,source', [(0, 80), (80, 0), (1, 0), (0, 1), (0, 0)])
def test_cell_block_move_preserves_overlap_and_registers(vesa_driver, count, destination, source):
    machine = Driver(vesa_driver, lambda m: pytest.fail('text moves need no BIOS'))
    original = bytes((i * 53 + 17) & 255 for i in range(8200))
    machine.uc.mem_write(0x30000, original)
    machine.uc.mem_write(0x1fe02, struct.pack('<5H', 2, 0x3000, destination, source, count))
    registers = {name: 0xa1234567 + i for i, name in
                 enumerate(('EAX', 'EBX', 'ECX', 'EDX', 'ESI', 'EDI', 'EBP'))}
    machine.run('move_cells', ES=0x4321, EFLAGS=0x602, **registers)
    expected = bytearray(original)
    start = 2 + destination * 2
    expected[start:start + count * 2] = original[2 + source * 2:2 + (source + count) * 2]
    assert machine.uc.mem_read(0x30000, len(original)) == expected
    assert all(machine.get(name) == value for name, value in registers.items())
    assert machine.get('DS') == 0x1000 and machine.get('ES') == 0x4321
    assert machine.get('EFLAGS') & 0x400


@pytest.mark.parametrize('count', [0, 1, 2, 3, 80, 4000])
def test_cell_block_fill_preserves_guards(vesa_driver, count):
    machine = Driver(vesa_driver, lambda m: pytest.fail('text fills need no BIOS'))
    machine.uc.mem_write(0x30000, b'\xa5' * 8004)
    machine.uc.mem_write(0x1fe02, struct.pack('<4H', 2, 0x3000, 0x9e20, count))
    machine.run('fill_cells', EFLAGS=0x602)
    assert machine.uc.mem_read(0x30000, 8004) == b'\xa5' * 2 + b'\x20\x9e' * count + b'\xa5' * (8002 - count * 2)
    assert machine.get('EFLAGS') & 0x400


@pytest.mark.parametrize('width,scale,lines', [(8, 1, 0), (8, 1, 2), (16, 1, 16),
                                              (24, 2, 3), (24, 4, 32)])
@pytest.mark.parametrize('shift', range(8))
def test_cursor_byte_masks_match_pixels_across_banks(vesa_driver, width, scale, lines, shift):
    initial = bytes((i*19+i//160) & 255 for i in range(131072))
    planes = [bytearray(initial) for _ in range(4)]
    state = dict(bank=0, plane=0, writes=0)
    def save():
        start = state['bank']*65536
        planes[state['plane']][start:start+65536] = m.uc.mem_read(0xa0000, 65536)
    def load():
        start = state['bank']*65536
        m.uc.mem_write(0xa0000, bytes(planes[state['plane']][start:start+65536]))
    def bios(m):
        assert m.get('AX') == 0x4f05
        save()
        state['bank'] = m.get('DX')
        assert state['bank'] in (0, 1)
        load()
        m.put('AX', 0x004f)
    m = Driver(vesa_driver, bios)
    # Register save/restore is tested through the IRQ boundary elsewhere.
    m.uc.mem_write(0x10000+m.symbols['begin_draw'], b'\xb8\1\0\xc3')
    m.uc.mem_write(0x10000+m.symbols['end_draw'], b'\xc3')
    m.write('screen', struct.pack('<4H', 1280, 1024, 160, 0xa000))
    for name, value in dict(font_width=width, font_body_height=64, raster_height=64,
                            viewport_x=760+shift, viewport_y=350, pixel_scale=scale,
                            display_pitch=160, bank_step=1).items():
        m.write(name, struct.pack('<H', value))
    m.write('active', b'\1')
    load()
    def out(uc, port, size, value, _):
        if port == 0x3ce:
            assert size == 2 and value & 255 == 4
            save()
            state['plane'] = value >> 8
            load()
    def write(uc, access, address, size, value, _):
        state['writes'] += size
    m.uc.hook_add(UC_HOOK_INSN, out, None, 1, 0, reg.UC_X86_INS_OUT)
    m.uc.hook_add(UC_HOOK_MEM_WRITE, write, begin=0xa0000, end=0xaffff)
    m.uc.mem_write(0x1fe02, struct.pack('<2H', 0, lines))
    m.run('raster_cursor', limit=3000000)
    save()
    height = ((min(lines, 16)*64+15)//16)*scale
    x, y = 760+shift, 350+64*scale-height
    expected = bytearray(initial)
    for row in range(height):
        for column in range(width*scale):
            expected[(y+row)*160+(x+column)//8] ^= 128 >> ((x+column) & 7)
    assert all(plane == expected for plane in planes)
    assert state['writes'] == 4*height*((shift+width*scale+7)//8)
