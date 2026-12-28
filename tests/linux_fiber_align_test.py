"""A new fiber's function starts with the stack the System V ABI promises (runtime/platform/linux.c plat_fiber_new).

Linux x86-64 only. The fiber code is compiled from linux.c as it is, between "struct PlatFiber {" and
plat_fiber_free, with a main that runs a fiber whose function checks its own frame. With rsp 8 below a 16-byte boundary
at entry, as the ABI has it, the frame pointer it pushes is 16-byte aligned; an aligned SSE store to a local (movaps)
then works. linux.c once laid the stack out 8 bytes off, and a plugin's override faulted on the first online call.

python tests/linux_fiber_align_test.py [--cc clang]
"""
import argparse
import os
import platform
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

MAIN = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
typedef struct PlatFiber PlatFiber;
PlatFiber *plat_fiber_self(void);
PlatFiber *plat_fiber_new(size_t stack, void (*fn)(void *arg), void *arg);
void plat_fiber_switch(PlatFiber *to);
#include "fibers.inc"

static PlatFiber *home;
static uintptr_t frame;
static volatile int stored;

__attribute__((noinline)) static void fiber_fn(void *arg) {
    frame = (uintptr_t)__builtin_frame_address(0);
    typedef float v4 __attribute__((vector_size(16)));
    volatile v4 local = {1, 2, 3, 4};   /* a 16-byte local: movaps when the frame is aligned as promised */
    stored = local[0] == 1;
    (void)arg;
    plat_fiber_switch(home);
}

int main(void) {
    home = plat_fiber_self();
    plat_fiber_switch(plat_fiber_new(1 << 20, fiber_fn, NULL));
    printf("frame %% 16 = %u, stored %d\n", (unsigned)(frame % 16), stored);
    return frame % 16 == 0 && stored ? 0 : 1;
}
'''


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--cc', default=os.environ.get('CC') or shutil.which('clang') or shutil.which('cc'))
    args = ap.parse_args()
    if sys.platform != 'linux' or platform.machine() not in ('x86_64', 'AMD64'):
        print('skipped: Linux x86-64 only')
        return 0
    text = (ROOT / 'runtime/platform/linux.c').read_text(encoding='utf-8')
    start, end = text.index('struct PlatFiber {'), text.index('void plat_fiber_free(')
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        (tmp / 'fibers.inc').write_text(text[start:end], encoding='utf-8')
        (tmp / 'main.c').write_text(MAIN, encoding='utf-8')
        exe = tmp / 'fiber-align'
        subprocess.run([args.cc, '-O2', '-fno-omit-frame-pointer', '-I', str(tmp), str(tmp / 'main.c'), '-o', str(exe)],
                       check=True)
        result = subprocess.run([str(exe)])
    print('ok' if result.returncode == 0 else 'FAILED: a new fiber starts with its stack misaligned')
    return result.returncode


if __name__ == '__main__':
    sys.exit(main())
