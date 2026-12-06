#include "../monitor.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    const char *path = "test_history.csv";
    assert(get_level(CPU, 69.99) == NORMAL);
    assert(get_level(CPU, 70) == CAUTION);
    assert(get_level(CPU, 80) == WARNING);
    assert(get_level(RAM, 85) == WARNING);
    assert(get_level(DISK, 90) == WARNING);
    Stats s[METRIC_COUNT] = {0};
    update_stats(&s[CPU], 20, CPU);
    update_stats(&s[CPU], 80, CPU);
    assert(s[CPU].count == 2 && s[CPU].warnings == 1);
    assert(s[CPU].min == 20 && s[CPU].max == 80 && s[CPU].sum == 100);
    PCStatus pc = {0};
    strcpy(pc.time, "2026-12-01 10:00:00");
    pc.cpu = 20; pc.ram = 60; pc.max_disk = 70;
    assert(save_sample(&pc, path));
    pc.cpu = 80; pc.ram = 90; pc.max_disk = 95;
    assert(save_sample(&pc, path));
    FILE *f = fopen(path, "a"); assert(f);
    fputs("invalid row\n2026-12-01 10:00:00,nan,20,30\n", f);
    fputs("2026-12-01 10:00:00,120,20,30\n", f);
    fclose(f);
    unsigned long skipped;
    assert(read_history(path, s, &skipped));
    assert(skipped == 3 && s[CPU].count == 2);
    assert(s[CPU].min == 20 && s[CPU].max == 80 && s[CPU].sum / s[CPU].count == 50);
    assert(s[RAM].warnings == 1 && s[DISK].warnings == 1);
    remove(path);
    puts("PASS: thresholds, min/max/mean, warnings, CSV append/read, invalid rows");
    return 0;
}
