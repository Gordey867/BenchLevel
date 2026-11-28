#!/bin/sh
set -eu
mkdir -p host/build
sed '/^#include "product.h"/d; /^#include "board.h"/d' firmware/bus.c > host/build/bus-under-test.inc
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -Ihost/build -I/base/firmware/Devices host/bus-check/main.c -o host/build/register-test
./host/build/register-test
cc -std=c11 -Wall -Wextra -Werror -I/base/firmware/App host/bus-check/angles.c /base/firmware/App/level.c -lm -o host/build/angles
./host/build/angles
