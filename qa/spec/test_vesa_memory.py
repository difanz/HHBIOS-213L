"""Resident size: a mode keeps only the code and buffers that it uses."""
import shutil
import struct
import subprocess

import pytest

from qa.spec.dos import ROOT, run_dos
from qa.spec.test_vesa_api import Driver, vesa_driver
from qa.spec.test_vesa_lfb import linear_guest


def resident_bytes(path, name):
    """Size of the memory block that DOS lists under NAME."""
    blocks = [line.split() for line in path.read_text().splitlines()
              if line.startswith('MCB')]
    sizes = [int(block[4], 16) * 16 for block in blocks
             if bytes.fromhex(block[5]).split(b'\0')[0] == name]
    assert len(sizes) == 1, blocks
    return sizes[0]


@pytest.mark.unit
@pytest.mark.parametrize('limit', [25, 50])
def test_25_row_limit_rejects_taller_grids(vesa_driver, limit):
    calls = []

    def bios(machine):
        calls.append(machine.get('AX'))
        machine.put('AX', 0x014f)
    m = Driver(vesa_driver, bios)
    for name, value in dict(row_limit=limit, text_rows=25, font_width=10, scan_lines=400).items():
        m.write(name, struct.pack('<H', value))
    for name in ('banked_text', 'active', 'direct'):
        m.write(name, b'\1')
    m.run(AX=0x1112, BX=0)
    # A permitted grid looks for a surface that can hold it.
    assert (0x4f01 in calls) == (limit == 50)
    assert struct.unpack('<H', m.read('text_rows', 2))[0] == 25


@pytest.mark.dos
def test_each_mode_keeps_only_what_it_uses(dosbox_binary, linear_guest, tmp_path):
    for name in ('READ5.COM', 'VESA.COM'):
        shutil.copy2(linear_guest / name, tmp_path)
    for name in ('HZK16', 'HH20.FNT'):
        shutil.copy2(ROOT / 'fonts' / name, tmp_path)
    built = subprocess.run(['bash', 'tools/build-watcom-com.sh', 'qa/harness/memory.c',
                            str(tmp_path / 'MEMORY.COM')], cwd=ROOT, capture_output=True, text=True)
    assert built.returncode == 0, built.stdout + built.stderr
    cases = {'P': '/M:102', 'D': '/M:114', 'PS': '/M:102 /25', 'DS': '/M:114 /25'}
    commands = ['MEMORY BEFORE.TXT', ('VESA /R:50 /25 > BAD.TXT', 1)]
    for name, options in cases.items():
        commands += ['READ5', 'VESA ' + options, f'MEMORY {name}.TXT', 'MEMORY off']
    commands.append('MEMORY AFTER.TXT')
    files = run_dos(dosbox_binary, tmp_path, commands, timeout=110,
                    settings='\n' + (ROOT / 'qa/profiles/vesa-hd.conf').read_text())
    size = {name: resident_bytes(files[name + '.TXT'], b'VESA') for name in cases}
    assert size['P'] - size['PS'] == size['D'] - size['DS'] == 8192
    assert size['D'] - size['P'] == size['DS'] - size['PS'] > 5000
    assert size['PS'] < 47000
