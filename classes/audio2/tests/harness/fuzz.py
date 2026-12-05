"""Deterministic mutations of descriptor sets (test-strategy §6): bit flips, truncations and length edits."""
import re


def image(text):
    """A set text's descriptor bytes, in order."""
    return bytes(int(b, 16) for line in text.splitlines() if line.startswith('d ') for b in line[2:].split())


# status messages a decoder seed carries after its image: a control's CUR, a clock's RANGE, an interface's
# alternate, a vendor message, a short one
SEED_MESSAGES = bytes([0, 1, 0, 2, 0, 10, 0, 2, 0, 1, 0, 41, 0, 1, 0, 1, 1, 0, 1, 1, 0, 2, 0, 10, 0, 1, 0])


def seed(target, text):
    """A libFuzzer target's seed from a set: the image (1 and 6, the parsers), the text (2 to 4), or for the
    status decoders (5 and 7) the image's 16-bit length, the image and a few messages."""
    data = image(text)
    if target in (1, 6):
        return data
    if target in (5, 7):
        return len(data).to_bytes(2, 'little') + data + SEED_MESSAGES
    return text.encode('latin-1')


def with_image(text, data):
    """The set text with its descriptors replaced by @data, as one line."""
    head = [line for line in text.splitlines() if line.startswith(('uacset', 'device', 's ', 'r '))]
    body = ['d ' + ' '.join(f'{b:02x}' for b in data)] if data else []
    return '\n'.join(head[:2] + body + head[2:] + ['end']) + '\n'


def descriptor_offsets(data):
    """Offsets of the descriptors in an image, as far as their lengths carry."""
    offset = 0
    while offset + 1 < len(data) and data[offset] >= 2:
        yield offset
        offset += data[offset]


def mutations(data, stride=1):
    """(name, mutated image) for every mutation of the image."""
    for bit in range(0, len(data) * 8, stride):
        flipped = bytearray(data)
        flipped[bit // 8] ^= 1 << (bit % 8)
        yield f'flip {bit}', bytes(flipped)
    for length in range(0, len(data), max(1, stride // 8)):
        yield f'cut {length}', data[:length]
    for offset in descriptor_offsets(data):
        for value in (0, 1, 2, data[offset] - 1, data[offset] + 1, 255):
            edited = bytearray(data)
            edited[offset] = value & 0xff
            yield f'length {offset}={value & 0xff}', bytes(edited)


def text_mutations(text, stride=1):
    """(name, mutated text) for truncations and character edits of a set text."""
    for length in range(0, len(text), stride):
        yield f'cut {length}', text[:length]
    for position in range(0, len(text), stride):
        for replacement in ('', ' ', 'x', '\n', '!', '0', 'ff'):
            yield f'edit {position}={replacement!r}', text[:position] + replacement + text[position + 1:]


def count_lines(dump, section):
    """How many item lines a dump section has."""
    match = re.search(rf'^{section}\n((?:  .*\n)*)', dump, re.M)
    return len(match.group(1).splitlines()) if match else 0
