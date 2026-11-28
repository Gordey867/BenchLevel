#include "level.h"
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
    const int16_t x[] = {0, 8192, 16384};
    const int16_t z[] = {16384, 14189, 0};
    const int expected[] = {0, 30000, 90000};
    for (unsigned i = 0; i < 3; ++i) {
        Level level;
        level_init(&level, 0);
        level_tick(&level, 0, true, true, 1365);
        for (unsigned n = 0; n < 20; ++n) {
            unsigned now = 30 + n * 50;
            level_tick(&level, now, true, true, 1365);
            level_sample(&level, now, 0, 0, 16384);
        }
        if (!level.calibrated) return 1;
        level_sample(&level, 1030, x[i], 0, z[i]);
        printf("reference=%d measured=%d mdeg\n", expected[i], (int)level.angle_mdeg);
        if (abs((int)level.angle_mdeg - expected[i]) > 10) return 1;
    }
    return 0;
}
