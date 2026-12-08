/* check/memo/trace-windows.c: check/memo/trace, for Windows.

    trace.exe LOG command [args ...]
    trace.exe -c FILE command [args ...]

What check/memo/trace.c does on Linux, and the same log: run the
command and write down every file it, and every process it starts, looks
at, reads, writes, renames or removes, before the call runs, so what it
records is the file as the call found it. One source, built twice
(check/memo/memo.py's tracer()): as the tracer, trace-SHA.exe, and,
with FLOP_DLL, as trace-SHA.dll beside it, which is put into every
process of the step.

Windows has no seccomp: the DLL hooks ntdll's own calls in each process,
the ones every program's file work ends in, whatever its runtime (Python,
Git Bash's msys, gcc, the C library): NtCreateFile and NtOpenFile (open,
create, a look at a file's kind), NtQueryAttributesFile and
NtQueryFullAttributesFile (GetFileAttributes), NtQueryInformationByName
(GetFileInformationByName, which Python's os.stat asks first on Windows
11), NtQueryDirectoryFile(Ex) (a
listing), NtSetInformationFile (rename, link, delete), NtDeleteFile, and
NtCreateUserProcess (a program run), which puts the DLL into the new
process before it runs a line of its own: created suspended, the DLL's
path written into it and its LoadLibraryW queued on its first thread, which
runs it as the loader finishes, before the program's entry. The modules
loaded before the DLL (the program's own imports) are written down as
read when it starts. The log's lines, as trace.c's:

    r PID STAT PATH    opened to read, or run
    s PID STAT PATH    looked at: its kind, size or times asked, or whether it is there
    l PID STAT PATH    the same, without following a last symbolic link
    k PID STAT PATH    opened to write without truncating it: what was there may be kept
    d PID NAMES PATH   a directory listed: its names, sorted, between slashes
    w PID - PATH       created, written, renamed, removed or changed
    x PID PPID PATH    to be run (by the new process PID, which PPID started)
    f PID PPID -       a process, and its parent
    u PID - PATH       a process that could not be traced (a 32-bit program):
                       the step is not kept
    n - - -            the last line: Windows gives no count of instructions
                       to an ordinary user, so none

STAT is "dev:ino:size:mtime_ns:ctime_ns:mode" as Python's os.stat says it
on Windows (the volume's serial and the file's id, its size, its last
write and its creation, since the Unix epoch), or "-" when nothing is
there. PATH is the Win32 path with "/" (C:/Users/...), "." and ".." taken
out, the drive upper case, and the repository's root, the temporary
directory and the store spelt in their own case whatever case asked for
them. Only paths on a drive letter are written: pipes, consoles and
devices are no files.

Every process appends its own lines to LOG, each line one write, so the
lines of all of them stand in the order they happened. The command and
all it starts are in a Job: the tracer waits until every process in it has
ended and exits as the command did; told to stop, or killed, it ends them
all (exit 124). With -c it traces nothing: FILE gets the n line alone.
x86-64 Windows 10 or later; built with clang (port.c_compiler(), or a mingw gcc); never ships. */
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS     /* clang with the Windows SDK: strcpy is not "deprecated" here */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <winternl.h>
#include <shellapi.h>
#include <psapi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef NT_SUCCESS
#define NT_SUCCESS(s) ((NTSTATUS)(s) >= 0)
#endif
#ifndef FILE_WRITE_TO_END_OF_FILE
#define FILE_WRITE_TO_END_OF_FILE 0xffffffff
#endif
#ifndef FILE_SUPERSEDE
#define FILE_SUPERSEDE 0
#define FILE_OPEN 1
#define FILE_CREATE 2
#define FILE_OPEN_IF 3
#define FILE_OVERWRITE 4
#define FILE_OVERWRITE_IF 5
#endif
#ifndef FILE_DIRECTORY_FILE
#define FILE_DIRECTORY_FILE 0x00000001
#endif
#ifndef FILE_SYNCHRONOUS_IO_NONALERT
#define FILE_SYNCHRONOUS_IO_NONALERT 0x00000020
#endif
#ifndef FILE_DELETE_ON_CLOSE
#define FILE_DELETE_ON_CLOSE 0x00001000
#endif
#ifndef FILE_OPEN_BY_FILE_ID
#define FILE_OPEN_BY_FILE_ID 0x00002000
#endif
#ifndef FILE_OPEN_FOR_BACKUP_INTENT
#define FILE_OPEN_FOR_BACKUP_INTENT 0x00004000
#endif
#ifndef FILE_OPEN_REPARSE_POINT
#define FILE_OPEN_REPARSE_POINT 0x00200000
#endif
#ifndef OBJ_CASE_INSENSITIVE
#define OBJ_CASE_INSENSITIVE 0x00000040
#endif
#define UNUSED __attribute__((unused))   /* what only the DLL calls */
#define MAXP 2048           /* the longest path written down, in characters */

typedef struct {
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime, AllocationSize, EndOfFile;
    ULONG FileAttributes;
} NETWORK_OPEN;
#define MAGIC 0x70696e31u   /* "pin1" */

/* What a process is told when the DLL is put into it: a named section,
   Local\flop-trace-PID, which the parent makes and gives a handle of to
   the child. */
struct config {
    DWORD magic;
    WCHAR log[MAXP];        /* the log, to append to */
    WCHAR dll[MAXP];        /* the DLL, for the processes this one starts */
    char canon[4][MAXP];    /* paths spelt in their own case: the root, the temporary directory, the store */
};
static struct config cfg;
static HANDLE logh = INVALID_HANDLE_VALUE;

/* ntdll's calls as they are: in the DLL, the copies of their first bytes
   (the trampolines); in the tracer, ntdll's own. */
typedef NTSTATUS (NTAPI *CreateFile_t)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER,
                                         ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
typedef NTSTATUS (NTAPI *OpenFile_t)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, ULONG, ULONG);
typedef NTSTATUS (NTAPI *QueryAttr_t)(POBJECT_ATTRIBUTES, PVOID);
typedef NTSTATUS (NTAPI *QueryByName_t)(POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);
typedef NTSTATUS (NTAPI *QueryDir_t)(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG, BOOLEAN,
                                       PUNICODE_STRING, BOOLEAN);
typedef NTSTATUS (NTAPI *QueryDirEx_t)(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG, ULONG,
                                         PUNICODE_STRING);
typedef NTSTATUS (NTAPI *SetInfo_t)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);
typedef NTSTATUS (NTAPI *DeleteFile_t)(POBJECT_ATTRIBUTES);
typedef NTSTATUS (NTAPI *CreateUserProcess_t)(PHANDLE, PHANDLE, ACCESS_MASK, ACCESS_MASK, POBJECT_ATTRIBUTES,
                                                POBJECT_ATTRIBUTES, ULONG, ULONG, PVOID, PVOID, PVOID);
typedef NTSTATUS (NTAPI *QueryInfo_t)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);
typedef NTSTATUS (NTAPI *WriteFile_t)(HANDLE, HANDLE, PVOID, PVOID, PIO_STATUS_BLOCK, PVOID, ULONG, PLARGE_INTEGER,
                                        PULONG);
