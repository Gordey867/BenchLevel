set -eu
k=/base/firmware/Middlewares/FreeRTOS
q=qpc-v8.1.6
port=$q/ports/freertos
cc -ffunction-sections -fdata-sections -Wl,--gc-sections -std=gnu11 -O1 -g -Wall -DBENCH_RTOS_HOST -Ihost/rtos -Ifirmware -I/base/firmware/App -I/base/firmware/Devices -I/base/firmware/Platform -I$k/include -I$port -I$q/include host/machines.c firmware/plane.c firmware/storage.c firmware/terminal.c /base/firmware/App/*.c /base/firmware/Devices/mpu6050.c /base/firmware/Platform/format.c $q/src/qf/qep_hsm.c $q/src/qf/qf_act.c $q/src/qf/qf_qact.c $q/src/qf/qf_time.c $q/src/qf/qf_dyn.c $q/src/qf/qf_mem.c $port/qf_port.c $k/tasks.c $k/queue.c $k/list.c host/rtos/port.c host/rtos/utils/wait_for_event.c -pthread -lm -o host/build/kernel
timeout 12s ./host/build/kernel
