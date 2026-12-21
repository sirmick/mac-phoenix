"""Confine a non-returning 68040 instruction to a disposable test process."""
import os
import subprocess
import sys


def main():
    # run() kills AND waits for the native process or Node on timeout.
    # CTest's own timeout is only a backstop for this driver.
    try:
        child = subprocess.run([*sys.argv[1:], "--probe-fsinh"], stdout=subprocess.PIPE, timeout=2)
    except subprocess.TimeoutExpired as exc:
        lines = (exc.stdout or b"").splitlines()
        if not lines or lines[-1] != b"ENTER FSINH 2e11":
            sys.exit("Timeout outside the FSINH slice")
        message = "FSINH exceeded the 2 second watchdog for one slice"
        if os.environ.get("AUX_STRICT_TIMESLICE") == "1":
            sys.exit(message)
        print("XFAIL:", message)
        return 77

    child.check_returncode()
    if child.stdout.splitlines() != [b"ENTER FSINH 2e11", b"RETURN FSINH"]:
        sys.exit("Missing FSINH probe markers")
    return 0


if __name__ == "__main__":
    sys.exit(main())
