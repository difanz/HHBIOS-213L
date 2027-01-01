"""PRNT.COM and PRTH.COM under Unicorn: feed INT 17h text, collect the output."""
import struct
import subprocess

from unicorn import UC_ARCH_X86, UC_HOOK_INTR, UC_MODE_16, Uc
import unicorn.x86_const as x86

BASE = 0x10000
FONTS = {0x7a: 16, 0x7b: 24, 0x7c: 32, 0x7d: 40}


def assemble(driver, source_dir, output):
    includes = [f'-I{path}' for path in [source_dir, *source_dir.rglob('*')]
                if path.is_dir()]
    binary = output / f'{driver}.COM'
    result = subprocess.run(
        ['jwasm', '-q', '-Zm', '-bin', *includes, f'-Fo{binary}',
         str(source_dir / 'printer' / f'{driver}.ASM')], capture_output=True)
    assert result.returncode == 0, result.stdout + result.stderr
    return binary.read_bytes()


def font_byte(code, column, row):
    return (code * 7 + column * 13 + row * 29) & 255


class Printer:
    """One installed driver. `status(function)` answers each BIOS call."""

    def __init__(self, binary, model='5', status=lambda function: 0x90, laser=1):
        self.status, self.laser = status, laser
        self.sent, self.calls, self.bands = bytearray(), [], []
        self.installed = False
        uc = self.uc = Uc(UC_ARCH_X86, UC_MODE_16)
        uc.mem_map(0, 0x110000)
        for number in range(256):
            uc.mem_write(0xf0000 + number * 4, b'\xcd\xfe\xcf\x90')
            uc.mem_write(number * 4, struct.pack('<HH', number * 4, 0xf000))
        uc.mem_write(BASE + 0x100, binary)
        uc.mem_write(BASE + 0x80, b'\x02 ' + model.encode() + b'\r')
        uc.mem_write(BASE + 0x2c, b'\0\x20')
        uc.hook_add(UC_HOOK_INTR, self._interrupt)
        self._set(CS=0x1000, DS=0x1000, ES=0x1000, SS=0x9000, SP=0xff00,
                  EFLAGS=0x202)
        uc.emu_start(BASE + 0x100, 0xfffff, count=2_000_000)
        assert self.installed

    def _get(self, name):
        return self.uc.reg_read(getattr(x86, 'UC_X86_REG_' + name))

    def _set(self, **values):
        for name, value in values.items():
            self.uc.reg_write(getattr(x86, 'UC_X86_REG_' + name), value)

    def _interrupt(self, uc, number, unused):
        if number == 0xfe:
            number = (self._get('CS') * 16 + self._get('IP') - 0xf0000) // 4
        ax, dx = self._get('AX'), self._get('DX')
        function = ax >> 8
        if number == 0x21:
            if function == 0x35:
                offset, segment = struct.unpack(
                    '<HH', uc.mem_read((ax & 255) * 4, 4))
                self._set(BX=offset, ES=segment)
            elif function == 0x25:
                uc.mem_write((ax & 255) * 4, struct.pack('<HH', dx, self._get('DS')))
            elif function == 0x31:
                self.installed = True
                uc.emu_stop()
            elif function == 0x48:
                # Fail the upper memory request through the stacked flags.
                flags = self._get('SS') * 16 + self._get('SP') + 4
                uc.mem_write(flags, bytes([uc.mem_read(flags, 1)[0] | 1]))
                self._set(AX=8, BX=0)
        elif number == 0x27:
            self.installed = True
            uc.emu_stop()
        elif number == 0x17 and function != 0xff:
            self.calls.append(function)
            if function == 0:
                self.sent.append(ax & 255)
            self._set(AX=(ax & 255) | self.status(function) << 8)
        elif number in FONTS:
            width = FONTS[number] if dx >> 8 else FONTS[number] // 2
            uc.mem_write(0x50000, bytes(font_byte(dx, i // 3, i % 3)
                                        for i in range(width * 3)))
            self._set(DS=0x5000, SI=0, CX=width)
        elif number == 0x7e:  # the scalable fonts of a page printer
            uc.mem_write(0x50000, bytes(font_byte(dx, i // 3, i % 3)
                                        for i in range(800)))
            self._set(DX=0x5000, BX=0, AX=ax & 255)
        elif number == 0x60:
            self._page_printer(uc, function, dx)

    def _page_printer(self, uc, function, dx):
        if function == 3:
            uc.mem_write(0x60000, struct.pack(
                '<8H', 0, 1000, 0, self.laser, 300, 0, 0x0303, 3000))
            self._set(ES=0x6000, DI=0)
        elif function == 0 and self._get('BX') >> 8:
            self.bands.append((self._get('AX') & 255, self._get('CX'), bytes(
                uc.mem_read(BASE + dx, self._get('CX') * 3))))

    def forget_font(self, vector):
        self.uc.mem_write(vector * 4, bytes(4))

    def text(self, data):
        offset, segment = struct.unpack('<HH', self.uc.mem_read(0x17 * 4, 4))
        for byte in data:
            self._set(AX=byte, DX=0, CS=segment, IP=offset, SS=0x9000,
                      SP=0xff00 - 6, DS=0x3000, ES=0x3000)
            self.uc.mem_write(0x9ff00 - 6,
                              struct.pack('<HHH', 0xff00, 0x9000, 0x202))
            self.uc.emu_start(segment * 16 + offset, 0x9ff00, count=20_000_000)
            assert self._get('SP') == 0xff00, 'stack is not balanced'
        return bytes(self.sent)
