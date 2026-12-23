"""Strip renderer: runs of cells against a VGA model and a per-pixel oracle."""
import random
import struct

import pytest

from qa.spec.planar_memory import PlanarMemory
from qa.spec.test_vesa_api import Driver, vesa_driver

pytestmark = pytest.mark.unit

ATTRIBUTES = (0x00, 0xff, 0x07, 0x70, 0x1e, 0x2f, 0xa5, 0x44)


def source_rows(width, height, bit, seed):
    pitch = (bit + width + 7) // 8
    data = random.Random(seed).randbytes(pitch * height)
    ink = [[bool(data[y * pitch + (bit + x) // 8] & (128 >> ((bit + x) & 7)))
            for x in range(width)] for y in range(height)]
    return data, pitch, ink


def configure(machine, width, height, scale, x, y, pitch, screen=(1920, 1080)):
    machine.write('screen', struct.pack('<4H', *screen, pitch, 0xa000))
    for name, value in dict(font_width=width, font_height=height,
                            raster_height=height, viewport_x=x, viewport_y=y,
                            text_rows=25, pixel_scale=scale,
                            display_pitch=pitch, bank_step=1).items():
        machine.write(name, struct.pack('<H', value))
    machine.write('active', b'\1')


def draw(machine, cells, width, height):
    """CELLS: (position, attribute, blank). Returns {position: (attr, ink)}."""
    result = {}
    for index, (position, attribute, blank) in enumerate(cells):
        bit = width if index % 2 else 0
        data, pitch, ink = source_rows(width, height, bit, index + width * height)
        machine.uc.mem_write(0x1d000, data)
        machine.uc.mem_write(0x1fe02, struct.pack(
            '<5H', 0 if blank else 0xd000, attribute, position, pitch, bit))
        machine.run('raster_packed_cell', limit=1000000)
        result[position] = attribute, None if blank else ink
    machine.run('raster_flush', limit=10000000)
    return result


def pixels(drawn, width, height, scale, x, y):
    """{(x, y): color index} for everything the cells cover."""
    result = {}
    for position, (attribute, ink) in drawn.items():
        left = x + (position & 255) * width * scale
        top = y + (position >> 8) * height * scale
        for row in range(height * scale):
            for column in range(width * scale):
                on = ink and ink[row // scale][column // scale]
                result[left + column, top + row] = (
                    attribute & 15 if on else attribute >> 4 & 15)
    return result


def check_planar(image, width, height, scale, x, y, pitch, cells):
    def bios(machine):
        assert machine.get('AX') == 0x4f05
        memory.bank = machine.get('DX')
        assert memory.bank < 4
        machine.put('AX', 0x004f)
    machine = Driver(image, bios)
    configure(machine, width, height, scale, x, y, pitch)
    original = [bytes((i * 29 + i // 251 + plane * 71) & 255
                      for i in range(262144)) for plane in range(4)]
    memory = PlanarMemory(machine, original)
    expected = [bytearray(plane) for plane in original]
    drawn = draw(machine, cells, width, height)
    for (column, row), color in pixels(drawn, width, height, scale, x, y).items():
        offset, mask = row * pitch + column // 8, 128 >> (column & 7)
        for plane in range(4):
            expected[plane][offset] = (expected[plane][offset] & ~mask) | (
                mask if color >> plane & 1 else 0)
    for plane in range(4):
        assert memory.planes[plane] == expected[plane], plane
    assert memory.gc[1] == memory.gc[5] == 0 and memory.gc[8] == 255
    assert memory.mask == 15
    return memory


@pytest.mark.parametrize('attribute', ATTRIBUTES)
@pytest.mark.parametrize('width,height', [(8, 16), (10, 23), (12, 29), (16, 39), (24, 64)])
@pytest.mark.parametrize('shift', [0, 3, 4, 7])
def test_single_cell_colors_and_neighbors(vesa_driver, width, height, shift, attribute):
    # Scanline 273 of a 240-byte pitch crosses the 64 KiB window.
    check_planar(vesa_driver, width, height, 1, shift, 265, 240,
                 [(0, attribute, False)])


@pytest.mark.parametrize('width,height,scale', [
    (8, 16, 1), (9, 23, 1), (10, 23, 1), (12, 29, 1), (17, 64, 1),
    (23, 63, 1), (24, 41, 1), (10, 23, 2), (24, 64, 2), (8, 16, 3), (10, 23, 4)])
@pytest.mark.parametrize('shift', [0, 1, 7])
def test_runs_split_at_every_boundary(vesa_driver, width, height, scale, shift):
    # Long run, color changes, a gap, blanks that keep the ink of either
    # neighbor, and a second row. 255 puts bank edges inside scanlines.
    cells = [(column, 0x1e, column % 5 == 3) for column in range(14)]
    cells += [(14, 0x1f, False), (15, 0x4f, True), (16, 0x4a, False),
              (17, 0x4b, True), (18, 0x4a, False), (20, 0x4a, False),
              (0x100, 0x4a, False), (0x101, 0x4a, False)]
    if scale > 2:
        cells = [cell for cell in cells if (cell[0] & 255) < 12]
    check_planar(vesa_driver, width, height, scale, shift, 180, 255, cells)


def test_aligned_run_never_reads_video_memory(vesa_driver):
    memory = check_planar(vesa_driver, 8, 16, 1, 0, 4, 240,
                          [(column, 0x17, False) for column in range(80)])
    assert not memory.reads


def test_strip_reads_only_its_partial_edges(vesa_driver):
    memory = check_planar(vesa_driver, 10, 23, 1, 3, 4, 240,
                          [(column, 0x1e, False) for column in range(40)])
    # Two edge bytes per scanline and pass; the interior loads no latches.
    assert len(memory.reads) <= 2 * 2 * 23


@pytest.mark.parametrize('depth', [2, 4])
@pytest.mark.parametrize('width,height,scale', [(8, 16, 1), (10, 23, 1), (12, 29, 1),
                                                (24, 41, 1), (9, 23, 2), (10, 23, 3)])
@pytest.mark.parametrize('attribute', [0x1e, 0x70])
def test_direct_color_runs_cross_the_window(vesa_driver, depth, width, height,
                                            scale, attribute):
    memory = bytearray((i * 29 + i // 251) & 255 for i in range(1 << 22))
    state = dict(bank=0)

    def bios(machine):
        assert machine.get('AX') == 0x4f05
        start = state['bank'] << 16
        memory[start:start + 65536] = machine.uc.mem_read(0xa0000, 65536)
        state['bank'] = machine.get('DX')
        start = state['bank'] << 16
        machine.uc.mem_write(0xa0000, bytes(memory[start:start + 65536]))
        machine.put('AX', 0x004f)

    machine = Driver(vesa_driver, bios)
    x, y, pitch = 5, 37, 1280 * depth
    configure(machine, width, height, scale, x, y, pitch, (1280, 1024))
    machine.write('linear_color', b'\1')
    machine.write('linear_bpp_bytes', bytes([depth]))
    machine.write('have_bank', b'\1')
    machine.write('raster_lut_key', b'\xff\xff')
    palette = [(i * 0x01234567 + 0x89abcd) & (0xffff if depth == 2 else 0xffffffff)
               for i in range(16)]
    machine.write('linear_palette', struct.pack('<16I', *palette))
    machine.uc.mem_write(0xa0000, bytes(memory[:65536]))
    expected = bytearray(memory)
    cells = [(column, attribute, column == 4) for column in range(18)]
    cells += [(18, attribute ^ 0x22, False), (0x100, attribute, False)]
    drawn = draw(machine, cells, width, height)
    machine.put('AX', 0x4f05)
    start = state['bank'] << 16
    memory[start:start + 65536] = machine.uc.mem_read(0xa0000, 65536)
    for (column, row), color in pixels(drawn, width, height, scale, x, y).items():
        offset = row * pitch + column * depth
        expected[offset:offset + depth] = palette[color].to_bytes(depth, 'little')
    assert memory == expected
