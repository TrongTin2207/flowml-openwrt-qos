#!/usr/bin/env python3
import csv
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'scripts'))
from finalize_csv import expected_columns

with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp);source=root/'raw.csv';output=root/'final.csv'
    head=expected_columns(8)
    def row(index):
        return ['RC_TEST','','','','18446744073709551615',str(index),''] + \
            ['28']*8+['0.000000']+['0.000001']*7+['1','0']*4
    with source.open('w',newline='') as f:
        w=csv.writer(f);w.writerow(head);w.writerow(row(1));w.writerow(row(0));w.writerow(row(1))
    cmd=[sys.executable,str(Path(__file__).resolve().parents[1]/'scripts'/'finalize_csv.py'),
         '--input',str(source),'--output',str(output)]
    p=subprocess.run(cmd,capture_output=True,text=True)
    assert p.returncode==0,(p.stdout,p.stderr)
    assert 'duplicates_removed=1' in p.stdout,p.stdout
    with output.open(newline='') as f:
        records=list(csv.DictReader(f))
    assert [r['subflow_idx'] for r in records]==['0','1'],records
    with source.open('a',newline='') as f:
        bad=row(1);bad[7]='999';csv.writer(f).writerow(bad)
    p=subprocess.run(cmd,capture_output=True,text=True)
    assert p.returncode!=0 and 'CONFLICT' in p.stderr,(p.stdout,p.stderr)
    with output.open(newline='') as f:
        records=list(csv.DictReader(f))
    assert [r['subflow_idx'] for r in records]==['0','1']
    print('PASS final CSV: deterministic ordering, replay dedup, conflict rejection, original preserved')
