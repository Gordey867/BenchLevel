#!/usr/bin/env python3
"""Save immutable build artifacts outside Git and a source-hash manifest."""
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess

root = Path(__file__).resolve().parents[1]
source = re.search(r'BENCH_SOURCE_ID "([0-9a-f]+)"', (root/'firmware/Platform/build_id.h').read_text())[1]
output = root.parents[2]/'Lab03/Work'/('firmware-'+source)
output.mkdir(exist_ok=True)
files={}
for file in sorted((root/'firmware').rglob('*')):
    if file.is_file() and 'build' not in file.parts and file.name!='build_id.h' and file.suffix in ('.c','.h','.s','.ld'):
        files[str(file.relative_to(root))]=hashlib.sha256(file.read_bytes()).hexdigest()
for name in ('firmware/Makefile','diagram.json','wokwi.toml','tools/run_lab3.py','tools/analyze_lab3.py','tests/test_lab3.c'):
    files[name]=hashlib.sha256((root/name).read_bytes()).hexdigest()
for name in ('firmware.elf','firmware.hex','firmware.bin','firmware.map','firmware.elf.ltrans0.ltrans.su'):
    file=root/'firmware/build'/name
    target=output/name
    if target.exists():
        if target.read_bytes()!=file.read_bytes():
            raise SystemExit(f'Existing snapshot differs: {target}')
    else:
        shutil.copy2(file,target)
    files['firmware/build/'+name]=hashlib.sha256(file.read_bytes()).hexdigest()
manifest={'utc':datetime.now(timezone.utc).isoformat(),'source_id':source,
          'git_base':subprocess.check_output(['git','-C',str(root),'rev-parse','HEAD'],text=True).strip(),
          'files':files,'evidence_kind':'ARM build, not MCU run',
          'command':'docker run --rm --cpus=1 -v "$PWD:/workspace" -w /workspace benchlevel-build:local make -C firmware all',
          'build_flags':'Cortex-M0+ -Os -flto -fstack-usage; 28K code + 4K storage; 12K RAM',
          'snapshot':str(output)}
(output/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2))
(root/'docs/metrics/lab3/build-manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2))
print(output)
