F := /base/firmware
K := $(F)/Middlewares/FreeRTOS
QP := qpc-v8.1.6
O := build
C := arm-none-eabi-gcc
SRC := $(wildcard firmware/*.c) $(addprefix $(F)/App/,controller.c level.c console.c calibration_store.c) $(F)/Devices/mpu6050.c $(F)/Platform/format.c $(F)/Platform/perf.c $(addprefix $(F)/Core/Src/,stm32c0xx_it.c system_stm32c0xx.c) $(wildcard $(F)/Drivers/STM32C0xx_HAL_Driver/Src/*.c)
SRC += $(K)/tasks.c $(K)/queue.c $(K)/list.c $(K)/portable/GCC/ARM_CM0/port.c $(K)/portable/GCC/ARM_CM0/portasm.c
SRC += $(addprefix $(QP)/src/qf/,qep_hsm.c qf_act.c qf_qact.c qf_time.c qf_dyn.c qf_mem.c) $(QP)/ports/freertos/qf_port.c
INC := firmware $(F)/Platform $(F)/App $(F)/Devices $(F)/Core/Inc $(F)/Drivers/STM32C0xx_HAL_Driver/Inc $(F)/Drivers/CMSIS/Device/ST/STM32C0xx/Include $(F)/Drivers/CMSIS/Include $(K)/include $(K)/portable/GCC/ARM_CM0 $(QP)/include $(QP)/ports/freertos
FLAGS := -mcpu=cortex-m0plus -mthumb -Os -flto -ffunction-sections -fdata-sections -g -Wall -DBENCH_RTOS -DSTM32C031xx -DUSE_HAL_DRIVER $(addprefix -I,$(INC))
OBJ := $(addprefix $(O)/,$(notdir $(SRC:.c=.o))) $(O)/startup.o
vpath %.c $(sort $(dir $(SRC)))
all: $(O)/benchlevel.elf
	arm-none-eabi-objcopy -O ihex $< $(O)/benchlevel.hex
	arm-none-eabi-objcopy -O binary $< $(O)/benchlevel.bin
$(O)/benchlevel.elf: $(OBJ) $(F)/STM32C031C6Tx_RTOS.ld
	$(C) $(FLAGS) $(OBJ) -T$(F)/STM32C031C6Tx_RTOS.ld --specs=nano.specs --specs=nosys.specs -Wl,--gc-sections,--print-memory-usage,-Map=$(O)/benchlevel.map -lm -o $@
$(O)/port.o $(O)/portasm.o: FLAGS += -fno-lto
$(O)/%.o: %.c firmware/arm.mk | $(O)
	$(C) $(FLAGS) -MMD -MP -c $< -o $@
$(O)/startup.o: $(F)/startup_stm32c031xx.s | $(O)
	$(C) -mcpu=cortex-m0plus -mthumb -c $< -o $@
$(O):
	mkdir -p $@
-include $(wildcard $(O)/*.d)
