RTOS ?= 0
DIAG ?= 0
DIAG_MODE ?= 0
RTOS_DEFS ?=
IMAGE ?= benchlevel-build:local

.PHONY: image build clean flash monitor test coverage

PLATFORM ?= linux/arm64
QP_BUILD := firmware/build-lab5
QP_RUN = docker run --rm --pull=never --platform $(PLATFORM) -v "$(CURDIR):/base:ro" \
	-v "$(CURDIR)/firmware/App/qp:/lab/firmware" -v "$(CURDIR)/tests/qp:/lab/host" \
	-v "$(CURDIR)/firmware/Middlewares/qpc:/lab/qpc-v8.1.6:ro" \
	-v "$(CURDIR)/$(QP_BUILD):/lab/build" -w /lab $(IMAGE)

.DEFAULT_GOAL := build
.PHONY: baseline-build baseline-test sanitize

build: image
	mkdir -p $(QP_BUILD)
	$(QP_RUN) sh -ec 'python3 firmware/identity.py && make -f firmware/arm.mk -j4'

test: image
	mkdir -p $(QP_BUILD)
	$(QP_RUN) sh host/run.sh

sanitize: test

image:
	docker image inspect $(IMAGE) >/dev/null 2>&1 || docker build --platform $(PLATFORM) -t $(IMAGE) docker

baseline-build: image
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace \
		--user "$(shell id -u):$(shell id -g)" $(IMAGE) \
		make -C firmware RTOS=$(RTOS) DIAG=$(DIAG) DIAG_MODE=$(DIAG_MODE) RTOS_DEFS="$(RTOS_DEFS)" all

clean:
	$(MAKE) -C firmware clean

flash monitor:
	@echo 'VS Code: F1 -> Wokwi: Start Simulator. UART opens inside the simulator.'

baseline-test: image
	python3 tools/check_contracts.py
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace --user "$(shell id -u):$(shell id -g)" $(IMAGE) make -C tests test

coverage: image
	python3 tools/check_contracts.py
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace --user "$(shell id -u):$(shell id -g)" $(IMAGE) make -C tests coverage
