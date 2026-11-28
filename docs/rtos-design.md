# BenchLevel: кандидат FreeRTOS

Стенд Nucleo-C031C6/48MHz, Ubuntu 24.04, Docker, STM32 HAL, Wokwi. Використано офіційний FreeRTOS-Kernel V11.1.0, GCC/ARM_CM0, heap_4 4608 B. Вихідні файли та ліцензія ядра збережені у firmware/Middlewares/FreeRTOS.

| Задача | Пріоритет | Стек, B | Запуск / призначення |
|---|---:|---:|---|
| plane | 3 | 1024 | 1 tick: ADC, I²C FSM, кнопка, стан, LED; MPU request50ms |
| console | 2 | 1280 | 1 tick: bounded RX, відповіді, STATS, telemetry |
| storage | 1 | 640 | 1 tick: один крок справжнього Flash-протоколу |
| IDLE | 0 | 384 | автоматична задача ядра |

State mutex захищає controller/stable state, media mutex — calibration_store. Console бере state, потім media; storage бере тільки media. Mutex має успадкування пріоритету. ISR зберігають існуючий SPSC RX і периферійні завершення; API задач із ISR не викликається. Схема: IRQ→FSM→plane→state/LED; UART IRQ→RX ring→console→TX; console→media mutex←storage→Flash. Стандартний командний і log інтерфейс збережено; після STATS додано OS/TASK рядки. Політика TX backpressure ще допускає затримку команди під STATS.

HAL має фізичний SysTick1kHz; FreeRTOS отримує кожен tick або кожен десятий у діагностичній100Hz конфігурації. Run-time stats: HALms, resolution1ms; короткі OS costs потребують незалежного VCD. Trace task category: PA8/PA9; tick wrapper PA10. Включено assert, malloc hook, stack checking2, high-watermark. MSP1024B, C heap0B; task/TCB/mutex містяться у heap_4 і не додаються до RAM вдруге.

## Результат ARM-компонування

`make build RTOS=1`: Flash32520B проти28672B, overflow3848B; RAM9288B проти12288B. Повний продукт не має придатного ELF. Це результат оціненого кандидата, не доказ неможливості інших реалізацій. Часові FR, S1/S2/S3 і стеки цього кандидата не виміряні. Дві сторінки сховища і MCU збережені.

`make build` з RTOS=0 зберігає super-loop варіант; існуючий lab3 містить прикладну базу. Виміряний baseline ELF9bd2a08470af183e18386b2763c994dad2050f76f84c59adb1e84287c1f48b09 використовується окремо; повторна збірка відтворила HEX та program bytes, але контейнер ELF відрізняється.

## Окремі досліди ядра

`make build RTOS=1 DIAG=1 DIAG_MODE=0` відтворює інверсію, сповіщення, голодування та вичерпання черги. У Wokwi за 30 повторів UART показав 80 мс з м’ютексом і 280 мс з бінарним семафором. На GPIO шлях task-to-task зайняв 55,5 мкс, від мітки всередині SysTick — 59,5 мкс. Черга на 4 елементи відхилила 96 зі 100 неблокувальних відправлень, додаткова спроба завершилася timeout.

Режими 1–3 порівнюють контрольний стек 512 слів із 96 словами з перевіркою та без. Спостережене використання контрольної задачі становило 372 B. При 384 B хук рівня 2 спрацював, без перевірки задача повернулася з трьома вільними словами. Додатковий ізольований образ з 352 B зупинився з хуком або повернувся з нульовим watermark при вимкненій перевірці. Режим 4 з heap 128 B викликав malloc-failed hook. Режим 5 відтворив діагностичне навантаження при 100 Гц. Продуктові стеки, FR та S3 залишаються невиміряними через помилку компонування.
