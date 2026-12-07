# A process's handles counted by object type (Event, Thread, File, ALPC Port, ...), for leak tests to say what grew:
#
#   from handle_types import handle_types
#   before = handle_types(pid); ...; print(grown(before, handle_types(pid)))
#
#   python tests\handle_types.py <pid>
import collections
import ctypes
import sys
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


def grown(before, after):
    """'Event +12, Thread +2' for the types there are more of."""
    more = [(after[k] - before.get(k, 0), k) for k in after if after[k] > before.get(k, 0)]
    return ', '.join('%s +%d' % (k, n) for n, k in sorted(more, reverse=True)) or 'nothing'


if __name__ == '__main__':
    for kind, n in handle_types(int(sys.argv[1])).most_common():
        print('%6d  %s' % (n, kind))
