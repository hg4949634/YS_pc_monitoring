#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#define PSAPI_VERSION 1
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include "monitor.h"

#define GIB (1024.0 * 1024.0 * 1024.0)
#define MIB (1024.0 * 1024.0)


static unsigned long long to_number(FILETIME t) {
    return ((unsigned long long)t.dwHighDateTime << 32) | t.dwLowDateTime;
}

int measure_cpu(double *result) {
    FILETIME i1, k1, u1, i2, k2, u2;
    if (!GetSystemTimes(&i1, &k1, &u1)) return 0;
    Sleep(1000);
    if (!GetSystemTimes(&i2, &k2, &u2)) return 0;


    if (to_number(i2) < to_number(i1) || to_number(k2) < to_number(k1)
        || to_number(u2) < to_number(u1)) return 0;
    unsigned long long idle = to_number(i2) - to_number(i1);
    unsigned long long total = to_number(k2) - to_number(k1)
                              + to_number(u2) - to_number(u1);
    if (!total || idle > total) return 0;
    *result = 100.0 * (double)(total - idle) / (double)total;
    return 1;
}


static int measure_drives(PCStatus *pc) {
    DWORD mask = GetLogicalDrives();
    if (!mask) return 0;
    for (int i = 0; i < MAX_DRIVES; i++) {
        if (!(mask & (1UL << i))) continue;
        wchar_t root[] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        ULARGE_INTEGER total, available;
        if (!GetDiskFreeSpaceExW(root, &available, &total, NULL)
            || !total.QuadPart || available.QuadPart > total.QuadPart) {
            fprintf(stderr, "Drive %c: unavailable.\n", 'A' + i);
            continue;
        }

        Drive *d = &pc->drives[pc->drive_count++];
        d->letter = (char)('A' + i);
        d->total = (double)total.QuadPart / GIB;
        d->used = (double)(total.QuadPart - available.QuadPart) / GIB;
        d->percent = 100.0 * d->used / d->total;
        if (d->percent > pc->max_disk) pc->max_disk = d->percent;
    }
    return pc->drive_count > 0;
}

int measure_pc(PCStatus *pc) {
    *pc = (PCStatus){0};
    MEMORYSTATUSEX mem = {0};
    mem.dwLength = sizeof(mem);
    if (!measure_cpu(&pc->cpu) || !GlobalMemoryStatusEx(&mem)
        || !mem.ullTotalPhys || mem.ullAvailPhys > mem.ullTotalPhys) return 0;
    pc->ram_total = (double)mem.ullTotalPhys / GIB;
    pc->ram_used = (double)(mem.ullTotalPhys - mem.ullAvailPhys) / GIB;
    pc->ram = 100.0 * pc->ram_used / pc->ram_total;
    if (!measure_drives(pc)) return 0;

    SYSTEMTIME now;
    GetLocalTime(&now);
    snprintf(pc->time, sizeof(pc->time), "%04u-%02u-%02u %02u:%02u:%02u",
             (unsigned)now.wYear, (unsigned)now.wMonth, (unsigned)now.wDay,
             (unsigned)now.wHour, (unsigned)now.wMinute, (unsigned)now.wSecond);
    return 1;
}

void print_system_info(void) {
    unsigned long long sec = GetTickCount64() / 1000;
    printf("\nLogical processors: %lu\n", (unsigned long)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS));
    printf("Uptime: %llu days %02llu:%02llu:%02llu\n", sec / 86400,
           sec / 3600 % 24, sec / 60 % 60, sec % 60);
}

typedef struct {
    DWORD pid;
    DWORD threads;
    SIZE_T bytes;
    wchar_t name[MAX_PATH];
} Process;


static void insert_top(Process top[], int *count, Process p) {
    int pos = 0;
    while (pos < *count && (top[pos].bytes > p.bytes ||
           (top[pos].bytes == p.bytes && top[pos].pid < p.pid))) pos++;
    if (pos == TOP_COUNT) return;
    if (*count < TOP_COUNT) (*count)++;
    for (int i = *count - 1; i > pos; i--) top[i] = top[i - 1];
    top[pos] = p;
}

void print_top_processes(void) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        puts("Process snapshot failed."); return;
    }
    PROCESSENTRY32W entry = {0};
    entry.dwSize = sizeof(entry);
    Process top[TOP_COUNT];
    int count = 0, seen = 0, skipped = 0;
    if (!Process32FirstW(snapshot, &entry)) {
        CloseHandle(snapshot); puts("Process enumeration failed."); return;
    }
    do {
        seen++;

        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!h) { skipped++; continue; }
        PROCESS_MEMORY_COUNTERS mem = {0};
        mem.cb = sizeof(mem);
        BOOL ok = GetProcessMemoryInfo(h, &mem, sizeof(mem));
        CloseHandle(h);
        if (!ok) { skipped++; continue; }
        Process p = {0};
        p.pid = entry.th32ProcessID;
        p.threads = entry.cntThreads;
        p.bytes = mem.WorkingSetSize;
        lstrcpynW(p.name, entry.szExeFile, MAX_PATH);
        insert_top(top, &count, p);
    } while (Process32NextW(snapshot, &entry));
    DWORD end_error = GetLastError();
    CloseHandle(snapshot);
    if (end_error != ERROR_NO_MORE_FILES) puts("Warning: process listing may be incomplete.");
    printf("\n--- TOP %d BY WORKING SET ---\n", count);
    printf("%-5s %-10s %-10s %-12s %s\n", "Rank", "PID", "Threads", "RAM (MiB)", "Process");
    for (int i = 0; i < count; i++) {
        char name[MAX_PATH * 4] = "(unknown)";
        if (!WideCharToMultiByte(CP_UTF8, 0, top[i].name, -1, name, sizeof(name), NULL, NULL))
            lstrcpyA(name, "(unknown)");
        printf("%-5d %-10lu %-10lu %-12.1f %s\n", i + 1,
               (unsigned long)top[i].pid, (unsigned long)top[i].threads,
               (double)top[i].bytes / MIB, name);
    }
    printf("Processes found: %d | Unavailable: %d\n", seen, skipped);
    puts("Working set includes shared memory; it is not exclusive RAM usage.");
}
