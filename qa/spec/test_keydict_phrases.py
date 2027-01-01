"""Run CKBD phrase scans, prompts, selection and edits through real XMS reads."""
import re
import struct

import pytest

from qa.spec.build import build_mixed, source_file
from qa.spec.test_keytable import SYMBOLS, Tables, phrase_fixture

pytestmark = pytest.mark.unit

PHRASE_SYMBOLS = tuple(dict.fromkeys((*SYMBOLS,
    'S_DICT_OPEN', 'Q_HANDLE', 'Q_SEG', 'Q_BASE', 'Q_CACHE', 'Q_PAGE', 'Q_SERIAL',
    'L_A634', 'S_A694', 'S_A980', 'AF9_A', 'D_BUF', 'A_BUF', 'D_2B98',
    'S_A85A', 'D_2BAD', 'D_2B9A', 'D_2BA5', 'D_2BB0', 'D_2BB1', 'D_9668', 'D_966D',
    'D_95D5', 'D_95D6', 'D_9597', 'D_9648', 'D_2BD2', 'D_2BB9')))


@pytest.fixture(scope='module', params=['8086', '386', '586'])
def phrase_binary(assembler, source_dir, tmp_path_factory, request):
    output = tmp_path_factory.mktemp('keydict-phrases')
    source = source_file(source_dir, 'CKBD.ASM').read_bytes()
    footer = b"DB 'HHPHRASE'\r\n" + b''.join(
        b'DW ' + name.encode() + b'\r\n' for name in PHRASE_SYMBOLS) + b'SEG_TAIL ENDS'
    source, count = re.subn(rb'SEG_TAIL\s+ENDS', lambda unused: footer, source)
    assert count == 1
    path = output / 'ckbd.asm'
    path.write_bytes(source)
    binary = build_mixed(path, output / 'CKBD.COM', source_dir, assembler, request.param)
    values = struct.unpack_from('<' + 'H' * len(PHRASE_SYMBOLS), binary,
                                binary.rindex(b'HHPHRASE') + 8)
    return binary, dict(zip(PHRASE_SYMBOLS, values))


class PhraseMachine(Tables):
    def __init__(self, binary, compact, indexed=False):
        payload, dictionary, _, self.queries, self.hanzi = phrase_fixture()
        super().__init__(binary, payload)
        self.output = bytearray()
        self.selected = {}
        self.cursor = 0
        self.beeps = 0
        self.basic_end = len(dictionary)
        self.capacity = self.basic_end + 2048
        struct.pack_into('<H', dictionary, 8, self.capacity)
        self.original = bytes(dictionary)
        self.word('D_PY', self.base)
        self.word('D_SPCZ', 0x4000)
        self.uc.mem_write(0x40000, bytes(dictionary) + bytes(2050))
        if indexed:
            self.call('S_PHRASE_OPEN')
            assert self.read('P_HANDLE') != b'\0\0'
        if compact:
            old_end = 0x4000 + self.capacity // 16 + 1
            self.call('S_DICT_OPEN', BP=old_end, DS=0x7000)
            assert self.read('Q_HANDLE') != b'\0\0'
            assert self.get('BP') < old_end
            assert self.get('DS') == 0x7000
            physical_end = int.from_bytes(self.read('Q_CACHE'), 'little') + 2048
            # Released conventional bytes must not masquerade as the old file.
            self.uc.mem_write(0x40000 + physical_end,
                              b'\xa5' * (self.capacity + 2 - physical_end))
        self.moves.clear()

    def interrupt(self, uc, number, unused):
        if number != 0x10:
            return super().interrupt(uc, number, unused)
        ax = self.get('AX')
        if ax >> 8 == 2:
            self.cursor = self.get('DX')
        elif ax >> 8 == 8:
            self.put('AX', 0x0700 | self.selected[self.cursor])
        elif ax == 0x0e07:
            self.beeps += 1
        elif ax == 0x1403:
            self.output.append(self.get('DX') & 255)
        elif ax == 0x1401:
            self.output.clear()
        else:
            assert ax in (0x1401, 0x1402, 0x1405), hex(ax)

    def search(self, keys):
        self.write('D_2CC1', keys)
        self.write('D_2BB9', b'\x08')
        self.word('D_9597', 0)
        self.write('D_2BD2', b'\0')
        self.write('D_9648', bytes(44))
        self.call('S_A9000', DX=0)
        return (self.read('D_9597'), self.read('D_2BD2', 1), self.read('D_9648', 44))

    def choose(self, index=0):
        self.call('L_A634', AX=index)
        count = self.read('D_95D5', 1)[0]
        assert self.read('D_95D6', 1)[0] == count
        return self.read('D_959D', count)

    def append(self, text):
        positions = [0x0400 + i for i in range(len(text))]
        self.selected = dict(zip(positions, text))
        self.write('D_BUF', struct.pack('<' + 'H' * len(positions), *positions))
        self.word('A_BUF', self.symbols['D_BUF'] + len(text) * 2)
        self.call('AF9_A', BX=0)


