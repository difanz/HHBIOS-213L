#!/usr/bin/env python3
"""Check the text encoding of every source file.

Uppercase .ASM/.INC: strict GB2312, CRLF, no NUL or ^Z.
Other sources: ASCII or UTF-8 with LF; text that the build converts for DOS
must also be representable in GB2312.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
CONTROL = re.compile(rb'[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]')
BARE_EOL = re.compile(rb'(?<!\r)\n|\r(?!\n)')


def line_of(data, offset):
    return data.count(b'\n', 0, offset) + 1


def check_common(data):
    if data and not data.endswith(b'\n'):
        yield line_of(data, len(data)), 'no newline at end of file'
    match = CONTROL.search(data)
    if match:
        yield line_of(data, match.start()), f'control byte {match[0][0]:02X}h'


def check_legacy(data):
    yield from check_common(data)
    match = BARE_EOL.search(data)
    if match:
        yield line_of(data, match.start()), 'line end is not CRLF'
    # Line by line, so one stray byte cannot shift the pairs that follow it.
    for number, line in enumerate(data.split(b'\n'), 1):
        try:
            line.decode('gb2312')
        except UnicodeDecodeError as error:
            yield number, f'not GB2312: byte {line[error.start]:02X}h'


def check_modern(data, for_dos):
    yield from check_common(data)
    if b'\r' in data:
        yield line_of(data, data.index(b'\r')), 'line end is not LF'
    try:
        data.decode('utf-8')
    except UnicodeDecodeError as error:
        yield line_of(data, error.start), 'not UTF-8'
        return
    if not for_dos:
        return
    for number, line in enumerate(data.split(b'\n'), 1):
        try:
            line.decode('utf-8').encode('gb2312')
        except UnicodeEncodeError:
            yield number, 'has a character outside GB2312'


def check_tree(root):
    sources = [p for p in (root / 'src').rglob('*') if p.is_file()]
    readme = root / 'docs/README.DOS'
    if readme.exists():
        sources.append(readme)
    for path in sorted(sources):
        data = path.read_bytes()
        if path.suffix in ('.ASM', '.INC'):
            problems = check_legacy(data)
        else:
            for_dos = path == readme or (path.parent.name == 'setup' and
                                         path.suffix in ('.c', '.h'))
            problems = check_modern(data, for_dos)
        for line, message in problems:
            yield f'{path.relative_to(root)}:{line}: {message}'


def main():
    root = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT
    problems = list(check_tree(root))
    print('\n'.join(problems), end='\n' if problems else '')
    return bool(problems)


if __name__ == '__main__':
    sys.exit(main())
