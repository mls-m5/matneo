#!/usr/bin/env python3
"""Compatibility sweep of the stock SmartApplets (docs/compatibility.md).

Runs every scenario below with matneo-check, in parallel, and writes to OUT:
NAME.png (the screen at the end), NAME.log (the whole output) and results.md
(one row per scenario: exit code, unmapped accesses, unknown registers).

    python3 tools/compat_sweep.py --check build/matneo-check --dump DIR --out build/compat

Key scripts: "seq:T:KEY,KEY*3,..." presses the keys 0.4 s apart from T on;
everything else is passed to matneo-check as is.
"""
import argparse
import concurrent.futures
import os
import re
import subprocess
import sys

BOOT = ['--press', '2:Y', '--press', '3:Enter']  # battery question, then AlphaWord
MENU = BOOT + ['--press', '11:Applets']  # the SmartApplets menu
CP = MENU + ['seq:12:Down*4,Enter']  # Control Panel
KAZ_STUDENT = MENU + ['seq:12:Down,Enter', 'seq:15:Down*2,Enter', '--type', '18:ann', '--press', '19.5:Enter',
                      '--type', '20.5:lee', '--press', '22:Enter', '--type', '23:abcd', '--press', '24.5:Enter',
                      '--type', '25.5:abcd', '--press', '27:Enter']
KAZ_LESSON = KAZ_STUDENT + ['seq:31:Down*3,Enter', '--type', '33.5:abcd', '--press', '35:Enter', '--press', '39:Enter',
                            '--press', '42:Enter']


def extra(name):
    """An extra applet from NEO Manager's folder, opened as the 6th menu entry."""
    return ['--applet', '{dump}/neo-manager-files-uk/applets/' + name] + MENU + ['seq:12:Down*5', '--press', '15:Enter']


# (name, seconds, arguments)
SCENARIOS = [
    ('aw_spell', 22, BOOT + ['--type', '12:I like teh cat', '--press', '17:F10']),
    ('aw_spell_fix', 26, BOOT + ['--type', '12:I like teh cat', '--press', '17:F10', 'seq:19:Down,Right*3,Enter']),
    ('aw_word_check', 18, BOOT + ['--type', '12:teh', '--press', '14:Left', '--hold', '15:0.4:Command',
                                  '--press', '15.1:F10']),
    ('aw_file_check', 18, BOOT + ['--type', '12:big', '--press', '14:Left', '--hold', '15:0.4:Option',
                                  '--press', '15.1:F10']),
    ('aw_thesaurus', 32, BOOT + ['--type', '12:big', '--press', '14:Left', '--hold', '15:0.4:Ctrl', '--press',
                                 '15.1:T', '--press', '20:Enter', '--press', '26:Enter']),
    ('aw_print', 20, BOOT + ['--type', '12:hello', '--press', '15:F9']),
    ('menu', 14, MENU),
    ('calc_help', 15, MENU + ['seq:12:Down*2,Enter']),
    ('calc_12x34', 24, MENU + ['seq:12:Down*2,Enter', '--press', '15:Esc', '--type', '16:12', '--hold',
                               '17:0.4:Left Shift', '--press', '17.1:8', '--type', '18:34', '--press', '19.5:Enter']),
    ('kaz_student', 31, KAZ_STUDENT),
    ('kaz_lesson', 45, KAZ_LESSON),
    ('beamer', 16, MENU + ['seq:12:Down*3,Enter']),
    ('beamer_settings', 20, MENU + ['seq:12:Down*3,Enter', 'seq:16:Down*2,Enter']),
    ('cp_menu', 16, CP),
    ('cp_contrast', 26, CP + ['seq:15:Down*5', '--press', '19:Enter', 'seq:21:Up*4']),
    ('cp_font_small', 34, CP + ['seq:15:Down*2', '--press', '19:Enter', 'seq:21:Down,Enter', '--press', '25:Esc',
                                'seq:26:Up*4,Enter', '--type', '30:hello small font']),
    ('cp_font_xl', 34, CP + ['seq:15:Down*2', '--press', '19:Enter', 'seq:21:Down*5,Enter', '--press', '25:Esc',
                             'seq:26:Up*4,Enter', '--type', '30:hello']),
    ('x_accelerated_reader', 20, extra('acceleratedreader_uk.os3kapp')),
    ('x_responder', 20, extra('responder.os3kapp')),
    ('x_keywords', 20, extra('keywordswireless_uk.os3kapp')),
    ('x_keywords_add_pupil', 26, extra('keywordswireless_uk.os3kapp') + ['--press', '18:Down', '--press', '20:Enter']),
    ('x_keywords_teacher', 26, extra('keywordswireless_uk.os3kapp') + ['--press', '20:Enter']),
    ('x_mathsfacts', 34, extra('mathsfactsofflineuk.os3kapp') + ['--press', '17:Enter', '--press', '20:Enter',
                                                                 '--press', '23:Enter', '--press', '26:Enter',
                                                                 '--press', '29:Enter']),
]
# Control Panel: each of its ten options.
SCENARIOS += [('cp_option%d' % n, 22, CP + (['seq:15:Down*%d' % n] if n else []) + ['--press', '19:Enter'])
              for n in range(10)]
