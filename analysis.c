#include <stdio.h>
#include <math.h>
#include <string.h>
#include "monitor.h"

static const char *names[] = {"CPU", "RAM", "Highest disk usage"};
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