def phrase_keys(machine, *indices):
    codes = struct.unpack('<6768H', machine.payload)
    return bytes(96 + (codes[index] & 31) for index in indices)


@pytest.mark.parametrize('indexed', [False, True])
def test_compact_search_prompt_and_selection_match_conventional_dictionary(phrase_binary, indexed):
    direct = PhraseMachine(phrase_binary, False)
    compact = PhraseMachine(phrase_binary, True, indexed)
    extension = direct.hanzi(313) + direct.hanzi(211)
    for machine in (direct, compact):
        machine.append(extension)
    queries = [b'zzzz', b'~~~?', *direct.queries[:4],
               phrase_keys(direct, 310, 511, 912) + b'`',
               phrase_keys(direct, 220, 520, 820, 1120)]
    for keys in queries:
        expected = direct.search(keys)
        assert compact.search(keys) == expected, keys
        for machine in (direct, compact):
            machine.output.clear()
            machine.call('S_A694')
        assert compact.output == direct.output, keys
        for index in range(expected[1][0]):
            for machine in (direct, compact):
                machine.write('D_2BB9', b'\x08')
            assert compact.choose(index) == direct.choose(index), (keys, index)
        assert compact.read('T_FAULT', 1) == b'\0'
    handle = int.from_bytes(compact.read('Q_HANDLE'), 'little')
    assert any(move[1] == handle for move in compact.moves)


def test_phrase_scan_and_selection_without_any_xms_manager(phrase_binary):
    local = PhraseMachine(phrase_binary, False)
    compact = PhraseMachine(phrase_binary, True, True)
    local.word('T_HANDLE', 0)
    local.blocks.clear()
    local.allocated = False
    local.uc.mem_write(0x10000 + local.base, local.payload)
    for keys in local.queries[:4]:
        expected = local.search(keys)
        assert compact.search(keys) == expected
        for index in range(expected[1][0]):
            for machine in (local, compact):
                machine.write('D_2BB9', b'\x08')
            assert local.choose(index) == compact.choose(index)
    assert local.moves == []
    assert local.read('T_FAULT', 1) == b'\0'


def long_phrases(machine, count):
    """A dictionary of `count` three-character and `count` longer phrases."""
    data, three, longer = bytearray(16), [], []
    data += bytes(c & 127 for c in machine.hanzi(5)) + machine.hanzi(6)
    groups = len(data)
    for i in range(count):
        three.append((len(data), [(i * 37 + 9) % 6768, i * 101 % 6768, i % 3]))
        data += b''.join(map(machine.hanzi, three[-1][1]))
    # As in SPCZ.DAT, a masked Hanzi ends the last group.
    data[groups:groups + 2] = bytes(c & 127 for c in data[groups:groups + 2])
    multi = len(data)
    for i in range(count):
        longer.append((len(data), [i % 2, i * 53 % 6768, i % 5] +
                       [(i + j) % 7 for j in range(1 + i % 4)]))
        data += b''.join(map(machine.hanzi, longer[-1][1])) + b','
    struct.pack_into('<5H', data, 0, groups, multi, len(data), len(data),
                     len(data) + 64)
    data[15] = 255
    return data, three, longer


@pytest.mark.parametrize('indexed', [False, True])
def test_long_phrases_come_in_dictionary_order_including_the_first(
        phrase_binary, indexed):
    machine = PhraseMachine(phrase_binary, False)
    data, three, longer = long_phrases(machine, 700)
    machine.uc.mem_write(0x40000, bytes(data) + bytes(64))
    if indexed:
        machine.call('S_PHRASE_OPEN')
    for phrases, tail in ((three, 1), (longer, 0)):
        for number in (0, 1, 2, 7, 350, len(phrases) - 1):
            wanted = phrases[number][1]
            keys = phrase_keys(machine, *wanted[:3]) + (
                b'`' if tail else phrase_keys(machine, wanted[-1]))
            # A group's first record is stored masked; the search ignores it.
            expected = [(offset, len(phrase) * 2) for offset, phrase in phrases
                        if phrase_keys(machine, *phrase[:3]) == keys[:3] and
                        (tail or phrase_keys(machine, phrase[-1]) == keys[3:])]
            count, shown, words = machine.search(keys)
            assert int.from_bytes(count, 'little') == len(expected), (number, keys)
            assert shown[0]
            assert [struct.unpack_from('<HB', words, i * 4)
                    for i in range(shown[0])] == expected[:shown[0]]
            assert machine.read('T_BUSY', 1) == machine.read('T_FAULT', 1) == b'\0'


