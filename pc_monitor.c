/*
 * GCC: gcc -std=c11 -Wall -Wextra pc_monitor.c -o pc_monitor.exe -lpsapi
 */
#define _WIN32_WINNT 0x0601
#define WIN32_LEAN_AND_MEAN
#define PSAPI_VERSION 1
#include <windows.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>

/* ============================================================
 * 자료형 및 함수 선언
 * ============================================================ */
#define MAX_DRIVES 26
#define TOP_COUNT 10
#define LOG_FILE "monitor_history.csv"

typedef struct {
    char letter;
    double total, used, percent;
} Drive;

typedef struct {
    char time[20];
    double cpu, ram, ram_total, ram_used, max_disk;
    Drive drives[MAX_DRIVES];
    int drive_count;
} PCStatus;

typedef struct {
    unsigned long count, warnings;
    double sum, min, max;
} Stats;

typedef enum { NORMAL, CAUTION, WARNING } Level;

enum { CPU, RAM, DISK, METRIC_COUNT };

int measure_cpu(double *result);
int measure_pc(PCStatus *pc);
void print_system_info(void);
void print_top_processes(void);
Level get_level(int metric, double percent);
const char *level_text(Level level);
void update_stats(Stats *s, double value, int metric);
void print_stats(const Stats s[METRIC_COUNT]);
int save_sample(const PCStatus *pc, const char *path);
int read_history(const char *path, Stats s[METRIC_COUNT], unsigned long *skipped);
void print_pc(const PCStatus *pc);

/* ============================================================
 * Windows API 기반 시스템 정보 수집
 * ============================================================ */
#define GIB (1024.0 * 1024.0 * 1024.0)
#define MIB (1024.0 * 1024.0)

/* FILETIME의 상위/하위 32비트를 하나의 64비트 시간으로 합친다. */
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

/* 삽입 정렬 방식으로 RAM 상위 10개만 유지한다. */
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

/* ============================================================
 * 상태 진단, 통계, CSV 입출력
 * ============================================================ */
static const char *names[] = {"CPU", "RAM", "Highest disk usage"};
/* 기준은 실습용으로 정한 임의의 값이다. */
Level get_level(int metric, double percent) {
    static const double caution[] = {70, 75, 80};
    static const double warning[] = {80, 85, 90};
    if (percent >= warning[metric]) return WARNING;
    if (percent >= caution[metric]) return CAUTION;
    return NORMAL;
}

const char *level_text(Level level) {
    return level == WARNING ? "WARNING" : level == CAUTION ? "CAUTION" : "NORMAL";
}


void update_stats(Stats *s, double value, int metric) {
    if (!s->count || value < s->min) s->min = value;
    if (!s->count || value > s->max) s->max = value;
    s->count++;
    s->sum += value;
    if (get_level(metric, value) == WARNING) s->warnings++;
}

void print_stats(const Stats s[METRIC_COUNT]) {
    printf("\n%-20s %9s %9s %9s %10s\n", "Metric", "Avg (%)", "Min (%)", "Max (%)", "Warnings");
    for (int i = 0; i < METRIC_COUNT; i++) {
        if (!s[i].count) { printf("%-20s No data\n", names[i]); continue; }
        printf("%-20s %9.2f %9.2f %9.2f %10lu\n", names[i],
               s[i].sum / s[i].count, s[i].min, s[i].max, s[i].warnings);
    }
}


static void print_bar(const char *name, double percent, int metric) {
    int filled = (int)(percent / 5.0);
    printf("%-8s [", name);
    for (int i = 0; i < 20; i++) putchar(i < filled ? '#' : '.');
    printf("] %6.2f%%  %s\n", percent, level_text(get_level(metric, percent)));
}

void print_pc(const PCStatus *pc) {
    printf("\n===== PC STATUS | %s =====\n", pc->time);
    print_bar("CPU", pc->cpu, CPU);
    print_bar("RAM", pc->ram, RAM);
    printf("RAM: %.2f / %.2f GiB used (%.2f GiB available)\n", pc->ram_used,
           pc->ram_total, pc->ram_total - pc->ram_used);
    for (int i = 0; i < pc->drive_count; i++) {
        const Drive *d = &pc->drives[i];
        char name[] = "Disk X";
        name[5] = d->letter;
        print_bar(name, d->percent, DISK);
        printf("      %.2f / %.2f GiB used (%.2f GiB free)\n", d->used, d->total, d->total - d->used);
    }
    if (get_level(CPU, pc->cpu) == WARNING) puts("CPU: check sustained load in Task Manager.");
    if (get_level(RAM, pc->ram) == WARNING) puts("RAM: inspect memory-heavy processes (menu 3).");
    if (get_level(DISK, pc->max_disk) == WARNING) puts("Disk: review free space; no files are changed.");
}

