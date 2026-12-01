"""Waits for a MoonX360 crash or hang on the console and dumps thread contexts.

    python xdk/scripts/crash_watch_xbdm.py --map path/to/MoonX360.map [--out crash.txt]

Read-only: issues XBDM queries (execution state, threads, isstopped,
getcontext, modules), never uploads, deletes or launches anything. Run it,
reproduce the problem with the controller, and it records:
- each title change and execution-state change with a timestamp;
- when the title stops (exception), every thread's stop reason and its
  IAR/LR/R1 translated to the nearest symbol of the given linker map;
- when the title keeps running but stops changing (hang), the same contexts
  after --hang-seconds.
"""
import argparse
import bisect
import datetime
import re
import sys
import time

from xbox_snapshot_xbdm import command


def load_map(path):
    """Rva+base addresses and names from an MSVC /MAP file."""
    syms = []
    pat = re.compile(r'^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{8})\s+(\S.*)$')
    for line in open(path, encoding='latin1'):
        m = pat.match(line)
        if m:
            addr = int(m.group(2), 16)
            if addr:
                syms.append((addr, m.group(1), m.group(3).strip()))
    syms.sort()
    return syms


def symbol(syms, addr):
    keys = [s[0] for s in syms]
    i = bisect.bisect_right(keys, addr) - 1
    if i < 0:
        return '?'
    a, name, obj = syms[i]
    return f'{name}+0x{addr - a:x} ({obj})'


def stamp():
    return datetime.datetime.now().strftime('%H:%M:%S.%f')[:-3]


def safe(cmd, multiline=False):
    try:
        return command(CONSOLE, cmd, multiline=multiline)
    except Exception as e:  # console busy or rebooting
        return f'ERR {e}'


def dump(syms, out, why):
    out(f'--- {stamp()} dump ({why})')
    threads = safe('threads', True)
    if isinstance(threads, str):
        out(threads)
        return
    for t in threads:
        tid = t.split()[0]
        stopped = safe(f'isstopped thread={tid}')
        ctx = safe(f'getcontext thread={tid} control int', True)
        regs = {}
        for line in (ctx if isinstance(ctx, list) else [ctx]):
            for k, v in re.findall(r'(\w+)=0x([0-9a-fA-F]+)', str(line)):
                regs[k.lower()] = int(v, 16)
        out(f'thread {tid}: {stopped}')
        out(f'  ctx {ctx}')
        for k in ('iar', 'lr', 'ctr'):
            if k in regs:
                out(f'  {k}=0x{regs[k]:08x} {symbol(syms, regs[k]) if syms else ""}')
        if 'gpr1' in regs or 'r1' in regs:
            out(f'  r1=0x{regs.get("gpr1", regs.get("r1")):08x}')


def main():
    global CONSOLE
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--console', default='192.168.15.10')
    p.add_argument('--map', required=True)
    p.add_argument('--out', default='crash-watch.txt')
    p.add_argument('--hang-seconds', type=float, default=0, help='also dump if a title runs this long (0: off)')
    a = p.parse_args()
    CONSOLE = a.console
    syms = load_map(a.map)
    log = open(a.out, 'a', encoding='utf-8')

    def out(s):
        print(s, flush=True)
        log.write(s + '\n')
        log.flush()

    out(f'=== {stamp()} watching {CONSOLE}, {len(syms)} map symbols')
    last = None
    since = time.time()
    dumped = False
    while True:
        title = safe('xbeinfo running', True)
        name = next((l for l in title if 'name=' in str(l).lower()), str(title)) if isinstance(title, list) else title
        state = safe('getexecstate')
        cur = (str(name), state)
        if cur != last:
            out(f'{stamp()} {cur[0]} | {state}')
            last, since, dumped = cur, time.time(), False
        if not dumped and 'stop' in state.lower() and 'start' not in state.lower():
            dump(syms, out, state)
            dumped = True
        if not dumped and a.hang_seconds and time.time() - since > a.hang_seconds:
            dump(syms, out, f'no state change for {a.hang_seconds}s')
            dumped = True
        time.sleep(0.5)


if __name__ == '__main__':
    main()