# Hidden applets (flag $01): installed, they only get INIT; AlphaWord still works.
SCENARIOS += [('x_hidden_' + name.split('.')[0], 16,
               ['--applet', '{dump}/neo-manager-files-uk/applets/' + name, '--messages'] + BOOT +
               ['--type', '12:teh', '--press', '14:F10'])
              for name in ('text2speechupdate_uk.os3kapp', 'wirelessfiletransfer.os3kapp', 'wirelessupdate.os3kapp')]


def expand(args, dump):
    out = []
    for arg in args:
        arg = arg.replace('{dump}', dump)
        if arg.startswith('seq:'):
            _, start, keys = arg.split(':', 2)
            t = float(start)
            for key in keys.split(','):
                count = 1
                if '*' in key:
                    key, count = key.rsplit('*', 1)
                    count = int(count)
                for _ in range(count):
                    out += ['--press', '%.2f:%s' % (t, key)]
                    t += 0.4
        else:
            out.append(arg)
    return out


def run(check, dump, out, scenario):
    name, seconds, args = scenario
    command = [check, '--dump', dump, '--seconds', str(seconds), '--log', '200',
               '--screen', os.path.join(out, name + '.png')] + expand(args, dump)
    result = subprocess.run(command, capture_output=True, text=True, timeout=900)
    text = result.stdout + result.stderr
    with open(os.path.join(out, name + '.log'), 'w') as log:
        log.write(' '.join(command) + '\n' + text)
    unmapped = len(re.findall(r'unmapped \$', text))
    unknown = len(re.findall(r'unknown register', text))
    return name, result.returncode, unmapped, unknown


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--check', default='build/matneo-check')
    parser.add_argument('--dump', required=True, help='the alphasmart-neo-backup directory')
    parser.add_argument('--out', default='build/compat')
    parser.add_argument('--jobs', type=int, default=os.cpu_count())
    parser.add_argument('names', nargs='*', help='only these scenarios')
    options = parser.parse_args()
    os.makedirs(options.out, exist_ok=True)
    chosen = [s for s in SCENARIOS if not options.names or s[0] in options.names]
    with concurrent.futures.ThreadPoolExecutor(options.jobs) as pool:
        results = list(pool.map(lambda s: run(options.check, options.dump, options.out, s), chosen))
    lines = ['| Scenario | Exit | Unmapped | Unknown registers |', '|---|---|---|---|']
    lines += ['| %s | %d | %d | %d |' % r for r in results]
    with open(os.path.join(options.out, 'results.md'), 'w') as file:
        file.write('\n'.join(lines) + '\n')
    print('\n'.join(lines))
    return 0 if all(r[1] == 0 for r in results) else 1


if __name__ == '__main__':
    sys.exit(main())
