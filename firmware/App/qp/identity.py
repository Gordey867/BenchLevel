"""Content ID for the QP/C product overlay and the inputs used from BenchLevel."""
from hashlib import sha256
from pathlib import Path

base = Path('/base/firmware')
source = Path('firmware')
files = [*source.glob('*.c'), *source.glob('*.h'), source/'arm.mk']
files += [*base.glob('App/*.[ch]'), *base.glob('Devices/*.[ch]'),
          *base.glob('Platform/*.h'), base/'Platform/format.c', base/'Platform/perf.c',
          base/'STM32C031C6Tx_RTOS.ld', base/'startup_stm32c031xx.s',
          base/'Core/Src/system_stm32c0xx.c', base/'Core/Src/stm32c0xx_it.c',
          *base.glob('Core/Inc/*.h'), *base.glob('Drivers/**/*.[ch]'),
          *base.glob('Middlewares/FreeRTOS/**/*.[ch]')]
qp = Path('qpc-v8.1.6')
files += [*qp.glob('include/*.h'), *qp.glob('ports/freertos/*.[ch]'), *qp.glob('src/qf/*.c')]
digest = sha256()
for path in sorted(p for p in files if p.name not in ('identity.h', 'build_id.h')):
    digest.update(str(path).encode() + b'\0' + sha256(path.read_bytes()).digest())
out = source/'identity.h'
header = '#define BENCH_HEAD "9df27c1392fa"\n#define BENCH_SOURCE "' + digest.hexdigest()[:16] + '"\n'
if not out.exists() or out.read_text() != header:
    out.write_text(header)
