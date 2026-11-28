set -eu
mkdir -p host/build
cc -std=c11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -I/base/firmware/App -I/base/firmware/Devices -I/base/firmware/Platform /base/tests/test.c /base/tests/test_lab3.c /base/firmware/App/*.c /base/firmware/Devices/mpu6050.c /base/firmware/Platform/format.c /base/firmware/Platform/clock_track.c -lm -o host/build/domain
./host/build/domain
sh host/build-ao.sh
sh host/build-kernel.sh
sh host/bus-check/run.sh
