"""Deliberate production-code mutants. Surviving or invalid mutants fail.

Run from the repo root with the same Python/JWasm as the ordinary suite.
This is a small, reviewed fault model, not a percentage coverage claim.
"""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent
MUTANTS = [
    ('right-edge-read', 'frame.inc', b'cmp dl,79', b'cmp dl,80', 'screen_edges'),
    ('wrong-single-vertical', 'ZJXP.INC', b'D_ZBF\t\tDB\t01000100B', b'D_ZBF\t\tDB\t10001000B', 'frame_stroke_properties'),
    ('skip-dirty-row', 'ZJXP.INC', b'CALL\tS_XRROW', b'NOP', 'partial_update'),
    ('allow-ff-dbcs', 'ZJXP.INC', b'CMP\tBYTE PTR DS:[SI],0FEH', b'CMP\tBYTE PTR DS:[SI],0FFH', 'invalid_dbcs'),
    ('backspace-two-columns', 'AH0E.INC', b'DEC\tDL', b'SUB\tDL,2', 'teletype_backspace'),
    ('eager-companion-key', 'KEYEDIT.INC', b'MOV D_ESTATE,1',
     b'MOV D_ESTATE,2', 'no_extra_key_for_other_application_updates'),
    ('inconsistent-peek-key', 'KEYEDIT.INC', b'CALL S_EPEEK', b'NOP', 'trail_delete_has_same_value'),
    ('discard-preupdate-poll', 'KEYEDIT.INC', b'JC EV_DONE', b'JC EV_CANCEL',
     'peek_before_application_update'),
    ('wrong-ems-page', 'READ4.ASM', b'MOV\tCL,9', b'MOV\tCL,8',
     'ems_glyph_page_and_row_boundaries'),
    ('oversized-ems-glyph-copy', 'READ4.ASM', b'MOV\tCX,10H', b'MOV\tCX,20H',
     'ems_glyph_page_and_row_boundaries'),
    ('premature-pinyin-initial', 'pinyin.c', b'length > 2 &&', b'length >= 2 &&',
     'query_and_phrase_spelling'),
    ('pinyin-clobbers-ax', 'pinyin.inc', b'ss:[bp+14],ax', b'ss:[bp+16],ax',
     'query_and_phrase_spelling'),
    ('ignore-printer-status', 'PRNT.ASM', b'CS:D_0207+1,29H', b'CS:D_0207+1,0',
     'error_in_the_graphics'),
    ('wrong-transposed-bit', 'PRTH.ASM', b'RCL\tR,1', b'ROR\tR,1', 'transposed_columns'),
    ('skip-first-long-phrase', 'CKBD.ASM', b'MOV\tSI,DS:[2]\t', b'CMP\tSI,DS:[2]\t',
     'long_phrases_come'),
    ('skip-empty-glyph-byte', 'bitmap.c', b'output += step * (int)count;', b';',
     'bitmap_font'),
    ('merge-unlike-attributes', 'cga_text.c',
     b'CgaAttribute[index + count] == attribute', b'attribute == attribute',
     'moving_the_window'),
    ('leave-uncovered-rows-blank', 'cga_text.c', b'if (redraw)', b'if (0)',
     'random_console_work'),
    ('reuse-other-font-sector', 'READ0.ASM', b'CMP\tBX,D_LIST', b'CMP\tBX,BX',
     'keeps_the_fonts_apart'),
    ('unfilled-outline', 'READSL.ASM', b'CMP\tBP,1\t', b'CMP\tBP,9\t', 'vector_outline'),
]


def main():
    base = ROOT / 'qa/out/mutations'
    base.mkdir(parents=True, exist_ok=True)
    results = []
    for name, file, old, new, selection in MUTANTS:
        directory = Path(tempfile.mkdtemp(prefix=name+'-', dir=base))
        source = directory / 'src'
        shutil.copytree(ROOT / 'src', source)
        matches = list(source.rglob(file))
        assert len(matches) == 1, (file, matches)
        path, = matches
        raw = path.read_bytes()
        assert old in raw, f'mutant no longer applies: {name}'
        path.write_bytes(raw.replace(old, new))
        result = subprocess.run([sys.executable, '-m', 'pytest', '-m', 'unit', '-k', selection,
                                 '--source-dir', str(source), '-q', '--tb=short',
                                 '--basetemp', str(directory / 'work'),
                                 '--junitxml', str(directory / 'results.xml')],
                                cwd=ROOT, capture_output=True, text=True)
        (directory / 'pytest.log').write_text(result.stdout + result.stderr)
        # pytest 1 alone also includes setup errors. Require actual test failures
        # and no errors, so a mutant that merely does not assemble is not killed.
        import xml.etree.ElementTree as ET
        report = directory / 'results.xml'
        suite = ET.parse(report).getroot().find('testsuite') if report.is_file() else None
        killed = (suite is not None and result.returncode == 1 and int(suite.get('failures', 0)) > 0
                  and int(suite.get('errors', 0)) == 0)
        results.append({'name': name, 'killed': killed, 'artifacts': str(directory)})
        print(('KILLED' if killed else 'SURVIVED/INVALID'), name, flush=True)
    (base / 'results.json').write_text(json.dumps(results, indent=2) + '\n')
    return 0 if all(result['killed'] for result in results) else 1


if __name__ == '__main__':
    raise SystemExit(main())
