"""Scrolling by display start leaves the same picture as a full repaint."""
import os
import shutil
import subprocess

import pytest

from qa.spec.dos import ROOT, run_dos
from qa.spec.test_vesa_lfb import linear_guest

pytestmark = pytest.mark.dos

# JEMMEX.EXE (not in this repository) runs the same cases in V86 mode, where
# the linear map is out of reach and drawing goes through the 64 KiB window.
JEMMEX = os.environ.get('HHBIOS_JEMMEX')


@pytest.mark.parametrize('memory_manager', [
    'none', pytest.param('jemmex', marks=pytest.mark.skipif(
        not JEMMEX, reason='set HHBIOS_JEMMEX to JEMMEX.EXE'))])
@pytest.mark.parametrize('mode,limit', [
    ('102', ''), ('104', ''), ('114', ''), ('102', ' /25'), ('114', ' /25')])
def test_panned_picture_matches_a_repaint(dosbox_binary, linear_guest, tmp_path, mode, limit,
                                          memory_manager):
    for name in ('READ5.COM', 'VESA.COM'):
        shutil.copy2(linear_guest / name, tmp_path)
    for name in ('HZK16', 'HH20.FNT'):
        shutil.copy2(ROOT / 'fonts' / name, tmp_path)
    for source, output in (('panview.c', 'PANVIEW.COM'), ('memory.c', 'MEMORY.COM')):
        built = subprocess.run(['bash', 'tools/build-watcom-com.sh', 'qa/harness/' + source,
                                str(tmp_path / output)], cwd=ROOT, capture_output=True, text=True)
        assert built.returncode == 0, built.stdout + built.stderr
    settings = '\n' + (ROOT / 'qa/profiles/vesa-hd.conf').read_text()
    commands = ['PANVIEW B', 'READ5', f'VESA /M:{mode}{limit}', 'PANVIEW',
                'PANVIEW S MOVED.TXT', 'MEMORY off', 'PANVIEW S AFTER.TXT']
    if memory_manager == 'jemmex':
        shutil.copy2(JEMMEX, tmp_path / 'JEMMEX.EXE')
        settings = settings.replace('ems=true', 'ems=false\numb=false\nxms=false')
        commands.insert(0, 'JEMMEX LOAD')
    files = run_dos(dosbox_binary, tmp_path, commands, timeout=110, settings=settings)
    rows = [[int(value) for value in line.split()]
            for line in files['PAN.TXT'].read_text().splitlines()]
    assert len(rows) == 6
    starts = [row[0] for row in rows]
    assert all(starts[:5]), 'these steps must have moved the display start'
    if mode != '114':
        assert starts[5] < starts[4], 'the last step must have run out of video memory'
    for start, scanout, home, repaint, returned in rows:
        assert (scanout, home, repaint, returned) == (0, 0, 0, 0), rows
    assert int(files['MOVED.TXT'].read_text()) > 0
    assert int(files['AFTER.TXT'].read_text()) == 0, 'unloading must show line zero again'
