# A process's handles counted by object type (Event, Thread, File, ALPC Port, ...), for leak tests to say what grew,
# and the counts they compare (Counts: GDI and USER objects, handles, windows):
#
#   counts = Counts(pid); before = counts.take(detail=True); ...
#   after = counts.take(detail=True); counts.explain(before, after)
#
#   python tests\handle_types.py <pid>
import collections
import ctypes
import sys
import time
from ctypes import wintypes

ntdll = ctypes.WinDLL('ntdll')
kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
kernel32.OpenProcess.restype = wintypes.HANDLE
kernel32.GetCurrentProcess.restype = wintypes.HANDLE
kernel32.DuplicateHandle.argtypes = [wintypes.HANDLE, wintypes.HANDLE, wintypes.HANDLE, ctypes.POINTER(wintypes.HANDLE),
                                     wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
ntdll.NtQuerySystemInformation.argtypes = [ctypes.c_ulong, ctypes.c_void_p, ctypes.c_ulong,
                                           ctypes.POINTER(ctypes.c_ulong)]
ntdll.NtQueryObject.argtypes = [wintypes.HANDLE, ctypes.c_ulong, ctypes.c_void_p, ctypes.c_ulong,
                                ctypes.POINTER(ctypes.c_ulong)]


class Entry(ctypes.Structure):  # SYSTEM_HANDLE_TABLE_ENTRY_INFO_EX
    _fields_ = [('Object', ctypes.c_void_p), ('UniqueProcessId', ctypes.c_size_t), ('HandleValue', ctypes.c_size_t),
                ('GrantedAccess', ctypes.c_ulong), ('CreatorBackTraceIndex', ctypes.c_ushort),
                ('ObjectTypeIndex', ctypes.c_ushort), ('HandleAttributes', ctypes.c_ulong),
                ('Reserved', ctypes.c_ulong)]


class UnicodeString(ctypes.Structure):
    _fields_ = [('Length', ctypes.c_ushort), ('MaximumLength', ctypes.c_ushort), ('Buffer', ctypes.c_wchar_p)]


_names = {}


def _entries(pid):
    size = 1 << 20
    while True:
        buf = ctypes.create_string_buffer(size)
        needed = ctypes.c_ulong()
        status = ntdll.NtQuerySystemInformation(64, buf, size, ctypes.byref(needed))  # SystemExtendedHandleInformation
        if status & 0xFFFFFFFF == 0xC0000004:  # STATUS_INFO_LENGTH_MISMATCH
            size = max(size * 2, needed.value + (1 << 16))
            continue
        if status:
            raise OSError('NtQuerySystemInformation: %#x' % (status & 0xFFFFFFFF))
        break
    count = ctypes.c_size_t.from_buffer(buf).value
    table = (Entry * count).from_buffer(buf, 2 * ctypes.sizeof(ctypes.c_size_t))
    return [e for e in table if e.UniqueProcessId == pid]


def _type_name(process, entry):
    if entry.ObjectTypeIndex in _names:
        return _names[entry.ObjectTypeIndex]
    dup = wintypes.HANDLE()
    name = None
    if kernel32.DuplicateHandle(process, entry.HandleValue, kernel32.GetCurrentProcess(), ctypes.byref(dup), 0, False,
                                0):
        info = ctypes.create_string_buffer(1024)
        if ntdll.NtQueryObject(dup, 2, info, 1024, None) == 0:  # ObjectTypeInformation: its name comes first
            name = UnicodeString.from_buffer(info).Buffer
        kernel32.CloseHandle(dup)
    if name:
        _names[entry.ObjectTypeIndex] = name
    return name or 'type %d' % entry.ObjectTypeIndex


def handle_types(pid):
    """{type name: count} of the process's handles."""
    process = kernel32.OpenProcess(0x0040 | 0x1000, False, pid)  # PROCESS_DUP_HANDLE, QUERY_LIMITED_INFORMATION
    try:
        return collections.Counter(_type_name(process, e) for e in _entries(pid))
    finally:
        if process:
            kernel32.CloseHandle(process)


def handle_names(pid, kinds=('Section', 'Mutant', 'Event', 'Semaphore')):
    """{(type, name): count} of the process's named handles of those types. Not for File handles: asking a pipe's name
    can wait for ever."""
    process = kernel32.OpenProcess(0x0040 | 0x1000, False, pid)
    found = collections.Counter()
    try:
        for e in _entries(pid):
            kind = _type_name(process, e)
            if kind not in kinds:
                continue
            dup = wintypes.HANDLE()
            if not kernel32.DuplicateHandle(process, e.HandleValue, kernel32.GetCurrentProcess(), ctypes.byref(dup),
                                            0, False, 2):  # DUPLICATE_SAME_ACCESS
                continue
            info = ctypes.create_string_buffer(2048)
            name = ''
            if ntdll.NtQueryObject(dup, 1, info, 2048, None) == 0:  # ObjectNameInformation
                name = UnicodeString.from_buffer(info).Buffer or ''
            kernel32.CloseHandle(dup)
            found[(kind, name)] += 1
    finally:
        if process:
            kernel32.CloseHandle(process)
    return found


# Named objects that other software in the process opens and doesn't close. NVIDIA's capture module (nvspcap64.dll,
# for its overlay and ShadowPlay) hooks Direct3D in every process and opens these sections and their mutexes again for
# each Direct3D device: one for each detached window's render target.
FOREIGN = ['{2627E361-24E2-4F14-99ED-A20D0685D8DD}', '{1ABAC973-1361-4C7B-B9CE-6A084DB70189}']

user32 = ctypes.WinDLL('user32', use_last_error=True)
user32.GetGuiResources.argtypes = [wintypes.HANDLE, wintypes.DWORD]


def wait_until(condition, seconds=8.0, step=0.1):
    end = time.time() + seconds
    while time.time() < end:
        value = condition()
        if value:
            return value
        time.sleep(step)
    return condition()


def windows_of(pid, cls=None, visible_only=False):
    """The process's top-level windows (of a class)."""
    found = []
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def each(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value != pid or (visible_only and not user32.IsWindowVisible(hwnd)):
            return True
        if cls:
            name = ctypes.create_unicode_buffer(128)
            user32.GetClassNameW(hwnd, name, 128)
            if name.value != cls:
                return True
        found.append(hwnd)
        return True
    user32.EnumWindows(proc(each), 0)
    return found


class ProcessEntry(ctypes.Structure):  # PROCESSENTRY32W
    _fields_ = [('dwSize', wintypes.DWORD), ('cntUsage', wintypes.DWORD), ('th32ProcessID', wintypes.DWORD),
                ('th32DefaultHeapID', ctypes.c_size_t), ('th32ModuleID', wintypes.DWORD),
                ('cntThreads', wintypes.DWORD), ('th32ParentProcessID', wintypes.DWORD),
                ('pcPriClassBase', ctypes.c_long), ('dwFlags', wintypes.DWORD), ('szExeFile', ctypes.c_wchar * 260)]


def children(pid, exe=None):
    """Process ids of the process's children (named exe, such as 'ssh.exe')."""
    kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    snap = kernel32.CreateToolhelp32Snapshot(2, 0)  # TH32CS_SNAPPROCESS
    found = []
    entry = ProcessEntry()
    entry.dwSize = ctypes.sizeof(entry)
    ok = kernel32.Process32FirstW(snap, ctypes.byref(entry))
    while ok:
        if entry.th32ParentProcessID == pid and (exe is None or entry.szExeFile.lower() == exe.lower()):
            found.append(entry.th32ProcessID)
        ok = kernel32.Process32NextW(snap, ctypes.byref(entry))
    kernel32.CloseHandle(snap)
    return found


class Counts:
    """A process's GDI objects, USER objects, kernel handles and top-level windows, for leak checks."""

    def __init__(self, pid):
        self.pid = pid
        self.process = kernel32.OpenProcess(0x1000, False, pid)  # PROCESS_QUERY_LIMITED_INFORMATION

    def take(self, detail=False):
        """The counts; with detail, the handles by type and by name too (for explain)."""
        handles = wintypes.DWORD()
        kernel32.GetProcessHandleCount(self.process, ctypes.byref(handles))
        found = {'gdi': user32.GetGuiResources(self.process, 0), 'user': user32.GetGuiResources(self.process, 1),
                 'handles': handles.value, 'windows': len(windows_of(self.pid))}
        if detail:
            found['types'], found['names'] = handle_types(self.pid), handle_names(self.pid)
        return found

    @staticmethod
    def brief(counts):
        return {k: v for k, v in counts.items() if k not in ('types', 'names')}

    @staticmethod
    def explain(before, after):
        """Prints the handle types and named objects there are more of after than before, and takes the ones other
        software in the process holds (FOREIGN) off after's handles."""
        print('handles there are more of: %s' % grown(before['types'], after['types']), flush=True)
        foreign = 0
        for (kind, name), n in after['names'].items():
            more = n - before['names'].get((kind, name), 0)
            if more > 0:
                print('  %s %r +%d' % (kind, name, more), flush=True)
                if any(f in name for f in FOREIGN):
                    foreign += more
        if foreign:
            print('  (%d of them opened by other software in the process, not counted)' % foreign, flush=True)
            after['handles'] -= foreign

    def close(self):
        kernel32.CloseHandle(self.process)


def grown(before, after):
    """'Event +12, Thread +2' for the types there are more of."""
    more = [(after[k] - before.get(k, 0), k) for k in after if after[k] > before.get(k, 0)]
    return ', '.join('%s +%d' % (k, n) for n, k in sorted(more, reverse=True)) or 'nothing'


if __name__ == '__main__':
    for kind, n in handle_types(int(sys.argv[1])).most_common():
        print('%6d  %s' % (n, kind))
