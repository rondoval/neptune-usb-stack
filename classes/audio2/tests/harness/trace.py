"""Traceability (test-strategy §11): what the suite must cover, and the tests that cover it.

The items: the architecture's rules (arch §2) and the rules kept from the old class, each by the label naming it
or by the design sections design §16.2 says it holds in; the device facts the design meets without a quirk
(design §13.3); every quirk bit (read from quirks/uac_quirks.h) and quirk table field; every command the binding
task serves and every transition of its state machines (read from the C tables); every attribute and control AHI
can ask of a mode (read from the AHI front end). A test covers an item when one of its covers() labels matches one
of the item's patterns. The device facts that need a quirk are the quirk table's, traced by its bits and fields.

    python3 harness/trace.py      # writes TRACEABILITY.md; exits 1 when an item has no test
"""
import ast
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from harness import build  # noqa: E402

OUTPUT = build.TESTS / 'TRACEABILITY.md'
SHOWN = 3                       # tests named per item; the rest counted

# arch §2's rules: the label naming each, or the design sections design §16.2 says it holds in
ARCH_RULES = {
    1: ('layers with one direction', [r'design §2\b', r'include layers']),
    2: ('version in two seams', [r'design §3\.1']),
    3: ('pure, immutable model', [r'design §3\.2', r'design §4\.3', r'design §6\.1', r'design §14\.3']),
    4: ('one owner per state', [r'design §9\.10', r'design §10\.3', r'design §12\.1 owners']),
    5: ('decide at open', [r'design §8\.1', r'design §9\.3', r'design §9\.4']),
    6: ('quirks are data', [r'design §13\.1', r'design §13\.2', r'design §14\.3']),
    7: ('facts checked where they enter', [r'design §4\.3', r'design §5\.2', r'design §9\.4']),
    8: ('teardown designed with setup', [r'design §8\.5', r'design §10\.4', r'pattern 8']),
    9: ('Half-Sync/Half-Async', [r'design §9\.10', r'design §9\.6', r'design §17\.1']),
    10: ('the binding task as Active Object', [r'design §10\.3', r'Active Object']),
    11: ('ports and adapters', [r'design §17\.1', r'design §2\b']),
}

# the rules kept from usbaudio.usbclass (arch §2), with design §16.2's sections
KEPT_RULES = [
    ('a mode\'s AHI entry goes before its object', [r'design §10\.4', r'design §11\.2']),
    ('registering reserves no bandwidth; close returns to zero', [r'design §8\.5 close', r'design §8\.5\b']),
    ('hooks neither block nor mix', [r'design §9\.1', r'design §9\.[3-6]']),
    ('there is always a clock', [r'always a clock', r'design §9\.9']),
    ('release waits for AHI', [r'release waits for AHI', r'design §10\.4']),
    ('no suspend while a stream runs', [r'no suspend while', r'design §10\.5']),
    ('levels in dB along the master cascade', [r'design §7\.3 output volume', r'design §12\.3', r'loopback levels']),
    ('outputs switch by branch mutes', [r'branch mutes', r'design §7\.3 outputs']),
    ('indices from AHI checked', [r'design §11\.4 index', r'kept rule 13']),
    ('graph walks acyclic and bounded', [r'acyclic and bounded', r'design §6\.1', r'graph walk']),
]

# design §13.3: the device facts met without a quirk
FACTS = [
    ('Flow 8: capture transfers in error push nominal counts', [r'Flow 8', r'design §9\.5 failed']),
    ('TEAC: re-select after a rate-family change, by the 2.0 order', [r'order of set-up', r'SET_INTERFACE pause']),
    ('MaxPacketsOnly ignored', [r'MaxPacketsOnly']),
    ('capture asks for the full payload', [r'design §8\.4 capture', r'capture request size']),
    ('an underrun never stops the transport', [r'underrun never stops', r'design §9\.3 underrun']),
    ('capture packets that end mid-frame', [r'mid-frame']),
    ('no stream set-up at bind (Focusrite, Sennheiser)', [r'Focusrite', r'no stream set-up at bind']),
    ('the NuForce IAD after the AudioControl interface', [r'NuForce']),
]