@pytest.mark.parametrize('reverse', [False, True])
@pytest.mark.parametrize('keys', [b'a', b'ab', b'abc', b'b', b'z'])
def test_coded_phrase_scan_finds_every_word_with_the_typed_prefix(
        phrase_binary, reverse, keys):
    machine = PhraseMachine(phrase_binary, False)
    words = [code + machine.hanzi(number) * (1 + number % 2) for number, code in
             enumerate((b'ab', b'b', b'abc', b'c', b'a', b'ab', b'ba', b'aab'))]
    lengths, text, segment = 0x100, 0x200, 0x5000
    machine.uc.mem_write(segment * 16 + lengths, bytes(map(len, words)))
    machine.uc.mem_write(segment * 16 + text, b''.join(words))
    last = len(words) - 1
    start = last if reverse else 0
    offsets = [text + sum(map(len, words[:i])) for i in range(len(words))]
    machine.word('D_2B98', segment)
    machine.word('D_2BAD', lengths + start)
    machine.word('D_2B9A', offsets[start])
    machine.write('D_2BA5', b'\xff' if reverse else b'\0')
    machine.write('D_2BB0', bytes([len(keys)]))
    machine.write('D_2BB1', keys.ljust(10, b'\0'))
    machine.write('D_2BB9', b'\0')
    machine.write('D_9668', b'\x50')
    machine.write('D_966D', b'\0')
    machine.write('D_9648', bytes(44))
    end = lengths - 1 if reverse else lengths + len(words)
    machine.call('S_A85A', DI=end, EFLAGS=0x602 if reverse else 0x202)
    order = reversed(range(len(words))) if reverse else range(len(words))
    expected = []
    for index in order:
        word = words[index]
        if word.startswith(keys):
            code = next(i for i, byte in enumerate(word) if byte > 0x7f)
            expected.append((offsets[index] + code, len(word) - code))
    found = machine.read('D_2BD2', 1)[0]
    table = machine.read('D_9648', 44)
    assert int.from_bytes(machine.read('D_9597'), 'little') == found == len(expected)
    assert [struct.unpack_from('<HB', table, i * 4) for i in range(found)] == expected


def test_an_indexed_search_moves_little_xms(phrase_binary):
    machine = PhraseMachine(phrase_binary, False)
    data, _, longer = long_phrases(machine, 700)
    machine.uc.mem_write(0x40000, bytes(data) + bytes(64))
    keys = phrase_keys(machine, *longer[699][1][:3], longer[699][1][-1])
    machine.moves.clear()
    linear = machine.search(keys)
    scanned = len(machine.moves)
    machine.call('S_PHRASE_OPEN')
    machine.moves.clear()
    assert machine.search(keys) == linear
    assert len(machine.moves) * 4 < scanned


@pytest.mark.parametrize('foreign', [False, True])
@pytest.mark.parametrize('repeat', [False, True])
def test_grouped_candidate_selection_keeps_offsets_and_repeated_words(
        phrase_binary, foreign, repeat):
    machine = PhraseMachine(phrase_binary, True)
    first, ignored, second = (machine.hanzi(index) for index in (17, 23, 91))
    data = bytes(code & 127 for code in first) + ignored + second
    segment = 0x5000 if foreign else 0x4000
    offset = 4094  # the first and selected words lie on different cache pages
    if foreign:
        machine.uc.mem_write(segment * 16 + offset, data)
    else:
        handle = int.from_bytes(machine.read('Q_HANDLE'), 'little')
        machine.blocks[handle][offset:offset + len(data)] = data
    machine.word('D_2B98', segment)
    machine.write('D_2BB9', bytes([8 | (0x80 if repeat else 0)]))
    machine.write('D_9648', struct.pack('<HBB', offset, 4, 2))
    expected = first * (2 if repeat else 1) + second * (2 if repeat else 1)
    assert machine.choose() == expected
    assert machine.read('T_FAULT', 1) == b'\0'


