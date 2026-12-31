"""An interrupt must not fetch a glyph while the XMS driver is in use."""
import shutil
import struct
import subprocess

import pytest

from qa.spec.dos import ROOT, run_dos
from qa.spec.test_application import keyboard_config
from qa.spec.test_dos_display import guest_build
from qa.spec.test_vesa_api import Driver, vesa_driver
from qa.spec.test_vesa_deferred import Console

SITE = 0x50100          # 5000:0100, the XMS driver's entry point
UNHOOKED = b'\xeb\3\x90\x90\x90'


@pytest.mark.unit
def test_refresh_waits_until_the_xms_call_ends(vesa_driver):
    console = Console(vesa_driver)
    console.advance(3)
    console.refreshes = 0
    console.machine.uc.mem_write(0xb8000, b'\xd6\x07\xd0\x07')
    console.machine.write('xms_depth', b'\1')
    console.tick()
    console.sync()
    assert console.refreshes == 0
    console.machine.write('xms_depth', b'\0')
    console.tick()
    assert console.refreshes == 1


def hooked(image, kind=1, entry=UNHOOKED):
    m = Driver(image, lambda machine: None)
    m.uc.mem_write(SITE, entry)
    # The driver proper: return the depth that is visible while it runs.
    depth = 0x10000 + m.symbols['xms_depth']
    m.uc.mem_write(SITE+5, b'\xb8\0\x10\x8e\xd8\xa0' + struct.pack('<H', depth & 0xffff) + b'\xcb')
    m.write('font_kind', struct.pack('<H', kind))
    m.write('font_entry', struct.pack('<HH', 0x100, 0x5000))
    m.run('hook_xms')
    return m


def call_xms(m):
    """CALL FAR 5000:0100 from 4000:0000."""
    m.uc.mem_write(0x40000, b'\x9a' + struct.pack('<HH', 0x100, 0x5000) + b'\x90')
    for name, value in dict(CS=0x4000, SS=0x8000, SP=0xfe00, DS=0x1000, AX=0).items():
        m.put(name, value)
    m.uc.emu_start(0x40000, 0x40005, count=100)
    assert m.get('SP') == 0xfe00
    return m.get('AX') & 255


@pytest.mark.unit
def test_hook_counts_the_call_and_can_be_removed(vesa_driver):
    m = hooked(vesa_driver)
    assert m.uc.mem_read(SITE, 5) == b'\xea' + struct.pack('<HH', m.symbols['xms_hook'], 0x1000)
    assert m.read('xms_hook', 5) == UNHOOKED, 'the next program must be able to hook us'
    assert call_xms(m) == 1
    assert m.read('xms_depth') == b'\0'
    m.run('xms_unhook')
    assert not m.get('EFLAGS') & 1
    assert m.uc.mem_read(SITE, 5) == UNHOOKED
    assert call_xms(m) == 0
    m.run('xms_unhook')
    assert not m.get('EFLAGS') & 1, 'nothing left to remove'


@pytest.mark.unit
def test_hook_goes_behind_an_earlier_one(vesa_driver):
    m = hooked(vesa_driver, entry=b'\x90'*5)
    assert m.uc.mem_read(SITE, 5) == b'\x90'*5, 'unknown entry code stays intact'
    assert m.read('xms_site', 4) == bytes(4)
    m.uc.mem_write(SITE, b'\xea\0\2\0\x50')
    m.uc.mem_write(0x50200, UNHOOKED)
    m.run('hook_xms')
    assert m.uc.mem_read(SITE, 5) == b'\xea\0\2\0\x50'
    assert m.uc.mem_read(0x50200, 1) == b'\xea'
    assert m.read('xms_chain', 4) == struct.pack('<HH', 0x205, 0x5000)


@pytest.mark.unit
def test_later_hook_prevents_removal(vesa_driver):
    m = hooked(vesa_driver)
    m.write('xms_hook', b'\xea\0\0\0\x60')
    before = bytes(m.uc.mem_read(SITE, 5))
    m.run('xms_unhook')
    assert m.get('EFLAGS') & 1
    assert m.uc.mem_read(SITE, 5) == before


@pytest.mark.unit
def test_ems_font_leaves_the_xms_driver_alone(vesa_driver):
    assert hooked(vesa_driver, kind=2).uc.mem_read(SITE, 5) == UNHOOKED


def build_guest(guest_build, tmp_path):
    for path in guest_build.glob('*.COM'):
        shutil.copy2(path, tmp_path)
    for name in ('xmsentry', 'memory'):
        p = subprocess.run(['bash', 'tools/build-watcom-com.sh', f'qa/harness/{name}.c',
                            str(tmp_path/f'{name.upper()}.COM')], cwd=ROOT, capture_output=True, text=True)
        assert p.returncode == 0, p.stdout+p.stderr
    for name in ('HZK16', 'HH20.FNT'):
        shutil.copy2(ROOT/'fonts'/name, tmp_path)
    keyboard_config(tmp_path)


@pytest.mark.dos
@pytest.mark.parametrize('residency', ['', ' /N'], ids=['UMB', 'conventional'])
def test_dos_unload_restores_the_xms_driver(dosbox_binary, guest_build, tmp_path, residency):
    build_guest(guest_build, tmp_path)
    files = run_dos(dosbox_binary, tmp_path, [
        'MEMORY BEFORE.TXT', 'XMSENTRY BEFORE.BIN', 'READ5', 'CKBD', 'VESA'+residency,
        'XMSENTRY LOADED.BIN', 'MEMORY off', 'XMSENTRY FREE.BIN', 'MEMORY FREE.TXT'], timeout=40,
        settings='\n[dosbox]\nmachine=svga_s3\n')
    before, loaded, freed = (files[n+'.BIN'].read_bytes() for n in ('BEFORE', 'LOADED', 'FREE'))
    assert before[:5] == UNHOOKED
    assert loaded[0] == 0xea and loaded[5:] == before[5:]
    assert freed == before
