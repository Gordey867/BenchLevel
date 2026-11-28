#!/usr/bin/env python3
"""Summarize live MCU logs and optional VCD; never manufacture missing values."""
import argparse
import bisect
import gzip
import hashlib
import json
from pathlib import Path
import re
import statistics

parser = argparse.ArgumentParser()
parser.add_argument('run', type=Path)
parser.add_argument('--vcd', type=Path)
args = parser.parse_args()
manifest = json.loads((args.run/'manifest.json').read_text())
if manifest.get('origin') != 'live Wokwi RFC2217, no replay or host sensor model':
    raise SystemExit('Unexpected origin; a host simulation cannot be analyzed as an MCU run')
raw = (args.run/'uart.raw').read_bytes()
if hashlib.sha256(raw).hexdigest() != manifest['uart_sha256']:
    raise SystemExit('UART integrity mismatch')
lines = raw.decode(errors='replace').splitlines()

def stats(values):
    if not values:
        return {'n':0,'min':None,'avg':None,'max':None,'p99':None}
    ordered = sorted(values)
    return {'n':len(values),'min':min(values),'avg':statistics.mean(values),'max':max(values),
            'p99':ordered[min(len(ordered)-1, int(len(ordered)*0.99))]}

result = {'origin':manifest['origin'],'manifest':str(args.run/'manifest.json'),
          'firmware_elf_sha256':manifest['firmware.elf_sha256'],'complete':manifest.get('completed',False)}
latencies=[]
for line in lines:
    match=re.search(r'EVT n=(\d+) rx_us=(\d+) act_us=(\d+)',line)
    if match:
        latencies.append((int(match[3])-int(match[2]))&0xFFFFFFFF)
result['command_latency_us']=stats(latencies)
result['stat_rows']=[line for line in lines if line.startswith(('STAT ','SAMPLE ','RESOURCE ','COUNTERS ','NV '))]
result['requirements']={'events_at_least_30':len(latencies)>=30,
                        'S2_mcu_at_least_hour':manifest.get('mcu_elapsed_ms',0)>=3600000 if manifest['scenario']=='S2' else None}
if args.vcd:
    opener=gzip.open if args.vcd.suffix=='.gz' else open
    ids={};edges={};stamp=0;tick_ns=None
    with opener(args.vcd,'rt') as file:
        for line in file:
            match=re.match(r'\$timescale\s+(\d+)\s*(ns|us|ps)\s+\$end',line)
            if match:
                tick_ns=int(match[1])*{'ns':1,'us':1000,'ps':0.001}[match[2]]
            match=re.match(r'\$var wire 1 (\S+) (\S+) \$end',line)
            if match:
                ids[match[1]]=match[2];edges[match[2]]=[]
            if line.startswith('#'):
                stamp=int(line[1:])
            elif line and line[0] in '01' and line[1:].strip() in ids:
                edges[ids[line[1:].strip()]].append((stamp,int(line[0])))
    if tick_ns is None:
        raise SystemExit('Unsupported/missing VCD timescale')
    def pulses(channel):
        start=None;values=[]
        for when,value in edges.get(channel,[]):
            if value: start=when
            elif start is not None:
                values.append((start,when));start=None
        return values
    loop=pulses('D7');flash=pulses('D5')
    result['vcd']={'path':str(args.vcd),'sha256':hashlib.sha256(args.vcd.read_bytes()).hexdigest(),
                   'tick_ns':tick_ns,'last_timestamp_s':stamp*tick_ns/1e9,
                   'loop_body_us':stats([(b-a)*tick_ns/1000 for a,b in loop]),
                   'loop_period_us':stats([(loop[i][0]-loop[i-1][0])*tick_ns/1000 for i in range(1,len(loop))]),
                   'flash_task_us':stats([(b-a)*tick_ns/1000 for a,b in flash])}
    rx=edges.get('D6',[]);times=[t for t,_ in rx];levels=[v for _,v in rx]
    def at(t):
        i=bisect.bisect_right(times,t)-1
        return levels[i] if i>=0 else 1
    # Sample UART from physical VCD edges at the documented 115200 8N1.
    # An initial low value is not an observed start edge. It may be startup idle.
    bit=1e9/115200/tick_ns;newlines=[];busy_until=-1;previous=None
    for t,value in rx:
        if previous==1 and value==0 and t>=busy_until:
            byte=sum(at(t+(1.5+i)*bit)<<i for i in range(8))
            if at(t+9.5*bit)==1:
                if byte==10:newlines.append(t+10*bit)
                busy_until=t+9.9*bit
        previous=value
    reactions=[t for t,_ in edges.get('D4',[])][1:]
    physical=[];during_flash=[]
    for t in reactions:
        i=bisect.bisect_right(newlines,t)-1
        if i<0:continue
        end=newlines[i];physical.append((t-end)*tick_ns/1000)
        if any(a<=end<=b for a,b in flash):during_flash.append((t-end)*tick_ns/1000)
    result['vcd']['rx_stop_to_reaction_us']=stats(physical)
    result['vcd']['events_during_flash_us']=stats(during_flash)
    result['requirements']['at_least_30_during_flash']=len(during_flash)>=30
    result['vcd']['pairing_limit']='nearest preceding RX newline; compare event sequence and raw decode manually under backlog'
(args.run/'analysis.json').write_text(json.dumps(result,ensure_ascii=False,indent=2))
print(json.dumps(result,ensure_ascii=False,indent=2))
