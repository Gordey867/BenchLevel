RTOS ?= 0
DIAG ?= 0
DIAG_MODE ?= 0
RTOS_DEFS ?=
IMAGE ?= benchlevel-build:local

.PHONY: image build clean flash monitor test coverage

image:
	docker build -t $(IMAGE) docker

build: image
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace \
		--user "$(shell id -u):$(shell id -g)" $(IMAGE) \
		make -C firmware RTOS=$(RTOS) DIAG=$(DIAG) DIAG_MODE=$(DIAG_MODE) RTOS_DEFS="$(RTOS_DEFS)" all

clean:
	$(MAKE) -C firmware clean

flash monitor:
	@echo 'VS Code: F1 -> Wokwi: Start Simulator. UART opens inside the simulator.'

test: image
	python3 tools/check_contracts.py
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace --user "$(shell id -u):$(shell id -g)" $(IMAGE) make -C tests test

coverage: image
	python3 tools/check_contracts.py
	docker run --rm -v "$(CURDIR):/workspace" -w /workspace --user "$(shell id -u):$(shell id -g)" $(IMAGE) make -C tests coverage
