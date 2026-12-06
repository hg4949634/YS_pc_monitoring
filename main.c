#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include "monitor.h"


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
