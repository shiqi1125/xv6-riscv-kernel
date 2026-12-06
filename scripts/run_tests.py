#!/usr/bin/env python3
"""Boot xv6 in QEMU and run the stress test suites from the shell.

Usage: scripts/run_tests.py [suite ...] [--cpus N] [--timeout SECONDS]

Each suite prints "ALL n TESTS PASSED" when it succeeds. The script
exits non-zero if any suite fails, the kernel panics, or a suite
does not finish within the timeout.
"""
import argparse
import os
import re
import select
import signal
import subprocess
import sys
import time

SUITES = ["cowtest", "lazytest", "mmaptest", "kalloctest", "bcachetest",
          "racetest", "schedtest"]
PROMPT = b"$ "


class Xv6:
    def __init__(self, cpus):
        cmd = ["make", "-s", "qemu", f"CPUS={cpus}"]
        self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT,
                                     start_new_session=True)
        os.set_blocking(self.proc.stdout.fileno(), False)
        self.buf = b""

    def expect(self, pattern, timeout):
        deadline = time.time() + timeout
        while time.time() < deadline:
            m = re.search(pattern, self.buf)
            if m:
                self.buf = self.buf[m.end():]
                return m
            if b"panic" in self.buf:
                raise RuntimeError("kernel panic")
            r, _, _ = select.select([self.proc.stdout], [], [], 0.5)
            if r:
                chunk = self.proc.stdout.read()
                if chunk:
                    sys.stdout.write(chunk.decode(errors="replace"))
                    sys.stdout.flush()
                    self.buf += chunk
        raise TimeoutError(f"timed out waiting for {pattern!r}")

    def run(self, line):
        self.proc.stdin.write(line.encode() + b"\n")
        self.proc.stdin.flush()

    def close(self):
        # make starts qemu as a child; kill the whole group.
        try:
            os.killpg(self.proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        self.proc.wait()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("suites", nargs="*", default=SUITES)
    ap.add_argument("--cpus", type=int, default=3)
    ap.add_argument("--timeout", type=int, default=600)
    args = ap.parse_args()

    subprocess.run(["make", "-s", "kernel/kernel", "fs.img"], check=True)
    vm = Xv6(args.cpus)
    failed = []
    try:
        vm.expect(re.escape(PROMPT), 60)
        for suite in args.suites:
            vm.run(suite)
            m = vm.expect(rb"(ALL \d+ TESTS PASSED|tests? FAILED|no test named)",
                          args.timeout)
            if not m.group(1).startswith(b"ALL"):
                failed.append(suite)
            vm.expect(re.escape(PROMPT), 60)
    except (RuntimeError, TimeoutError) as e:
        print(f"\n*** {e}")
        failed.append("(aborted)")
    finally:
        vm.close()

    print()
    if failed:
        print("FAILED:", " ".join(failed))
        sys.exit(1)
    print(f"all {len(args.suites)} suites passed")


if __name__ == "__main__":
    main()