typedef NTSTATUS (NTAPI *Close_t)(HANDLE);
typedef NTSTATUS (NTAPI *ResumeThread_t)(HANDLE, PULONG);

static CreateFile_t Real_NtCreateFile;
static OpenFile_t Real_NtOpenFile;
static QueryAttr_t Real_NtQueryAttributesFile, Real_NtQueryFullAttributesFile;
static QueryByName_t Real_NtQueryInformationByName;
static QueryDir_t Real_NtQueryDirectoryFile;
static QueryDirEx_t Real_NtQueryDirectoryFileEx;
static SetInfo_t Real_NtSetInformationFile;
static DeleteFile_t Real_NtDeleteFile;
static CreateUserProcess_t Real_NtCreateUserProcess;
static QueryInfo_t NtQueryInformationFile_;
static WriteFile_t NtWriteFile_;
static Close_t NtClose_;
static ResumeThread_t NtResumeThread_;

static void ntdll_calls(void)
{
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    Real_NtCreateFile = (CreateFile_t)(void *)GetProcAddress(nt, "NtCreateFile");
    Real_NtOpenFile = (OpenFile_t)(void *)GetProcAddress(nt, "NtOpenFile");
    Real_NtQueryAttributesFile = (QueryAttr_t)(void *)GetProcAddress(nt, "NtQueryAttributesFile");
    Real_NtQueryFullAttributesFile = (QueryAttr_t)(void *)GetProcAddress(nt, "NtQueryFullAttributesFile");
    Real_NtQueryInformationByName = (QueryByName_t)(void *)GetProcAddress(nt, "NtQueryInformationByName");
    Real_NtQueryDirectoryFile = (QueryDir_t)(void *)GetProcAddress(nt, "NtQueryDirectoryFile");
    Real_NtQueryDirectoryFileEx = (QueryDirEx_t)(void *)GetProcAddress(nt, "NtQueryDirectoryFileEx");
    Real_NtSetInformationFile = (SetInfo_t)(void *)GetProcAddress(nt, "NtSetInformationFile");
    Real_NtDeleteFile = (DeleteFile_t)(void *)GetProcAddress(nt, "NtDeleteFile");
    Real_NtCreateUserProcess = (CreateUserProcess_t)(void *)GetProcAddress(nt, "NtCreateUserProcess");
    NtQueryInformationFile_ = (QueryInfo_t)(void *)GetProcAddress(nt, "NtQueryInformationFile");
    NtWriteFile_ = (WriteFile_t)(void *)GetProcAddress(nt, "NtWriteFile");
    NtClose_ = (Close_t)(void *)GetProcAddress(nt, "NtClose");
    NtResumeThread_ = (ResumeThread_t)(void *)GetProcAddress(nt, "NtResumeThread");
}

/* ---------------------------------------------------------------- the log */

static void put(const char *s, size_t n)
{
    if (logh == INVALID_HANDLE_VALUE || !n)
        return;
    IO_STATUS_BLOCK io;
    LARGE_INTEGER end;
    end.HighPart = -1;
    end.LowPart = FILE_WRITE_TO_END_OF_FILE;
    NtWriteFile_(logh, NULL, NULL, NULL, &io, (PVOID)s, (ULONG)n, &end, NULL);
}

static void open_log(const WCHAR *path, int truncate)
{
    logh = CreateFileW(path, FILE_APPEND_DATA | (truncate ? GENERIC_WRITE : 0) | SYNCHRONIZE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                       truncate ? CREATE_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}

/* ---------------------------------------------------------------- paths */

static int ieq(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z')
            x += 32;
        if (y >= 'A' && y <= 'Z')
            y += 32;
        if (x != y)
            return 0;
    }
    return 1;
}

/* A Win32 path (C:\a\b, \\?\C:\a\b, \??\C:\a\b) as the log spells it, into
   out: 1, or 0 when it is no path on a drive. */
static int spell(const WCHAR *w, size_t n, char *out)
{
    if (n >= 4 && w[0] == L'\\' && (w[1] == L'?' || w[1] == L'\\') && w[2] == L'?' && w[3] == L'\\') {
        w += 4;
        n -= 4;
    }
    if (n < 2 || w[1] != L':' || !((w[0] >= L'A' && w[0] <= L'Z') || (w[0] >= L'a' && w[0] <= L'z')))
        return 0;
    if (n > 2 && w[2] != L'\\' && w[2] != L'/')
        return 0;               /* C:foo, relative to a drive's own directory: never seen at this level */
    char raw[MAXP * 3];
    int m = WideCharToMultiByte(CP_UTF8, 0, w, (int)n, raw, (int)sizeof raw - 1, NULL, NULL);
    if (m <= 0)
        return 0;
    raw[m] = 0;
    /* Its parts, "." and ".." taken out, a stream's name (file:stream) left off. */
    char *parts[MAXP / 2];
    int np = 0;
    char *s = raw + 2;
    while (*s) {
        while (*s == '\\' || *s == '/')
            *s++ = 0;
        if (!*s)
            break;
        char *p = s;
        while (*s && *s != '\\' && *s != '/')
            s++;
        if (*s)
            *s++ = 0;
        char *colon = strchr(p, ':');
        if (colon)
            *colon = 0;
        if (!strcmp(p, ".") || !*p)
            continue;
        if (!strcmp(p, "..")) {
            if (np)
                np--;
            continue;
        }
        if (np < MAXP / 2)
            parts[np++] = p;
    }
    char *o = out;
    *o++ = (char)(raw[0] >= 'a' && raw[0] <= 'z' ? raw[0] - 32 : raw[0]);
    *o++ = ':';
    if (!np)
        *o++ = '/';
    for (int i = 0; i < np; i++) {
        size_t len = strlen(parts[i]);
        if ((size_t)(o - out) + len + 2 >= MAXP * 3)
            return 0;
        *o++ = '/';
        memcpy(o, parts[i], len);
        o += len;
    }
    *o = 0;
    for (int i = 0; i < 4; i++) {
        size_t len = strlen(cfg.canon[i]);
        if (len > 3 && (size_t)(o - out) >= len && ieq(out, cfg.canon[i], len) && (out[len] == '/' || !out[len]))
            memcpy(out, cfg.canon[i], len);
    }
    return 1;
}

/* The NT path (\??\C:\a\b) of a path as spell() wrote it. */
static int nt_path(const char *path, WCHAR *out)
{
    memcpy(out, L"\\??\\", 8);
    int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, out + 4, MAXP - 5);
    if (n <= 0)
        return 0;
    for (WCHAR *c = out + 4; *c; c++)
        if (*c == L'/')
            *c = L'\\';
    return 1;
}

