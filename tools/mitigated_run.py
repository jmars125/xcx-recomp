"""Run a program with Windows process mitigations forced on for that process alone.

Windows Security's Exploit protection can force mitigations on any program, among them Control Flow Guard (CFG) and
hardware-enforced stack protection (CET shadow stacks), which xcx.exe does not ask for. This starts a process the same
way, through the PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY attribute of CreateProcess, so a check can run the game's
probes under them without changing any setting of the PC. make_release.py's prove step runs --probe-kernel this way:
its ExitThread test ends guest threads the way the opening movie's thread ends (issue #310).

    python tools/mitigated_run.py cfg path/to/xcx.exe --probe-kernel
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import tempfile

# name: (creation policy qword 0, qword 1)
POLICIES = {
    'cfg': (1 << 40, 0),            # PROCESS_CREATION_MITIGATION_POLICY_CONTROL_FLOW_GUARD_ALWAYS_ON
    'shadow-stack': (0, 1 << 28),   # PROCESS_CREATION_MITIGATION_POLICY2_CET_USER_SHADOW_STACKS_ALWAYS_ON
}


class NotApplied(Exception):
    """Windows refused the policy, or started the process without it (shadow stacks on a CPU without CET)."""

_PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY = 0x20007
_EXTENDED_STARTUPINFO_PRESENT = 0x80000
_CREATE_UNICODE_ENVIRONMENT = 0x400
_CREATE_SUSPENDED = 0x4
_STARTF_USESTDHANDLES = 0x100
_WAIT_TIMEOUT = 0x102


class _STARTUPINFOW(ctypes.Structure):
    _fields_ = [('cb', wt.DWORD), ('lpReserved', wt.LPWSTR), ('lpDesktop', wt.LPWSTR), ('lpTitle', wt.LPWSTR),
                ('dwX', wt.DWORD), ('dwY', wt.DWORD), ('dwXSize', wt.DWORD), ('dwYSize', wt.DWORD),
                ('dwXCountChars', wt.DWORD), ('dwYCountChars', wt.DWORD), ('dwFillAttribute', wt.DWORD),
                ('dwFlags', wt.DWORD), ('wShowWindow', wt.WORD), ('cbReserved2', wt.WORD),
                ('lpReserved2', ctypes.c_void_p), ('hStdInput', wt.HANDLE), ('hStdOutput', wt.HANDLE),
                ('hStdError', wt.HANDLE)]


class _STARTUPINFOEXW(ctypes.Structure):
    _fields_ = [('StartupInfo', _STARTUPINFOW), ('lpAttributeList', ctypes.c_void_p)]


class _PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [('hProcess', wt.HANDLE), ('hThread', wt.HANDLE), ('dwProcessId', wt.DWORD), ('dwThreadId', wt.DWORD)]


def _kernel32():
    k = ctypes.WinDLL('kernel32', use_last_error=True)
    k.InitializeProcThreadAttributeList.argtypes = [ctypes.c_void_p, wt.DWORD, wt.DWORD, ctypes.POINTER(ctypes.c_size_t)]
    k.UpdateProcThreadAttribute.argtypes = [ctypes.c_void_p, wt.DWORD, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t,
                                            ctypes.c_void_p, ctypes.c_void_p]
    k.DeleteProcThreadAttributeList.argtypes = [ctypes.c_void_p]
    k.CreateProcessW.argtypes = [wt.LPCWSTR, wt.LPWSTR, ctypes.c_void_p, ctypes.c_void_p, wt.BOOL, wt.DWORD,
                                 ctypes.c_void_p, wt.LPCWSTR, ctypes.POINTER(_STARTUPINFOEXW),
                                 ctypes.POINTER(_PROCESS_INFORMATION)]
    k.GetProcessMitigationPolicy.argtypes = [wt.HANDLE, ctypes.c_int, ctypes.c_void_p, ctypes.c_size_t]
    if hasattr(k, 'IsUserCetAvailableInEnvironment'):   # Windows 10 2004 and later
        k.IsUserCetAvailableInEnvironment.argtypes = [wt.DWORD]
        k.IsUserCetAvailableInEnvironment.restype = wt.BOOL
    k.ResumeThread.argtypes = [wt.HANDLE]
    k.ResumeThread.restype = wt.DWORD
    k.WaitForSingleObject.argtypes = [wt.HANDLE, wt.DWORD]
    k.WaitForSingleObject.restype = wt.DWORD
    k.GetExitCodeProcess.argtypes = [wt.HANDLE, ctypes.POINTER(wt.DWORD)]
    k.TerminateProcess.argtypes = [wt.HANDLE, wt.UINT]
    k.CloseHandle.argtypes = [wt.HANDLE]
    k.SetHandleInformation.argtypes = [wt.HANDLE, wt.DWORD, wt.DWORD]
    return k


def run(cmd, policy, cwd=None, env=None, timeout=900):
    """Runs cmd (a list) with the mitigation policy forced on. Returns (exit code, its stdout and stderr as text).
    Raises NotApplied when Windows refuses the policy or the process does not get it, and TimeoutError past timeout
    seconds (the process is killed)."""
    import msvcrt
    k = _kernel32()
    if policy == 'shadow-stack':   # a PC without user-mode CET (CPU or Windows) accepts the policy and ignores it
        cet = getattr(k, 'IsUserCetAvailableInEnvironment', None)
        if cet is None or not cet(0):   # USER_CET_ENVIRONMENT_WIN32_PROCESS
            raise NotApplied('this PC has no user-mode shadow stacks (CPU or Windows)')
    pol = (ctypes.c_uint64 * 2)(*POLICIES[policy])
    size = ctypes.c_size_t(0)
    k.InitializeProcThreadAttributeList(None, 1, 0, ctypes.byref(size))
    attrs = ctypes.create_string_buffer(size.value)
    if not k.InitializeProcThreadAttributeList(attrs, 1, 0, ctypes.byref(size)):
        raise ctypes.WinError(ctypes.get_last_error())
    out = tempfile.TemporaryFile()
    try:
        if not k.UpdateProcThreadAttribute(attrs, 0, _PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, ctypes.byref(pol),
                                           ctypes.sizeof(pol), None, None):
            raise NotApplied(f'the attribute was refused: {ctypes.WinError(ctypes.get_last_error())}')
        handle = ctypes.c_void_p(msvcrt.get_osfhandle(out.fileno()))
        k.SetHandleInformation(handle, 1, 1)   # HANDLE_FLAG_INHERIT: the child writes its output there
        si = _STARTUPINFOEXW()
        si.StartupInfo.cb = ctypes.sizeof(si)
        si.StartupInfo.dwFlags = _STARTF_USESTDHANDLES
        si.StartupInfo.hStdOutput = si.StartupInfo.hStdError = handle
        si.lpAttributeList = ctypes.cast(attrs, ctypes.c_void_p)
        block = None
        if env is not None:
            text = ''.join(f'{name}={value}\0' for name, value in sorted(env.items(), key=lambda kv: kv[0].upper())) + '\0'
            block = ctypes.create_unicode_buffer(text, len(text))
        line = ctypes.create_unicode_buffer(subprocess.list2cmdline([str(c) for c in cmd]))
        pi = _PROCESS_INFORMATION()
        if not k.CreateProcessW(None, line, None, None, True,
                                _EXTENDED_STARTUPINFO_PRESENT | _CREATE_UNICODE_ENVIRONMENT | _CREATE_SUSPENDED, block,
                                None if cwd is None else str(cwd), ctypes.byref(si), ctypes.byref(pi)):
            raise NotApplied(f'CreateProcess refused it: {ctypes.WinError(ctypes.get_last_error())}')
        try:
            # CFG reads back before the process runs (ProcessControlFlowGuardPolicy, bit 0 EnableControlFlowGuard).
            # The shadow stack policy reads 0 on a suspended process, so that one rests on the check above.
            flags = wt.DWORD()
            if policy == 'cfg' and (not k.GetProcessMitigationPolicy(pi.hProcess, 7, ctypes.byref(flags), 4)
                                    or not flags.value & 1):
                k.TerminateProcess(pi.hProcess, 1)
                k.WaitForSingleObject(pi.hProcess, 5000)
                raise NotApplied('the process started without it (not enforced on this PC)')
            k.ResumeThread(pi.hThread)
            if k.WaitForSingleObject(pi.hProcess, int(timeout * 1000)) == _WAIT_TIMEOUT:
                k.TerminateProcess(pi.hProcess, 1)
                k.WaitForSingleObject(pi.hProcess, 5000)
                raise TimeoutError(f'{cmd[0]} did not end within {timeout} s under {policy}')
            code = wt.DWORD()
            k.GetExitCodeProcess(pi.hProcess, ctypes.byref(code))
        finally:
            k.CloseHandle(pi.hThread)
            k.CloseHandle(pi.hProcess)
        out.seek(0)
        return code.value, out.read().decode('utf-8', 'replace')
    finally:
        k.DeleteProcThreadAttributeList(attrs)
        out.close()


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in POLICIES:
        sys.exit(f'usage: mitigated_run.py {{{",".join(POLICIES)}}} <program> [arguments...]')
    try:
        code, text = run(sys.argv[2:], sys.argv[1], env=dict(os.environ))
    except NotApplied as e:
        sys.exit(f'{sys.argv[1]} not applied: {e}')
    sys.stdout.write(text)
    print(f'exit {code:#x}')
    sys.exit(0 if code == 0 else 1)


if __name__ == '__main__':
    main()