# the quirk table's fields, by the labels naming what they do; the counts go with their lists
QUIRK_FIELDS = {
    'uqe_Manufacturer': [r'design §13\.1', r'manufacturer'],
    'uqe_RateLimits': [r'rate-limit list', r'rate limits'],
    'uqe_ControlFixes': [r'\bUACX_', r'design §13\.2 control'],
    'uqe_StatusRemaps': [r'status remaps'],
    'uqe_Product': [r'design §13\.1'],
    'uqe_Bits': [r'UACQ_'],
    'uqe_SkipInterfaces': [r'interface skip'],
    'uqe_Vendor': [r'design §13\.1'],
    'uqe_RequestPause': [r'behaviour §3 pacing', r'request pause'],
    'uqe_InterfacePause': [r'SET_INTERFACE pause'],
    'uqe_PartnerEndpoint': [r'design §13\.2 implicit partner'],
    'uqe_PartnerInterface': [r'design §13\.2 implicit partner'],
}

# the binding task's commands, by the labels naming what serves them
COMMANDS = {
    'UACCMD_DUMP': [r'design §15\.[12]'],
    'UACCMD_OPEN': [r'design §8\.5 open', r'AllocAudio'],
    'UACCMD_START': [r'design §8\.5 start'],
    'UACCMD_STOP': [r'design §8\.5 stop', r'design §8\.5\b'],
    'UACCMD_CLOSE': [r'design §8\.5 close', r'FreeAudio'],
    'UACCMD_CTRL_LIST': [r'CTRL_LIST'],
    'UACCMD_CTRL_SET': [r'CTRL_SET'],
    'UACCMD_CTRL_WAIT': [r'CTRL_WAIT'],
    'UACCMD_STATUS': [r'design §14\.6 snapshot'],
    'UACCMD_WATCH': [r'design §14\.6 watching'],
    'UACCMD_CTRL_NAME': [r'design §14\.7 names'],
    'UACCMD_CTRL_BANDS': [r'design §14\.7 equalizer'],
}

# AHI's attributes and controls the front end answers, by more than their own name where a label groups them
AHI_GROUPS = {
    'AHIDB_Frequency': [r'design §11\.3 rates', r'design §11\.4 AHIDB_Frequencies'],
    'AHIDB_Input': [r'design §11\.4 input'],
    'AHIDB_Inputs': [r'design §11\.4 input'],
    'AHIDB_Output': [r'design §11\.4 inputs and outputs', r'design §11\.4 output'],
    'AHIDB_Outputs': [r'design §11\.4 inputs and outputs', r'design §11\.4 output'],
    'AHIDB_MaxRecordSamples': [r'design §11\.4 record block', r'AHIDB_MaxRecordSamples'],
    'AHIDB_MinMonitorVolume': [r'design §11\.4 levels'],
    'AHIDB_MaxMonitorVolume': [r'design §11\.4 levels'],
    'AHIC_OutputVolume': [r'design §11\.5 output volume', r'loopback levels'],
    'AHIC_InputGain': [r'design §11\.5 input gain', r'AHIC_InputGain'],
}


def labels():
    """Every covers() label in the suite: label -> [test], a test as 'file::function'."""
    found = {}
    for path in sorted(build.TESTS.rglob('test_*.py')):
        for node in ast.walk(ast.parse(path.read_text(encoding='utf-8'))):
            if not isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef)):
                continue
            for decorator in node.decorator_list:
                if isinstance(decorator, ast.Call) and getattr(decorator.func, 'attr', None) == 'covers':
                    for argument in decorator.args:
                        if isinstance(argument, ast.Constant) and isinstance(argument.value, str):
                            found.setdefault(argument.value, []).append(
                                f'{path.relative_to(build.TESTS)}::{node.name}')
    return found


