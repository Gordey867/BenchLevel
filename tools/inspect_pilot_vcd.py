#!/usr/bin/env python3
"""Decode own negative pilot captures. These diagnostics do not certify a scenario."""
import bisect
import csv
import gzip
import hashlib
import json
from pathlib import Path
import re
import statistics

ROOT = Path(__file__).resolve().parents[1]
for source in sorted((ROOT/'docs/captures/lab3').glob('pilot-*-negative.vcd.gz')):
    meta = json.loads(source.with_suffix('').with_suffix('.json').read_text())
    raw = gzip.decompress(source.read_bytes())
    assert hashlib.sha256(raw).hexdigest() == meta['raw_vcd_sha256']
    edges = {}; ids = {}; stamp = 0; tick_ns = None
    for line in raw.decode().splitlines():
        m = re.match(r'\$timescale\s+(\d+)\s*(ns|us|ps)\s+\$end', line)
        if m: tick_ns = int(m[1])*{'ns':1,'us':1000,'ps':0.001}[m[2]]
        m = re.match(r'\$var wire 1 (\S+) (\S+) \$end', line)
        if m: ids[m[1]]=m[2]; edges[m[2]]=[]
        if line.startswith('#'): stamp=int(line[1:])
        elif line and line[0] in '01' and line[1:] in ids:
            edges[ids[line[1:]]].append((stamp, int(line[0])))
    assert tick_ns is not None
    result = {'classification':'negative pilot; not S1/S2/S3', 'source':meta['source_id'],
              'raw_vcd_sha256':meta['raw_vcd_sha256'], 'duration_s':stamp*tick_ns/1e9,
              'initial_low_is_not_a_start_edge':True, 'channels':{}}
    prefix = ROOT/'docs/metrics/lab3'/source.name.removesuffix('.vcd.gz')
    for channel in ('D2','D6'):
        changes = edges[channel]; times = [t for t,_ in changes]
        def level(t):
            i = bisect.bisect_right(times,t)-1
            return changes[i][1] if i>=0 else None
        bit=1e9/115200/tick_ns; previous=None; busy=-1; decoded=[]; bad_stops=0
        for t,v in changes:
            if previous==1 and v==0 and t>=busy and t+10*bit<=stamp:
                if level(t+9.5*bit)==1:
                    value=sum(level(t+(1.5+i)*bit)<<i for i in range(8))
                    decoded.append((t*tick_ns/1e9,value));busy=t+9.9*bit
                else: bad_stops+=1
            previous=v
        with Path(str(prefix)+f'-{channel}-bytes.csv').open('w') as f:
            writer=csv.writer(f);writer.writerow(['vcd_start_s','byte_hex','ascii'])
            for t,b in decoded: writer.writerow([f'{t:.9f}',f'{b:02x}',chr(b) if 32<=b<127 else ''])
        text=bytes(b for _,b in decoded).decode(errors='replace')
        Path(str(prefix)+f'-{channel}-complete-decode.txt').write_text(text)
        gaps=[(decoded[i][0]-decoded[i-1][0])*1e6 for i in range(1,len(decoded))]
        result['channels'][channel]={'bytes':len(decoded),'bad_stop_candidates':bad_stops,
                'complete_lines':text.count('\n'),'last_line_complete':text.endswith('\n'),
                'start_gap_us_min':min(gaps) if gaps else None,
                'start_gap_us_max':max(gaps) if gaps else None}
    rises=[t*tick_ns/1e9 for t,v in edges['D7'] if v]
    periods=[(b-a)*1e6 for a,b in zip(rises,rises[1:])]
    result['loop_period_us']={'n':len(periods),'min':min(periods) if periods else None,
          'avg':statistics.mean(periods) if periods else None,'max':max(periods) if periods else None}
    Path(str(prefix)+'-diagnostic.json').write_text(json.dumps(result,indent=2))
    print(source.name, json.dumps(result))
