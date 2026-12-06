#ifndef MONITOR_H
#define MONITOR_H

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
#endif