def source(relative):
    return (build.CLASS / relative).read_text(encoding='latin-1')


def quirk_bits():
    return re.findall(r'#define (UACQ_\w+)\s+\(1UL << \d+\)', source('quirks/uac_quirks.h'))


def command_codes():
    return re.findall(r'\.ucr_Code = (UACCMD_\w+)', source('binding/uac_binding.c'))


def transitions():
    """Every row of the state machines: (machine, state, event, next)."""
    rows = []
    for relative in ('binding/uac_binding.c', 'stream/uac_stream.c', 'clock/uac_clock.c'):
        for machine, body in re.findall(r'const struct ClsTransition (\w+)\[\] =\s*\{(.*?)\};', source(relative),
                                        re.S):
            rows += [(machine, *row) for row in re.findall(r'\{ (\w+), (\w+), (\w+) \}', body)]
    return rows


def ahi_names():
    """The attributes and controls the AHI front end answers."""
    text = source('ahi/uac_ahi.c')
    attributes = sorted(set(re.findall(r'\b(AHIDB_\w+)\b', text)) - {'AHIDB_AudioID'})   # the key, read, not answered
    controls = sorted({name for name in re.findall(r'\b(AHIC_\w+)\b', text) if not name.endswith('_Query')})
    return attributes + controls


def items():
    """Every item to cover: (group, name, patterns)."""
    listed = [('arch rules', f'rule {number}: {name}', [rf'arch (§2 )?rule {number}\b', *patterns])
              for number, (name, patterns) in ARCH_RULES.items()]
    listed += [('kept rules', name, patterns) for name, patterns in KEPT_RULES]
    listed += [('device facts (design §13.3)', name, patterns) for name, patterns in FACTS]
    listed += [('quirk bits', name, [rf'\b{name}\b']) for name in quirk_bits()]
    listed += [('quirk fields', name, patterns) for name, patterns in QUIRK_FIELDS.items()]
    listed += [('commands', name, COMMANDS.get(name, [rf'\b{name}\b'])) for name in command_codes()]
    listed += [('state transitions', f'{machine}: {state} on {event} to {to}', [r'test-strategy §5 state machines'])
               for machine, state, event, to in transitions()]
    listed += [('AHI attributes and controls', name, [rf'\b{name}\b', *AHI_GROUPS.get(name, [])])
               for name in ahi_names()]
    return listed


def trace():
    """Each item with the tests covering it: [(group, name, [test])]."""
    found = labels()
    result = []
    for group, name, patterns in items():
        tests = sorted({test for label, covering in found.items() for test in covering
                        if any(re.search(pattern, label) for pattern in patterns)})
        result.append((group, name, tests))
    return result


def markdown(traced):
    """TRACEABILITY.md's text."""
    uncovered = [(group, name) for group, name, tests in traced if not tests]
    lines = ['# usbaudio2: traceability', '',
             'Written by `harness/trace.py` (test-strategy §11): every item the suite must cover, with the tests '
             'that cover it.', '', f'**Uncovered: {len(uncovered)}** of {len(traced)} items.', '']
    for group in dict.fromkeys(group for group, _, _ in traced):
        lines += [f'## {group}', '', '| Item | Tests |', '|---|---|']
        for _, name, tests in (row for row in traced if row[0] == group):
            shown = ', '.join(f'`{test}`' for test in tests[:SHOWN])
            more = f' and {len(tests) - SHOWN} more' if len(tests) > SHOWN else ''
            lines.append(f'| {name} | {shown + more if tests else "**none**"} |')
        lines.append('')
    return '\n'.join(lines)


def main():
    traced = trace()
    OUTPUT.write_text(markdown(traced), encoding='utf-8')
    uncovered = [f'{group}: {name}' for group, name, tests in traced if not tests]
    print('\n'.join(uncovered) if uncovered else f'all {len(traced)} items covered')
    sys.exit(1 if uncovered else 0)


if __name__ == '__main__':
    main()
