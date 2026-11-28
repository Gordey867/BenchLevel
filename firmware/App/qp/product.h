#ifndef BENCH_PRODUCT_H
#define BENCH_PRODUCT_H
#include "qp_port.h"
#include "controller.h"
#include "console.h"
#include "calibration_store.h"
#ifdef BENCH_HOST
#define BENCH_STACK(name,words)
#define BENCH_NAME(ao,name) ((void)0)
#define BENCH_STACK_ARGS(name) NULL,0
#else
#define BENCH_STACK(name,words) static StackType_t name[words]
#define BENCH_NAME(ao,name) QActive_setAttr(ao,TASK_NAME_ATTR,name)
#define BENCH_STACK_ARGS(name) name,sizeof(name)
#endif
enum Signals { SERVICE=Q_USER_SIG, RX_CHAR, TX_END, COMMAND, REPORT, MEDIA_REQ, MEDIA_REPLY, MEDIA_STEP, START_IO, BUS_IRQ, STATS_ROW, TX_READY };
enum { TASKS=CMD_BAD+1, STACK, QSTAT };
typedef struct {
    QEvt super;
    uint32_t serial, stamp;
    uint16_t command, x, y;
} Input;
typedef struct {
    QEvt super;
    uint32_t serial, stamp;
    unsigned command;
    bool ok;
    CalibrationResult record;
    uint32_t requested_at, sequence, valid, rejected, failures, done, phase, available;
} MediaEvent;
typedef struct {
    QEvt super;
    char text[244];
    uint32_t serial, stamp, acted;
} Output;
extern QActive *const AO_Plane, *const AO_Console, *const AO_Storage;
void plane_start(void);
void console_start(void);
void storage_start(void);
void output_send(Output *out);
uint32_t board_ms(void);
Bus board_bus(void);
void board_bus_service(void);
void board_adc(uint32_t now, bool *valid, uint16_t *value);
bool board_pressed(void);
void board_led(bool on);
void board_measure(bool on);
void board_command_marker(void);
void board_receive(void);
void board_put(uint8_t value,bool last);
uint32_t board_rx_lost(void);
uint32_t board_uart_errors(void);
void board_rx_row(char *out,size_t n);
void board_os_row(char *line,size_t size,unsigned row,unsigned kind);
CalibrationMedia board_media(void);
bool board_media_step(CalibrationStore *s);
#endif