int save_sample(const PCStatus *pc, const char *path) {
    FILE *file = fopen(path, "a+");
    if (!file) return 0;
    int ok = 1;
    if (fseek(file, 0, SEEK_END) != 0) ok = 0;
    long size = ok ? ftell(file) : -1;
    if (size < 0) ok = 0;
    if (ok && size == 0 && fprintf(file, "timestamp,cpu,ram,max_disk\n") < 0) ok = 0;
    if (ok && fprintf(file, "%s,%.6f,%.6f,%.6f\n", pc->time, pc->cpu, pc->ram, pc->max_disk) < 0) ok = 0;
    if (fclose(file) != 0) ok = 0;
    return ok;
}

static int valid_percent(double x) { return isfinite(x) && x >= 0 && x <= 100; }


int read_history(const char *path, Stats s[METRIC_COUNT], unsigned long *skipped) {
    FILE *file = fopen(path, "r");
    if (!file) return 0;
    memset(s, 0, sizeof(Stats) * METRIC_COUNT);
    *skipped = 0;
    char line[256];
    while (fgets(line, sizeof(line), file)) {
        if (!strchr(line, '\n') && !feof(file)) {
            int c; while ((c = fgetc(file)) != '\n' && c != EOF) {}
            (*skipped)++; continue;
        }
        if (!strcmp(line, "timestamp,cpu,ram,max_disk\n") ||
            !strcmp(line, "timestamp,cpu,ram,max_disk\r\n")) continue;
        char date[20]; double cpu, ram, disk; char extra;
        if (sscanf(line, "%19[^,],%lf,%lf,%lf %c", date, &cpu, &ram, &disk, &extra) != 4
            || strlen(date) != 19 || !valid_percent(cpu) || !valid_percent(ram) || !valid_percent(disk)) {
            (*skipped)++; continue;
        }
        update_stats(&s[CPU], cpu, CPU);
        update_stats(&s[RAM], ram, RAM);
        update_stats(&s[DISK], disk, DISK);
    }
    int ok = !ferror(file);
    fclose(file);
    return ok;
}

/* ============================================================
 * 사용자 입력, 반복 측정, 메인 메뉴
 * ============================================================ */
/* scanf 대신 한 줄씩 읽어서 잘못된 입력을 처리한다. */
static int input_int(const char *prompt, int low, int high, int *value) {
    char line[80];
    for (;;) {
        printf("%s", prompt); fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) return 0;
        if (!strchr(line, '\n') && !feof(stdin)) {
            int c; while ((c = getchar()) != '\n' && c != EOF) {}
            puts("Input too long."); continue;
        }
        char *end;
        errno = 0;
        long n = strtol(line, &end, 10);
        if (end == line || errno == ERANGE) { puts("Invalid number."); continue; }
        while (isspace((unsigned char)*end)) end++;
        if (*end || n < low || n > high) { puts("Invalid selection."); continue; }
        *value = (int)n; return 1;
    }
}

static void monitor_session(int count) {
    Stats stats[METRIC_COUNT] = {0};
    unsigned long saved = 0;
    for (int i = 0; i < count; i++) {
        PCStatus pc;
        printf("\nMeasuring %d/%d ...\n", i + 1, count);
        if (!measure_pc(&pc)) { puts("Measurement failed; skipped."); continue; }
        print_pc(&pc);
        update_stats(&stats[CPU], pc.cpu, CPU);
        update_stats(&stats[RAM], pc.ram, RAM);
        update_stats(&stats[DISK], pc.max_disk, DISK);
        if (save_sample(&pc, LOG_FILE)) saved++;
        else puts("Could not save CSV record.");
    }
    printf("\nSuccessful samples: %lu / %d | Saved: %lu\n", stats[CPU].count, count, saved);
    print_stats(stats);
}

int main(void) {
    SetConsoleOutputCP(CP_UTF8);
    for (;;) {
        puts("\n========== PC MONITORING 2.0 ==========");
        puts("1. Check current status");
        puts("2. Repeated monitoring and statistics");
        puts("3. Top 10 processes by RAM");
        puts("4. System information");
        puts("5. Analyze CSV history");
        puts("0. Exit");
        int menu;
        if (!input_int("Select: ", 0, 5, &menu) || menu == 0) break;
        switch (menu) {
            case 1: monitor_session(1); break;
            case 2: {
                int count;
                if (!input_int("Number of samples (1-60): ", 1, 60, &count)) return 0;
                monitor_session(count); break;
            }
            case 3: print_top_processes(); break;
            case 4: print_system_info(); break;
            case 5: {
                Stats stats[METRIC_COUNT]; unsigned long skipped;
                if (read_history(LOG_FILE, stats, &skipped)) {
                    printf("History: %lu valid samples, %lu skipped rows\n", stats[CPU].count, skipped);
                    print_stats(stats);
                } else puts("No readable history. Run menu 1 or 2 first.");
                break;
            }
        }
    }
    return 0;
}
