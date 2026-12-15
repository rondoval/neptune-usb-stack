"""The class framework's paths, and the class blocks a class compiles in.

A class names its blocks in its CMakeLists, `add_neptune_class(... BLOCKS task timer ...)`; the suite reads
them from there, so the build and the suite cannot disagree.
"""
import pathlib
import re

NEPTUNE = pathlib.Path(__file__).resolve().parents[2]
FRAMEWORK = NEPTUNE / 'neptune_class'
BLOCKS = FRAMEWORK / 'common'
INCLUDE = NEPTUNE / 'include'

# The blocks that run on the Amiga only: they call Exec or neptune.library, and no host build takes them
AMIGA_BLOCKS = {'clock', 'ep0_psd', 'iso', 'status_psd', 'task', 'timer'}

# add_neptune_class()'s keywords: a word that is one ends the BLOCKS list
KEYWORDS = {'GUI', 'AMIGALIB', 'BASETYPE', 'PRI', 'INCLUDE', 'SOURCES', 'BLOCKS', 'DEFINES', 'DEPS'}


def blocks(class_dir):
    """The names of the blocks the class in class_dir compiles in, as its CMakeLists gives them."""
    text = '\n'.join(line.split('#', 1)[0] for line in (class_dir / 'CMakeLists.txt').read_text().splitlines())
    call = re.search(r'add_neptune_class\((.*?)\)', text, re.S)
    names = []
    taking = False
    for word in call.group(1).split() if call else []:
        if word in KEYWORDS:
            taking = word == 'BLOCKS'
        elif taking:
            names.append(word)
    return names


def block_sources(class_dir, host=False):
    """The .c files of the class's blocks; with host, only those a host build takes."""
    return [BLOCKS / f'cls_{name}.c' for name in blocks(class_dir) if not (host and name in AMIGA_BLOCKS)]


def block_headers():
    """Every block header: a class may include any of them."""
    return sorted(BLOCKS.glob('*.h'))
