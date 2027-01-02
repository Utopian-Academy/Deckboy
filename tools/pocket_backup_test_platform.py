"""Platform semantics for the real, isolated Pocket backup fixture."""
from contextlib import contextmanager
import os
from pathlib import Path
import re
import signal


def decode_field(value):
    # Match Deckboy splitEscapedTabs: escaped slash, tab, or newline.
    return re.sub(r"\\(.)", lambda m: {"t": "\t", "n": "\n"}.get(m[1], m[1]), value)


def cue_links(text):
    return [(decode_field(parts[3]), Path(decode_field(parts[2])))
            for line in text.splitlines()
            if line.startswith("cue\t") and len(parts := line.split("\t")) > 3]


def own_links(text, root, originals, expected_names=None):
    root = root.resolve(strict=True)
    source = {os.path.normcase(str(p.resolve())) for p in originals}
    links = cue_links(text)
    if len(links) != len(originals):
        return False
    if expected_names is not None and [name for name, _ in links] != expected_names:
        return False
    try:
        local = [path.resolve(strict=True) for _, path in links]
        return (len(set(local)) == len(originals) and
                all(p.is_file() and p.is_relative_to(root) and
                    os.path.normcase(str(p)) not in source and
                    not any(old.exists() and p.samefile(old) for old in originals)
                    for p in local))
    except (OSError, ValueError):
        return False


@contextmanager
def frozen_process(proc):
    """Suspend/resume only the actual Popen instance launched by this fixture."""
    if proc.poll() is not None:
        raise RuntimeError("test Desk has exited before freeze")
    if os.name == "nt":
        import ctypes
        from ctypes import wintypes
        ntdll = ctypes.WinDLL("ntdll")
        freeze, resume = ntdll.NtSuspendProcess, ntdll.NtResumeProcess
        for operation in (freeze, resume):
            operation.argtypes = [wintypes.HANDLE]
            operation.restype = wintypes.LONG
        # The original process handle is retained by Popen, avoiding PID reuse.
        handle = wintypes.HANDLE(int(proc._handle))
        status = freeze(handle)
        if status < 0:
            raise OSError(f"NtSuspendProcess failed: {status:#x}")
        try:
            yield
        finally:
            if proc.poll() is None:
                status = resume(handle)
                if status < 0:
                    # Never strand this isolated test process frozen.
                    proc.kill()
                    proc.wait(10)
                    raise OSError(f"NtResumeProcess failed: {status:#x}")
    else:
        proc.send_signal(signal.SIGSTOP)
        try:
            yield
        finally:
            if proc.poll() is None:
                proc.send_signal(signal.SIGCONT)


def kill_process(proc):
    if os.name == "nt":
        proc.kill()
    else:
        proc.send_signal(signal.SIGKILL)