/* The path an open handle names, as spell() writes it: 1, else 0. */
static int handle_path(HANDLE h, char *out)
{
    WCHAR w[MAXP];
    DWORD n = GetFinalPathNameByHandleW(h, w, MAXP, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (!n || n >= MAXP)
        return 0;
    return spell(w, n, out);
}

/* The path an OBJECT_ATTRIBUTES names, from its root directory when it has
   one, or relative to dir (a rename's own directory) when it has neither a
   root nor a path of its own and dir is given. */
static int named_path(HANDLE root, const WCHAR *b, size_t n, const char *dir, char *out)
{
    WCHAR full[MAXP];
    size_t m = 0;
    if (root) {
        DWORD k = GetFinalPathNameByHandleW(root, full, MAXP, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
        if (!k || k + n + 2 >= MAXP)
            return 0;
        m = k;
        if (n) {
            full[m++] = L'\\';
            memcpy(full + m, b, n * 2);
            m += n;
        }
        return spell(full, m, out);
    }
    if (!n)
        return 0;
    if (b[0] == L'\\') {
        static const WCHAR *const dos[] = { L"\\??\\", L"\\DosDevices\\", L"\\GLOBAL??\\", L"\\\\?\\" };
        for (int i = 0; i < 4; i++) {
            size_t k = wcslen(dos[i]);
            if (n > k && !_wcsnicmp(b, dos[i], k))
                return spell(b + k, n - k, out);
        }
        return 0;
    }
    if (dir && n + 1 < MAXP) {          /* a bare name: in dir */
        if (n >= 2 && b[1] == L':')
            return spell(b, n, out);
        WCHAR d[MAXP];
        int k = MultiByteToWideChar(CP_UTF8, 0, dir, -1, d, MAXP);
        if (k <= 0 || (size_t)k + n + 1 >= MAXP)
            return 0;
        k--;
        d[k++] = L'\\';
        memcpy(d + k, b, n * 2);
        return spell(d, (size_t)k + n, out);
    }
    return spell(b, n, out);
}

UNUSED static int oa_path(POBJECT_ATTRIBUTES oa, char *out)
{
    if (!oa || !oa->ObjectName || !oa->ObjectName->Buffer)
        return 0;
    return named_path(oa->RootDirectory, oa->ObjectName->Buffer, oa->ObjectName->Length / 2, NULL, out);
}

/* ---------------------------------------------------------------- what is at a path */

typedef struct {
    LARGE_INTEGER CreationTime, LastAccessTime, LastWriteTime, ChangeTime;
    ULONG FileAttributes;
} BASIC;
typedef struct {
    LARGE_INTEGER AllocationSize, EndOfFile;
    ULONG NumberOfLinks;
    BOOLEAN DeletePending, Directory;
} STANDARD;
typedef struct {
    ULONGLONG VolumeSerialNumber;
    BYTE FileId[16];
} IDINFO;
typedef struct {
    ULONG FileAttributes, ReparseTag;
} TAGINFO;
typedef struct {                    /* FILE_STAT_BASIC_INFORMATION, as GetFileInformationByName's */
    LARGE_INTEGER FileId, CreationTime, LastAccessTime, LastWriteTime, ChangeTime, AllocationSize, EndOfFile;
    ULONG FileAttributes, ReparseTag, NumberOfLinks, DeviceType, DeviceCharacteristics, Reserved;
    LARGE_INTEGER VolumeSerialNumber;
    BYTE FileId128[16];
} STATBASIC;
#define FILE_STAT_BASIC 77          /* FileStatBasicInformation */
#ifndef STATUS_OBJECT_NAME_NOT_FOUND
#define STATUS_OBJECT_NAME_NOT_FOUND ((NTSTATUS)0xC0000034L)
#endif
#ifndef STATUS_OBJECT_PATH_NOT_FOUND
#define STATUS_OBJECT_PATH_NOT_FOUND ((NTSTATUS)0xC000003AL)
#endif

static long long unix_ns(LARGE_INTEGER t)
{
    return (t.QuadPart - 116444736000000000LL) * 100;
}

/* "dev:ino:size:mtime:ctime:mode" from what was found: id is the file's
   128-bit id, as FileIdInformation says it. */
static void stat_line(char *out, unsigned long long volume, const BYTE *id, int dir, int ro, int link,
                      long long size, LARGE_INTEGER mtime, LARGE_INTEGER ctime)
{
    unsigned mode = dir ? 040555u : 0100444u;
    if (link)
        mode = 0120444u;
    if (!ro)
        mode |= 0222u;
    unsigned long long lo, hi;
    memcpy(&lo, id, 8);
    memcpy(&hi, id + 8, 8);
    char ino[48];
    if (!hi) {
        sprintf(ino, "%llu", lo);
    } else {
        unsigned __int128 v = ((unsigned __int128)hi << 64) | lo;
        char tmp[48];
        int k = 0;
        while (v) {
            tmp[k++] = (char)('0' + (int)(v % 10));
            v /= 10;
        }
        for (int i = 0; i < k; i++)
            ino[i] = tmp[k - 1 - i];
        ino[k] = 0;
    }
    sprintf(out, "%llu:%s:%lld:%lld:%lld:%o", volume, ino, dir ? 0LL : size, unix_ns(mtime), unix_ns(ctime), mode);
}

/* The same in one call, without opening the file: what Python's os.stat
   asks first on Windows 11 (GetFileInformationByName), and the same
   numbers. 1 when it answered; 0 for stat_of's way, by a handle: a
   reparse point (a link's own kind and target are that way's), a file
   that cannot be asked so (in use, being removed), a Windows without it.
   A step's every look is one, and Python looks at each directory on its
   path as it imports: by a handle, a pack's 62 000 looks were 5 calls each. */
static int stat_by_name(POBJECT_ATTRIBUTES oa, char *out)
{
    STATBASIC i;
    IO_STATUS_BLOCK io;
    if (!Real_NtQueryInformationByName)
        return 0;
    NTSTATUS st = Real_NtQueryInformationByName(oa, &io, &i, sizeof i, FILE_STAT_BASIC);
    if (st == STATUS_OBJECT_NAME_NOT_FOUND || st == STATUS_OBJECT_PATH_NOT_FOUND)
        return 1;                   /* nothing there: "-", as the open and the attributes both fail */
    if (!NT_SUCCESS(st) || io.Information < sizeof i || (i.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return 0;
    BYTE id[16] = {0};
    static const BYTE none[16];
    if (memcmp(i.FileId128, none, 16))
        memcpy(id, i.FileId128, 16);
    else
        memcpy(id, &i.FileId, 8);
    stat_line(out, (unsigned long long)i.VolumeSerialNumber.QuadPart, id,
              (i.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, (i.FileAttributes & FILE_ATTRIBUTE_READONLY) != 0, 0,
              (long long)i.EndOfFile.QuadPart, i.LastWriteTime, i.CreationTime);
    return 1;
}

/* "dev:ino:size:mtime:ctime:mode" of what is at path now, as Python's
   os.stat (os.lstat with nofollow) has it, or "-". */
static void stat_of(const char *path, int nofollow, char *out)
{
    WCHAR w[MAXP];
    strcpy(out, "-");
    if (!nt_path(path, w))
        return;
    UNICODE_STRING us;
    us.Buffer = w;
    us.Length = (USHORT)(wcslen(w) * 2);
    us.MaximumLength = us.Length + 2;
    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (stat_by_name(&oa, out))
        return;
    HANDLE h;
    IO_STATUS_BLOCK io;
    NTSTATUS st = Real_NtOpenFile(&h, FILE_READ_ATTRIBUTES | SYNCHRONIZE, &oa, &io,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                  FILE_OPEN_FOR_BACKUP_INTENT | FILE_SYNCHRONOUS_IO_NONALERT |
                                      (nofollow ? FILE_OPEN_REPARSE_POINT : 0));
    if (!NT_SUCCESS(st)) {
        /* There, but not to be opened (in use, or ours to see but not
           open): Python's os.stat then gives 0 for the volume and the id. */
        NETWORK_OPEN fi;
        if (NT_SUCCESS(Real_NtQueryFullAttributesFile(&oa, &fi))) {
            int dir = (fi.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            int ro = (fi.FileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
            sprintf(out, "0:0:%lld:%lld:%lld:%o", dir ? 0LL : (long long)fi.EndOfFile.QuadPart,
                    unix_ns(fi.LastWriteTime), unix_ns(fi.CreationTime),
                    dir ? 040555u | (ro ? 0 : 0222u) : 0100444u | (ro ? 0 : 0222u));
        }
        return;
    }
    BASIC b;
    STANDARD s;
    IDINFO id;
    TAGINFO tag;
    memset(&id, 0, sizeof id);
    memset(&tag, 0, sizeof tag);
    int ok = NT_SUCCESS(NtQueryInformationFile_(h, &io, &b, sizeof b, 4)) &&      /* FileBasicInformation */
             NT_SUCCESS(NtQueryInformationFile_(h, &io, &s, sizeof s, 5));        /* FileStandardInformation */
    if (ok && !NT_SUCCESS(NtQueryInformationFile_(h, &io, &id, sizeof id, 59))) { /* FileIdInformation */
        struct { LARGE_INTEGER IndexNumber; } in;                                  /* FileInternalInformation */
        struct { LARGE_INTEGER t; ULONG serial, len; BOOLEAN objs; WCHAR label[64]; } vol;
        if (NT_SUCCESS(NtQueryInformationFile_(h, &io, &in, sizeof in, 6)))
            memcpy(id.FileId, &in.IndexNumber, 8);
        typedef NTSTATUS (NTAPI *QV_t)(HANDLE, PIO_STATUS_BLOCK, PVOID, ULONG, ULONG);
        QV_t qv = (QV_t)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryVolumeInformationFile");
        if (qv && NT_SUCCESS(qv(h, &io, &vol, sizeof vol, 1)))                    /* FileFsVolumeInformation */
            id.VolumeSerialNumber = vol.serial;
    }
    if (ok && (b.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        NtQueryInformationFile_(h, &io, &tag, sizeof tag, 35);                     /* FileAttributeTagInformation */
    NtClose_(h);
    if (!ok)
        return;
    stat_line(out, (unsigned long long)id.VolumeSerialNumber, id.FileId, s.Directory,
              (b.FileAttributes & FILE_ATTRIBUTE_READONLY) != 0, nofollow && tag.ReparseTag == IO_REPARSE_TAG_SYMLINK,
              (long long)s.EndOfFile.QuadPart, b.LastWriteTime, b.CreationTime);
}

/* The looks this process has written, a hash of each line (0: none), so
   it writes each once: memo.py's read_log takes a path's first look of a
   kind and passes over the rest, and Code asks only whether a process read
   a program. A look that finds the path otherwise than before (written
   since, by this process or another) is a line of its own. Python looks
   at each directory on its path for each module it imports: of a pack's
   62 000 lines, 41 000 were the same line again, each one write to a log
   that a score of processes append to at once. */
#define SAID (1 << 15)
static volatile LONG64 *said;

static int said_before(const char *s, size_t n)
{
    if (!said)
        return 0;
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++)
        h = (h ^ (unsigned char)s[i]) * 1099511628211ULL;
    if (!h)
        h = 1;
    for (unsigned k = 0, i = (unsigned)h & (SAID - 1); k < 64; k++, i = (i + 1) & (SAID - 1)) {
        LONG64 was = InterlockedCompareExchange64(&said[i], (LONG64)h, 0);
        if (was == 0)
            return 0;               /* new: noted here, and written */
        if (was == (LONG64)h)
            return 1;
    }
    return 0;                       /* a full stretch of the table: written again, as before */
}

static void line(char kind, DWORD pid, const char *state, const char *path)
{
    char buf[MAXP * 3 + 256];
    int n = snprintf(buf, sizeof buf, "%c\t%lu\t%s\t%s\n", kind, (unsigned long)pid, state, path);
    if (n <= 0 || n >= (int)sizeof buf)
        return;
    if ((kind == 'r' || kind == 's' || kind == 'l' || kind == 'd') && said_before(buf, (size_t)n))
        return;
    put(buf, (size_t)n);
}

UNUSED static void looked(char kind, const char *path)
{
    char state[160];
    stat_of(path, kind == 'l', state);
    line(kind, GetCurrentProcessId(), state, path);
}

/* ---------------------------------------------------------------- a listing */

static int by_name(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

/* Directories this process has listed: only its first listing of each is
   what it found; a later one may show what it made itself. */
static uint64_t listed[4096];

static int seen_listing(const char *path)
{
    uint64_t h = 1469598103934665603ULL;
    for (const char *c = path; *c; c++)
        h = (h ^ (unsigned char)(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c)) * 1099511628211ULL;
    h |= 1;
    for (size_t i = h % 4096, k = 0; k < 4096; i = (i + 1) % 4096, k++) {
        if (listed[i] == h)
            return 1;
        if (!listed[i]) {
            listed[i] = h;
            return 0;
        }
    }
    return 0;
}

UNUSED static void put_listing(const char *path)
{
    if (seen_listing(path))
        return;
    WCHAR w[MAXP];
    if (!nt_path(path, w))
        return;
    UNICODE_STRING us;
    us.Buffer = w;
    us.Length = (USHORT)(wcslen(w) * 2);
    us.MaximumLength = us.Length + 2;
    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, &us, OBJ_CASE_INSENSITIVE, NULL, NULL);
    HANDLE h;
    IO_STATUS_BLOCK io;
    DWORD pid = GetCurrentProcessId();
    if (!NT_SUCCESS(Real_NtOpenFile(&h, FILE_LIST_DIRECTORY | SYNCHRONIZE, &oa, &io,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    FILE_DIRECTORY_FILE | FILE_SYNCHRONOUS_IO_NONALERT | FILE_OPEN_FOR_BACKUP_INTENT))) {
        line('d', pid, "-", path);
        return;
    }
    size_t cap = 1 << 16, used = 0, n = 0, ncap = 256;
    char *names = HeapAlloc(GetProcessHeap(), 0, cap);
    size_t *at = HeapAlloc(GetProcessHeap(), 0, ncap * sizeof *at);
    BYTE *buf = HeapAlloc(GetProcessHeap(), 0, 1 << 16);
    BOOLEAN first = TRUE;
    while (names && at && buf) {
        NTSTATUS st = Real_NtQueryDirectoryFile(h, NULL, NULL, NULL, &io, buf, 1 << 16, 12 /* FileNamesInformation */,
                                                FALSE, NULL, first);
        first = FALSE;
        if (!NT_SUCCESS(st))
            break;
        for (BYTE *e = buf;;) {
            ULONG next = *(ULONG *)e, len = *(ULONG *)(e + 8);
            WCHAR *nm = (WCHAR *)(e + 12);
            size_t k = len / 2;
            if (!(k == 1 && nm[0] == L'.') && !(k == 2 && nm[0] == L'.' && nm[1] == L'.')) {
                if (used + k * 3 + 2 > cap) {
                    cap = cap * 2 + k * 3;
                    names = HeapReAlloc(GetProcessHeap(), 0, names, cap);
                }
                if (n == ncap)
                    at = HeapReAlloc(GetProcessHeap(), 0, at, (ncap *= 2) * sizeof *at);
                if (!names || !at)
                    break;
                int m = WideCharToMultiByte(CP_UTF8, 0, nm, (int)k, names + used, (int)(cap - used - 1), NULL, NULL);
                if (m > 0) {
                    for (int i = 0; i < m; i++)
                        if (names[used + i] == '\t' || names[used + i] == '\n' || names[used + i] == '/')
                            names[used + i] = '?';
                    names[used + m] = 0;
                    at[n++] = used;
                    used += (size_t)m + 1;
                }
            }
            if (!next)
                break;
            e += next;
        }
    }
    NtClose_(h);
    if (names && at) {
        char **ptrs = HeapAlloc(GetProcessHeap(), 0, (n ? n : 1) * sizeof *ptrs);
        size_t total = strlen(path) + 64;
        for (size_t i = 0; i < n; i++) {
            ptrs[i] = names + at[i];
            total += strlen(ptrs[i]) + 1;
        }
        qsort(ptrs, n, sizeof *ptrs, by_name);
        char *out = HeapAlloc(GetProcessHeap(), 0, total);
        if (ptrs && out) {
            size_t o = (size_t)sprintf(out, "d\t%lu\t/", (unsigned long)pid);
            for (size_t i = 0; i < n; i++) {
                size_t len = strlen(ptrs[i]);
                memcpy(out + o, ptrs[i], len);
                o += len;
                out[o++] = '/';
            }
            o += (size_t)sprintf(out + o, "\t%s\n", path);
            put(out, o);
        }
        if (out)
            HeapFree(GetProcessHeap(), 0, out);
        if (ptrs)
            HeapFree(GetProcessHeap(), 0, ptrs);
    }
    if (names)
        HeapFree(GetProcessHeap(), 0, names);
    if (at)
        HeapFree(GetProcessHeap(), 0, at);
    if (buf)
        HeapFree(GetProcessHeap(), 0, buf);
}

/* ---------------------------------------------------------------- a process started */

/* The DLL put into a process created suspended, before it runs: its
   config, its path in the process's memory, and LoadLibraryW queued on its
   first thread. 1 if it was; 0 for a process it cannot go into (32-bit),
   said in the log as u. */
static int put_into(HANDLE proc, HANDLE thread, DWORD pid, const char *image)
{
    USHORT machine = 0, native = 0;
    typedef BOOL (WINAPI *IW2_t)(HANDLE, USHORT *, USHORT *);
    IW2_t iw2 = (IW2_t)(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2");
    if (iw2 && iw2(proc, &machine, &native) && machine != IMAGE_FILE_MACHINE_UNKNOWN) {
        line('u', pid, "-", image);
        return 0;
    }
    WCHAR name[64];
    swprintf(name, 64, L"Local\\flop-trace-%lu", (unsigned long)pid);
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof cfg, name);
    if (!map)
        goto fail;
    void *view = MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, sizeof cfg);
    if (!view) {
        CloseHandle(map);
        goto fail;
    }
    memcpy(view, &cfg, sizeof cfg);
    UnmapViewOfFile(view);
    HANDLE theirs;
    BOOL kept = DuplicateHandle(GetCurrentProcess(), map, proc, &theirs, 0, FALSE, DUPLICATE_SAME_ACCESS);
    CloseHandle(map);
    if (!kept)
        goto fail;
    size_t bytes = (wcslen(cfg.dll) + 1) * sizeof(WCHAR);
    void *there = VirtualAllocEx(proc, NULL, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!there || !WriteProcessMemory(proc, there, cfg.dll, bytes, NULL))
        goto fail;
    PAPCFUNC load = (PAPCFUNC)(void *)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    if (!load || !QueueUserAPC(load, thread, (ULONG_PTR)there))
        goto fail;
    return 1;
fail:
    line('u', pid, "-", image);
    return 0;
}

/* ---------------------------------------------------------------- the hooks (the DLL) */

#ifdef FLOP_DLL

static DWORD busy = TLS_OUT_OF_INDEXES;      /* a thread inside a hook: what it does is not the program's */

static int enter(void)
{
    if (busy == TLS_OUT_OF_INDEXES || logh == INVALID_HANDLE_VALUE)
        return 0;
    DWORD err = GetLastError();
    int free_ = TlsGetValue(busy) == NULL;
    if (free_)
        TlsSetValue(busy, (void *)1);
    SetLastError(err);
    return free_;
}

static void leave(void)
{
    DWORD err = GetLastError();
    TlsSetValue(busy, NULL);
    SetLastError(err);
}

#define DATA_WRITE (FILE_WRITE_DATA | FILE_APPEND_DATA | GENERIC_WRITE | GENERIC_ALL)
#define META_WRITE (FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA | WRITE_DAC | WRITE_OWNER)
#define DATA_READ (FILE_READ_DATA | FILE_EXECUTE | GENERIC_READ | GENERIC_EXECUTE | GENERIC_ALL | MAXIMUM_ALLOWED)

/* An open or a create, before it runs: what it does to the path. */
static void opening(POBJECT_ATTRIBUTES oa, ACCESS_MASK access, ULONG disposition, ULONG options)
{
    char path[MAXP * 3], state[160];
    if (options & FILE_OPEN_BY_FILE_ID || !oa_path(oa, path))
        return;
    int nofollow = (options & FILE_OPEN_REPARSE_POINT) != 0;
    stat_of(path, nofollow, state);
    int there = state[0] != '-';
    int dir = (options & FILE_DIRECTORY_FILE) ||
              (there && (strtoul(strrchr(state, ':') + 1, NULL, 8) & 0170000) == 040000);
    int creates = disposition == FILE_SUPERSEDE || disposition == FILE_CREATE || disposition == FILE_OVERWRITE ||
                  disposition == FILE_OVERWRITE_IF || (disposition == FILE_OPEN_IF && !there);
    DWORD pid = GetCurrentProcessId();
    if (creates || (options & FILE_DELETE_ON_CLOSE) || (!dir && (access & DATA_WRITE))) {
        /* A write that keeps what was there reads it too: an open of a
           file that is there, not a truncation ('k', as O_WRONLY without
           O_TRUNC is on Linux). */
        if (!creates && !dir && there && (access & DATA_WRITE))
            line('k', pid, state, path);
        if (!creates || !(dir && there))
            line('w', pid, "-", path);
        return;
    }
    if (!dir && (access & META_WRITE) && !(access & DATA_READ)) {
        /* its times, attributes or rights changed: there first, then written */
        char lstate[160];
        if (nofollow)
            strcpy(lstate, state);
        else
            stat_of(path, 1, lstate);
        line('l', pid, lstate, path);
        line('w', pid, "-", path);
        return;
    }
    /* MSYS2's runtime (Git Bash's sh, rm, ls, test, cp) asks a file's kind
       with FILE_READ_DATA | SYNCHRONIZE alone, straight from ntdll: a stat,
       as on Linux, which reads nothing. Its reads ask GENERIC_READ, and
       CreateFileW adds FILE_READ_ATTRIBUTES to any mask. Taken as a read,
       `rm -f build/x.o` read the old output it removes, and no step that
       cleans up first was kept (tasks/glass-build.md). */
    if (!dir && (access & ~SYNCHRONIZE) == FILE_READ_DATA)
        line(nofollow ? 'l' : 's', pid, state, path);
    else if (!dir && (access & DATA_READ))
        line(nofollow ? 'l' : 'r', pid, state, path);
    else
        line(nofollow ? 'l' : 's', pid, state, path);
}

static NTSTATUS NTAPI My_NtCreateFile(PHANDLE h, ACCESS_MASK access, POBJECT_ATTRIBUTES oa, PIO_STATUS_BLOCK io,
                                      PLARGE_INTEGER size, ULONG attrs, ULONG share, ULONG disposition, ULONG options,
                                      PVOID ea, ULONG ealen)
{
    if (enter()) {
        opening(oa, access, disposition, options);
        leave();
    }
    return Real_NtCreateFile(h, access, oa, io, size, attrs, share, disposition, options, ea, ealen);
}

static NTSTATUS NTAPI My_NtOpenFile(PHANDLE h, ACCESS_MASK access, POBJECT_ATTRIBUTES oa, PIO_STATUS_BLOCK io,
                                    ULONG share, ULONG options)
{
    if (enter()) {
        opening(oa, access, FILE_OPEN, options);
        leave();
    }
    return Real_NtOpenFile(h, access, oa, io, share, options);
}

static void attributes(POBJECT_ATTRIBUTES oa)
{
    char path[MAXP * 3];
    if (oa_path(oa, path))
        looked('l', path);      /* GetFileAttributes: the link itself, as lstat */
}

static NTSTATUS NTAPI My_NtQueryAttributesFile(POBJECT_ATTRIBUTES oa, PVOID info)
{
    if (enter()) {
        attributes(oa);
        leave();
    }
    return Real_NtQueryAttributesFile(oa, info);
}

static NTSTATUS NTAPI My_NtQueryFullAttributesFile(POBJECT_ATTRIBUTES oa, PVOID info)
{
    if (enter()) {
        attributes(oa);
        leave();
    }
    return Real_NtQueryFullAttributesFile(oa, info);
}

static NTSTATUS NTAPI My_NtQueryInformationByName(POBJECT_ATTRIBUTES oa, PIO_STATUS_BLOCK io, PVOID info, ULONG len,
                                                  ULONG cls)
{
    if (enter()) {
        attributes(oa);
        leave();
    }
    return Real_NtQueryInformationByName(oa, io, info, len, cls);
}

/* A listing: the directory's names, the first time; a pattern with no
   wildcard in it (FindFirstFile of one name) is a look at that one path. */
static void listing(HANDLE h, PUNICODE_STRING pattern)
{
    char dir[MAXP * 3];
    if (!handle_path(h, dir))
        return;
    if (pattern && pattern->Buffer && pattern->Length) {
        size_t n = pattern->Length / 2;
        int wild = 0;
        for (size_t i = 0; i < n; i++) {
            WCHAR c = pattern->Buffer[i];
            if (c == L'*' || c == L'?' || c == L'<' || c == L'>' || c == L'"')
                wild = 1;
        }
        if (!wild) {
            char path[MAXP * 3];
            if (named_path(NULL, pattern->Buffer, n, dir, path))
                looked('l', path);
            return;
        }
    }
    put_listing(dir);
}

static NTSTATUS NTAPI My_NtQueryDirectoryFile(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, PIO_STATUS_BLOCK io, PVOID info,
                                              ULONG len, ULONG cls, BOOLEAN single, PUNICODE_STRING name, BOOLEAN restart)
{
    if (enter()) {
        listing(h, name);
        leave();
    }
    return Real_NtQueryDirectoryFile(h, ev, apc, ctx, io, info, len, cls, single, name, restart);
}

static NTSTATUS NTAPI My_NtQueryDirectoryFileEx(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, PIO_STATUS_BLOCK io,
                                                PVOID info, ULONG len, ULONG cls, ULONG flags, PUNICODE_STRING name)
{
    if (enter()) {
        listing(h, name);
        leave();
    }
    return Real_NtQueryDirectoryFileEx(h, ev, apc, ctx, io, info, len, cls, flags, name);
}

/* A rename, a link or a removal, through an open handle. */
static void setting(HANDLE h, PVOID info, ULONG len, ULONG cls)
{
    char path[MAXP * 3], to[MAXP * 3];
    DWORD pid = GetCurrentProcessId();
    if (cls == 13 || cls == 64) {                       /* FileDisposition(Ex)Information */
        if (len >= 1 && (*(BYTE *)info & 1) && handle_path(h, path))
            line('w', pid, "-", path);
        return;
    }
    if (cls != 10 && cls != 65 && cls != 11 && cls != 72)   /* FileRename(Ex), FileLink(Ex) */
        return;
    if (len < 20 || !handle_path(h, path))
        return;
    HANDLE root = *(HANDLE *)((BYTE *)info + 8);
    ULONG n = *(ULONG *)((BYTE *)info + 16);
    WCHAR *name = (WCHAR *)((BYTE *)info + 20);
    char dir[MAXP * 3];
    strcpy(dir, path);
    char *slash = strrchr(dir, '/');
    if (slash)
        *slash = 0;
    int got = named_path(root, name, n / 2, dir, to);
    if (cls == 11 || cls == 72) {
        looked('s', path);                              /* a link: the old name read, the new one written */
    } else {
        line('w', pid, "-", path);
    }
    if (got)
        line('w', pid, "-", to);
}

static NTSTATUS NTAPI My_NtSetInformationFile(HANDLE h, PIO_STATUS_BLOCK io, PVOID info, ULONG len, ULONG cls)
{
    if (enter()) {
        setting(h, info, len, cls);
        leave();
    }
    return Real_NtSetInformationFile(h, io, info, len, cls);
}

static NTSTATUS NTAPI My_NtDeleteFile(POBJECT_ATTRIBUTES oa)
{
    if (enter()) {
        char path[MAXP * 3];
        if (oa_path(oa, path))
            line('w', GetCurrentProcessId(), "-", path);
        leave();
    }
    return Real_NtDeleteFile(oa);
}

/* RTL_USER_PROCESS_PARAMETERS's ImagePathName, at 0x60; its buffer an
   offset from the block when the block is not normalized (Flags & 1). */
static int image_of(PVOID params, char *out)
{
    if (!params)
        return 0;
    BYTE *p = params;
    ULONG flags = *(ULONG *)(p + 8);
    UNICODE_STRING *img = (UNICODE_STRING *)(p + 0x60);
    WCHAR *b = img->Buffer;
    if (!b || !img->Length)
        return 0;
    if (!(flags & 1))
        b = (WCHAR *)(p + (ULONG_PTR)b);
    return named_path(NULL, b, img->Length / 2, NULL, out);
}

static NTSTATUS NTAPI My_NtCreateUserProcess(PHANDLE ph, PHANDLE th, ACCESS_MASK pacc, ACCESS_MASK tacc,
                                             POBJECT_ATTRIBUTES poa, POBJECT_ATTRIBUTES toa, ULONG pflags,
                                             ULONG tflags, PVOID params, PVOID info, PVOID attrs)
{
    if (!enter())
        return Real_NtCreateUserProcess(ph, th, pacc, tacc, poa, toa, pflags, tflags, params, info, attrs);
    char image[MAXP * 3], state[160];
    int named = image_of(params, image);
    if (named)
        stat_of(image, 0, state);
    int added = !(tflags & 1);          /* THREAD_CREATE_FLAGS_CREATE_SUSPENDED */
    NTSTATUS st = Real_NtCreateUserProcess(ph, th, pacc, tacc, poa, toa, pflags, tflags | 1, params, info, attrs);
    DWORD me = GetCurrentProcessId();
    if (!NT_SUCCESS(st)) {
        if (named)
            line('r', me, state, image);
        leave();
        return st;
    }
    DWORD pid = GetProcessId(*ph);
    char ppid[16];
    sprintf(ppid, "%lu", (unsigned long)me);
    line('f', pid, ppid, "-");
    if (named) {
        line('r', pid, state, image);
        line('x', pid, ppid, image);
    }
    put_into(*ph, *th, pid, named ? image : "?");
    if (added)
        NtResumeThread_(*th, NULL);
    leave();
    return st;
}

/* ---------------------------------------------------------------- putting the hooks in */

static BYTE *trampolines;
static size_t ntrampolines;

/* ntdll's call name made to jump to mine; what it did, a copy of its first
   bytes (mov r10, rcx; mov eax, N; ...; syscall; ret), left in *real. */
static int hook(HMODULE nt, const char *name, void *mine, void **real)
{
    BYTE *p = (BYTE *)(void *)GetProcAddress(nt, name);
    if (!p)
        return 1;           /* NtQueryDirectoryFileEx before Windows 10 1709: nothing to hook */
    if (!(p[0] == 0x4C && p[1] == 0x8B && p[2] == 0xD1 && p[3] == 0xB8) ||
        !(p[18] == 0x0F && p[19] == 0x05 && p[20] == 0xC3))
        return 0;
    BYTE *t = trampolines + 32 * ntrampolines++;
    memcpy(t, p, 32);
    *real = t;
    DWORD old;
    if (!VirtualProtect(p, 12, PAGE_EXECUTE_READWRITE, &old))
        return 0;
    BYTE jump[12] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };      /* mov rax, mine; jmp rax */
    memcpy(jump + 2, &mine, 8);
    memcpy(p, jump, 12);
    VirtualProtect(p, 12, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 12);
    return 1;
}

/* The modules loaded before the DLL: the program and what it imports,
   read as Linux's loader reads them under trace.c. */
static void loaded_before(void)
{
    HMODULE mods[512];
    DWORD bytes = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &bytes))
        return;
    HMODULE self = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)(void *)loaded_before, &self);
    for (DWORD i = 0; i < bytes / sizeof *mods && i < 512; i++) {
        WCHAR w[MAXP];
        char path[MAXP * 3];
        if (mods[i] == self)
            continue;
        DWORD n = GetModuleFileNameW(mods[i], w, MAXP);
        if (n && n < MAXP && spell(w, n, path))
            looked('r', path);
    }
}

static void start(void)
{
    WCHAR name[64];
    swprintf(name, 64, L"Local\\flop-trace-%lu", (unsigned long)GetCurrentProcessId());
    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
    if (!map)
        return;             /* loaded by something else than the tracer: it traces nothing */
    void *view = MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof cfg);
    if (view) {
        memcpy(&cfg, view, sizeof cfg);
        UnmapViewOfFile(view);
    }
    CloseHandle(map);
    if (cfg.magic != MAGIC)
        return;
    ntdll_calls();
    open_log(cfg.log, 0);
    if (logh == INVALID_HANDLE_VALUE)
        return;
    busy = TlsAlloc();
    if (busy == TLS_OUT_OF_INDEXES)
        return;
    said = VirtualAlloc(NULL, SAID * sizeof *said, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    TlsSetValue(busy, (void *)1);
    loaded_before();
    trampolines = VirtualAlloc(NULL, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    int ok = trampolines != NULL;
    if (ok) {
        ok &= hook(nt, "NtCreateFile", (void *)My_NtCreateFile, (void **)&Real_NtCreateFile);
        ok &= hook(nt, "NtOpenFile", (void *)My_NtOpenFile, (void **)&Real_NtOpenFile);
        ok &= hook(nt, "NtQueryAttributesFile", (void *)My_NtQueryAttributesFile, (void **)&Real_NtQueryAttributesFile);
        ok &= hook(nt, "NtQueryFullAttributesFile", (void *)My_NtQueryFullAttributesFile,
                   (void **)&Real_NtQueryFullAttributesFile);
        ok &= hook(nt, "NtQueryInformationByName", (void *)My_NtQueryInformationByName,
                   (void **)&Real_NtQueryInformationByName);
        ok &= hook(nt, "NtQueryDirectoryFile", (void *)My_NtQueryDirectoryFile, (void **)&Real_NtQueryDirectoryFile);
        ok &= hook(nt, "NtQueryDirectoryFileEx", (void *)My_NtQueryDirectoryFileEx,
                   (void **)&Real_NtQueryDirectoryFileEx);
        ok &= hook(nt, "NtSetInformationFile", (void *)My_NtSetInformationFile, (void **)&Real_NtSetInformationFile);
        ok &= hook(nt, "NtDeleteFile", (void *)My_NtDeleteFile, (void **)&Real_NtDeleteFile);
        ok &= hook(nt, "NtCreateUserProcess", (void *)My_NtCreateUserProcess, (void **)&Real_NtCreateUserProcess);
        DWORD old;
        VirtualProtect(trampolines, 4096, PAGE_EXECUTE_READ, &old);
    }
    if (!ok) {
        WCHAR w[MAXP];
        char path[MAXP * 3];
        DWORD n = GetModuleFileNameW(NULL, w, MAXP);
        line('u', GetCurrentProcessId(), "-", n && spell(w, n, path) ? path : "?");
    }
    TlsSetValue(busy, NULL);
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD why, LPVOID reserved)
{
    (void)self;
    (void)reserved;
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        DWORD err = GetLastError();
        start();
        SetLastError(err);
    }
    return TRUE;
}

#else /* ---------------------------------------------------------------- the tracer */

/* A command line from argv, quoted as the C library splits it again. */
static WCHAR *command_line(int argc, WCHAR **argv)
{
    size_t cap = 16;
    for (int i = 0; i < argc; i++)
        cap += wcslen(argv[i]) * 2 + 3;
    WCHAR *out = malloc(cap * sizeof *out), *o = out;
    for (int i = 0; i < argc; i++) {
        const WCHAR *a = argv[i];
        if (i)
            *o++ = L' ';
        if (*a && !wcspbrk(a, L" \t\n\v\"")) {
            wcscpy(o, a);
            o += wcslen(a);
            continue;
        }
        *o++ = L'"';
        for (;; a++) {
            size_t slashes = 0;
            while (*a == L'\\') {
                a++;
                slashes++;
            }
            if (!*a) {
                for (size_t k = 0; k < slashes * 2; k++)
                    *o++ = L'\\';
                break;
            }
            if (*a == L'"') {
                for (size_t k = 0; k < slashes * 2 + 1; k++)
                    *o++ = L'\\';
            } else {
                for (size_t k = 0; k < slashes; k++)
                    *o++ = L'\\';
            }
            *o++ = *a;
        }
        *o++ = L'"';
    }
    *o = 0;
    return out;
}

/* The program argv[0] names: a path as it is, a bare name looked for on
   PATH alone (as execvp), with .exe when it has none. */
static int program(const WCHAR *name, WCHAR *out)
{
    if (wcspbrk(name, L"\\/:")) {
        DWORD n = GetFullPathNameW(name, MAXP - 5, out, NULL);
        if (!n || n >= MAXP - 5)
            return 0;
        if (GetFileAttributesW(out) == INVALID_FILE_ATTRIBUTES)
            wcscat(out, L".exe");
        return 1;
    }
    WCHAR path[32768];
    if (!GetEnvironmentVariableW(L"PATH", path, 32768))
        return 0;
    for (WCHAR *d = path, *e; d && *d; d = e ? e + 1 : NULL) {
        e = wcschr(d, L';');
        if (e)
            *e = 0;
        for (int ext = 0; ext < 2; ext++) {
            if (_snwprintf(out, MAXP, L"%s\\%s%s", d, name, ext ? L".exe" : L"") >= MAXP)
                continue;
            DWORD a = GetFileAttributesW(out);
            if (a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY))
                return 1;
        }
    }
    return 0;
}

static HANDLE job;

static BOOL WINAPI stop(DWORD what)
{
    (void)what;
    if (job)
        TerminateJobObject(job, 124);
    ExitProcess(124);
    return TRUE;
}

/* The path a directory has, in its own case, as spell() writes it. */
static void own_case(const WCHAR *dir, char *out)
{
    out[0] = 0;
    HANDLE h = CreateFileW(dir, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE)
        return;
    if (!handle_path(h, out))
        out[0] = 0;
    CloseHandle(h);
}

int main(void)
{
    int argc;
    WCHAR **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 3 || (!wcscmp(argv[1], L"-c") && argc < 4)) {
        fprintf(stderr, "usage: trace LOG command [args ...] | trace -c FILE command [args ...]\n");
        return 127;
    }
    ntdll_calls();
    int count = !wcscmp(argv[1], L"-c");
    const WCHAR *logname = argv[count ? 2 : 1];
    WCHAR **cmd = argv + (count ? 3 : 2);
    int ncmd = argc - (count ? 3 : 2);

    WCHAR full[MAXP];
    if (!GetFullPathNameW(logname, MAXP, cfg.log, NULL)) {
        fprintf(stderr, "trace: %ls: no such path\n", logname);
        return 127;
    }
    open_log(cfg.log, 1);
    if (logh == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "trace: %ls: cannot write it\n", cfg.log);
        return 127;
    }
    cfg.magic = MAGIC;
    /* The DLL beside the tracer, of the same name. */
    DWORD n = GetModuleFileNameW(NULL, cfg.dll, MAXP);
    if (!n || n < 4 || n >= MAXP) {
        fprintf(stderr, "trace: where am I?\n");
        return 127;
    }
    wcscpy(cfg.dll + n - 4, L".dll");
    /* What is spelt in its own case: here (the repo's root, where a step
       runs), the temporary directory and the store (two up from the DLL). */
    WCHAR d[MAXP];
    if (GetCurrentDirectoryW(MAXP, d))
        own_case(d, cfg.canon[0]);
    if (GetTempPathW(MAXP, d))
        own_case(d, cfg.canon[1]);
    wcscpy(d, cfg.dll);
    for (int up = 0; up < 2; up++) {
        WCHAR *s = wcsrchr(d, L'\\');
        if (s)
            *s = 0;
    }
    own_case(d, cfg.canon[2]);

    if (!program(cmd[0], full)) {
        fprintf(stderr, "trace: %ls: not found\n", cmd[0]);
        return 127;
    }
    WCHAR *line_ = command_line(ncmd, cmd);
    job = CreateJobObjectW(NULL, NULL);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim;
    memset(&lim, 0, sizeof lim);
    lim.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim);
    HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, NULL, 0, 1);
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT acp = { job, port };
    SetInformationJobObject(job, JobObjectAssociateCompletionPortInformation, &acp, sizeof acp);
    SetConsoleCtrlHandler(stop, TRUE);

    char image[MAXP * 3], state[160];
    int named = spell(full, wcslen(full), image);
    if (named && !count)
        stat_of(image, 0, state);
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    if (!CreateProcessW(full, line_, NULL, NULL, TRUE, CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, NULL, NULL,
                        &si, &pi)) {
        if (named && !count)
            line('r', GetCurrentProcessId(), state, image);
        fprintf(stderr, "trace: %ls: cannot run it (%lu)\n", full, GetLastError());
        if (count)
            put("n\t-\t-\t-\n", 8);
        return 127;
    }
    AssignProcessToJobObject(job, pi.hProcess);
    if (!count) {
        char ppid[16];
        sprintf(ppid, "%lu", (unsigned long)GetCurrentProcessId());
        line('f', pi.dwProcessId, ppid, "-");
        if (named) {
            line('r', pi.dwProcessId, state, image);
            line('x', pi.dwProcessId, ppid, image);
        }
        put_into(pi.hProcess, pi.hThread, pi.dwProcessId, named ? image : "?");
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    /* Until every process in the Job has ended. */
    for (;;) {
        DWORD msg;
        ULONG_PTR key;
        LPOVERLAPPED ov;
        if (!GetQueuedCompletionStatus(port, &msg, &key, &ov, INFINITE))
            break;
        if (msg == JOB_OBJECT_MSG_ACTIVE_PROCESS_ZERO)
            break;
    }
    DWORD code = 127;
    GetExitCodeProcess(pi.hProcess, &code);
    put("n\t-\t-\t-\n", 8);
    CloseHandle(logh);
    return (int)code;
}

#endif
