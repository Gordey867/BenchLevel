set -eu
q=qpc-v8.1.6
cc -std=gnu11 -O1 -g -Wall -fsanitize=address,undefined -fno-omit-frame-pointer -DBENCH_HOST -ffunction-sections -Wl,--gc-sections -Ifirmware -I/base/firmware/App -I/base/firmware/Devices -I/base/firmware/Platform -I$q/ports/posix-qv -I$q/include host/machines.c firmware/plane.c firmware/storage.c firmware/terminal.c /base/firmware/App/*.c /base/firmware/Devices/mpu6050.c /base/firmware/Platform/format.c $q/src/qf/*.c $q/ports/posix-qv/qf_port.c -pthread -lm -o host/build/machines
./host/build/machines
