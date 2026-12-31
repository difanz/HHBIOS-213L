"""The encoding check must accept the tree and catch each way to damage it."""
import importlib.util
from pathlib import Path

import pytest

pytestmark = pytest.mark.unit
ROOT = Path(__file__).resolve().parents[2]
_spec = importlib.util.spec_from_file_location('check_encoding', ROOT/'tools/check-encoding.py')
check_encoding = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(check_encoding)


def test_tree_is_clean():
    assert list(check_encoding.check_tree(ROOT)) == []


@pytest.mark.parametrize('name, data, line', [
    ('common/A.INC', '; 汉字\r\n; 汉字\r\n'.encode('utf-8'), 1),
    ('common/A.INC', b'\r\n; \xba\xba\xd7\r\n', 2),       # half a character
    ('common/A.INC', b"\r\n;'\xb3'\r\n", 2),              # raw CP437 frame
    ('common/A.INC', '; 镕\r\n'.encode('gbk'), 1),        # GBK only, no glyph
    ('common/A.INC', b'\tRET\r\n\tNOP\n', 2),
    ('common/A.INC', b'\tRET\r\n\x1a', 2),
    ('common/A.INC', b'\tRET\r\n\0CLD\r\n', 2),
    ('setup/a.c', '/* 汉字 */\n'.encode('gb2312'), 1),
    ('setup/a.c', 'char s[] = "\n镕";\n'.encode(), 2),
    ('video/a.c', b'int a;\r\n', 1),
])
def test_damage_is_reported(tmp_path, name, data, line):
    path = tmp_path/'src'/name
    path.parent.mkdir(parents=True)
    path.write_bytes(data)
    problems = list(check_encoding.check_tree(tmp_path))
    assert problems and all(p.startswith(f'src/{name}:') for p in problems)
    assert any(p.startswith(f'src/{name}:{line}:') for p in problems)