@pytest.mark.parametrize('foreign', [False, True])
def test_contiguous_candidate_copy_preserves_exact_bytes(phrase_binary, foreign):
    machine = PhraseMachine(phrase_binary, True)
    data = b'ASCII:' + machine.hanzi(17) + machine.hanzi(91)
    offset = 2047
    segment = 0x5000 if foreign else 0x4000
    if foreign:
        machine.uc.mem_write(segment * 16 + offset, data)
    else:
        handle = int.from_bytes(machine.read('Q_HANDLE'), 'little')
        machine.blocks[handle][offset:offset + len(data)] = data
    machine.word('D_2B98', segment)
    machine.write('D_2BB9', b'\0')
    machine.write('D_9648', struct.pack('<HBB', offset, len(data), 0))
    assert machine.choose() == data
    assert machine.read('T_FAULT', 1) == b'\0'


@pytest.mark.parametrize('compact', [False, True])
def test_alt_f9_appends_at_physical_tail_but_keeps_logical_header(phrase_binary, compact):
    machine = PhraseMachine(phrase_binary, compact)
    first, second = machine.hanzi(313) + machine.hanzi(211), machine.hanzi(514) * 3
    initial_blocks = {handle: bytes(data) for handle, data in machine.blocks.items()}
    for index, text in enumerate((first, second), 1):
        machine.append(text)
        assert machine.beeps == 0
        assert int.from_bytes(machine.read('Q_SERIAL'), 'little') == index
    expected = first + b',' + second + b',\0\0'
    physical = 16 if compact else machine.basic_end
    assert bytes(machine.uc.mem_read(0x40000 + physical, len(expected))) == expected
    assert int.from_bytes(machine.uc.mem_read(0x40006, 2), 'little') == (
        machine.basic_end + len(expected) - 2)
    assert int.from_bytes(machine.uc.mem_read(0x40004, 2), 'little') == machine.basic_end
    assert initial_blocks == {handle: bytes(data) for handle, data in machine.blocks.items()}
    # A full extension must leave header, bytes and generation unchanged.
    end = int.from_bytes(machine.uc.mem_read(0x40006, 2), 'little')
    machine.uc.mem_write(0x40008, struct.pack('<H', end + len(first)))
    before = bytes(machine.uc.mem_read(0x40000, machine.capacity + 2))
    machine.append(first)
    assert machine.beeps == 1
    assert machine.read('Q_SERIAL') == b'\x02\0'
    assert bytes(machine.uc.mem_read(0x40000, machine.capacity + 2)) == before


def test_alt_f9_respects_replacement_dictionary_segment(phrase_binary):
    machine = PhraseMachine(phrase_binary, True)
    owner_before = bytes(machine.uc.mem_read(0x40000, machine.capacity + 2))
    dictionary = machine.original + bytes(2050)
    machine.uc.mem_write(0x50000, dictionary)
    machine.word('D_SPCZ', 0x5000)  # the legacy AH=20h table-replacement interface
    text = machine.hanzi(313) + machine.hanzi(211)
    machine.append(text)
    assert machine.read('Q_SEG') == b'\0\x40'
    assert machine.beeps == 0
    assert machine.read('Q_SERIAL') == b'\1\0'
    assert bytes(machine.uc.mem_read(0x40000, len(owner_before))) == owner_before
    assert bytes(machine.uc.mem_read(0x50000 + machine.basic_end, len(text) + 3)) == (
        text + b',\0\0')
    assert int.from_bytes(machine.uc.mem_read(0x50006, 2), 'little') == (
        machine.basic_end + len(text) + 1)


@pytest.mark.parametrize('operation', ['scan', 'comma', 'select', 'prompt'])
def test_dictionary_read_failure_returns_without_publishing_partial_input(
        phrase_binary, operation):
    machine = PhraseMachine(phrase_binary, True)
    machine.failure = 'move'
    machine.word('D_2B98', 0x4000)
    machine.write('D_2BB9', b'\x08')
    machine.write('D_9648', struct.pack('<HBB', 2047, 6, 0))
    if operation == 'scan':
        machine.search(b'zzzz')
    elif operation == 'comma':
        machine.call('S_A980', DS=0x4000, SI=2047)
    elif operation == 'select':
        assert machine.choose() == b''
    else:
        machine.write('D_2BD2', b'\1')
        machine.word('D_9597', 1)
        machine.call('S_A694')
        assert not machine.output
    assert machine.read('T_FAULT', 1) == b'\1'
    assert machine.read('Q_PAGE') == b'\xff\xff'
