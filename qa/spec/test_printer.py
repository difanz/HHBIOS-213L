"""The column output of PRNT and PRTH against a bit-by-bit model."""


import pytest

from qa.spec.print_machine import Printer, assemble, font_byte

pytestmark = pytest.mark.unit

HANZI = '汉'.encode('gb2312')
PATTERNS = [  # one byte per printed column, from D_0230
    '88 00 00 00 88 00 00 00', 'AA 00 80 00 80 00 80 00',
    '80 00 80 00 80 00 80 00', 'AA 00 00 00 00 00 00 00',
    '10 20 40 80 01 02 04 08', '80 40 20 10 08 04 02 01',
    '90 60 60 90 09 06 06 09']


@pytest.fixture(scope='module')
def drivers(source_dir, tmp_path_factory):
    output = tmp_path_factory.mktemp('printer')
    return {name: assemble(name, source_dir, output) for name in ('PRNT', 'PRTH')}


def glyph():
    code = int.from_bytes(HANZI, 'big')
    return [[font_byte(code, column, row) for row in range(3)]
            for column in range(24)]


def bands(sent, width=3):
    """The graphics of every ESC * 27h command."""
    found, at = [], 0
    while (at := sent.find(b'\x1b*\x27', at)) >= 0:
        columns = sent[at + 3] | sent[at + 4] << 8
        data = sent[at + 5:at + 5 + columns * width]
        found.append([list(data[i:i + width]) for i in range(0, len(data), width)])
        at += 5 + columns * width
    return found


def stretch(column, factor):
    bits = ''.join(f'{byte:08b}' for byte in column)
    bits = ''.join(bit * factor for bit in bits)
    data = [int(bits[i:i + 8], 2) for i in range(0, len(bits), 8)]
    return [data[i:i + 3] for i in range(0, len(data), 3)]


def test_plain_hanzi_columns(drivers):
    assert bands(Printer(drivers['PRNT']).text(HANZI + b'\n')) == [glyph()]


@pytest.mark.parametrize('style,wide,tall', [(b'B', 2, 1), (b'C', 1, 2), (b'D', 2, 2)])
def test_enlarged_columns(drivers, style, wide, tall):
    sent = Printer(drivers['PRNT']).text(b'\x1bI' + style + HANZI + b'\n')
    assert bands(sent) == [
        [stretch(column, tall)[band] for column in glyph() for _ in range(wide)]
        for band in range(tall)]


@pytest.mark.parametrize('background', range(8))
@pytest.mark.parametrize('inverse,light', [(0, 0), (1, 0), (0, 1), (1, 1)])
def test_column_attributes(drivers, background, inverse, light):
    attributes = b''.join((b'%%%d' % background if background else b'',
                           b'\\' if inverse else b'', b';' if light else b''))
    text = (b'`' + attributes + b'`' if attributes else b'') + HANZI + b'\n'
    (actual,) = bands(Printer(drivers['PRNT']).text(text))
    pattern = bytes.fromhex(PATTERNS[background - 1]) if background else bytes(8)
    # The pattern runs on over the line; its phase is the driver's choice.
    models = []
    for phase in range(8):
        model = []
        for index, column in enumerate(glyph(), phase):
            column = [byte | pattern[index & 7] for byte in column]
            if inverse:
                column = [byte ^ 255 for byte in column]
            model.append([0, 0, 0] if light and index & 1 else column)
        models.append(model)
    assert actual in models


@pytest.mark.parametrize('model', ['4', '7', '8', '9'])
def test_printers_with_the_lowest_pin_first(drivers, model):
    sent = Printer(drivers['PRNT'], model).text(HANZI + b'\n')
    mirrored = bytes(int(f'{byte:08b}'[::-1], 2) for column in glyph()
                     for byte in column)
    assert mirrored in sent


def test_p1351_takes_six_dots_in_a_byte(drivers):
    sent = Printer(drivers['PRNT'], '1').text(HANZI + b'\n')
    bits = ''.join(f'{byte:08b}' for column in glyph() for byte in column)
    assert bytes(int(bits[i:i + 6], 2) for i in range(0, len(bits), 6)) in sent


def test_status_is_asked_once_per_command_while_the_printer_is_ready(drivers):
    printer = Printer(drivers['PRNT'])
    sent = printer.text(HANZI * 20 + b'\n')
    graphics = 20 * 24 * 3
    assert printer.calls.count(0) == len(sent) > graphics
    assert printer.calls.count(2) <= len(sent) - graphics


def test_an_error_in_the_graphics_waits_until_the_printer_is_ready(drivers):
    ready = Printer(drivers['PRNT']).text(HANZI * 4 + b'\n')
    state = {'printed': 0, 'waiting': 0}

    def status(function):
        if function == 0:
            assert not state['waiting'], 'printed to a printer that is not ready'
            state['printed'] += 1
            if state['printed'] % 50 == 0:
                state['waiting'] = 3
                return 0x08
        elif state['waiting']:
            state['waiting'] -= 1
            return 0x08 if state['waiting'] else 0x90
        return 0x90

    assert Printer(drivers['PRNT'], status=status).text(HANZI * 4 + b'\n') == ready
    assert state['printed'] == len(ready)


@pytest.mark.parametrize('escape,vector', [(b'', 0x7b), (b'\x1bIQ', 0x7a),
                                           (b'\x1bIU', 0x7c), (b'\x1bIX', 0x7d)])
def test_a_missing_font_does_not_break_the_stack(drivers, escape, vector):
    printer = Printer(drivers['PRNT'])
    printer.forget_font(vector)
    assert printer.text(escape + HANZI + b'A\n').endswith(b'\n')


@pytest.mark.parametrize('text', [HANZI * 5, b'\x1bID' + HANZI * 3,
                                  HANZI + b' ' * 30 + HANZI])
def test_page_printer_rows_are_the_transposed_columns(drivers, text):
    vertical = Printer(drivers['PRTH'], laser=1)
    vertical.text(text + b'\n')
    horizontal = Printer(drivers['PRTH'], laser=4)
    horizontal.text(text + b'\n')
    assert len(vertical.bands) == len(horizontal.bands) > 0
    for (_, width, columns), (_, rows_width, rows) in zip(
            vertical.bands, horizontal.bands):
        assert width == rows_width and any(columns) and any(rows)
        stride = width // 8
        for row in range(24):
            expected = [columns[x * 3 + row // 8] >> (7 - row % 8) & 1
                        for x in range(stride * 8)]
            line = rows[row * stride:(row + 1) * stride]
            assert [line[x // 8] >> (7 - x % 8) & 1
                    for x in range(stride * 8)] == expected
