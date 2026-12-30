#!/usr/bin/env python3
"""Finalize an online flow-window CSV by validating, deduplicating and ordering.

Uses temporary SQLite on disk rather than loading all rows into memory.
The original CSV is never modified. Run only after exporter is stopped.
Dedup identity (file, flow_id, subflow_idx) matches the documented contract.
Different payloads with the same identity are treated as an error, not resolved.
"""
import argparse
import csv
import os
import sqlite3
import sys
import tempfile
from pathlib import Path


def expected_columns(n):
    return (['file','category','app','platform','flow_id','subflow_idx','num_packets'] +
            [f'len_{i}' for i in range(1,n+1)] +
            [f'iat_{i}' for i in range(1,n+1)] +
            [f'dir_{i}' for i in range(1,n+1)])


def infer_n(header):
    for n in (8,16,32,64,128):
        if header == expected_columns(n):
            return n
    raise ValueError('Invalid CSV header or N; requires exact ML window contract')


def validate(row,n,line):
    if len(row)!=7+3*n:
        raise ValueError(f'CSV line {line}: expected {7+3*n} columns, got {len(row)}')
    if not row[0] or not row[4].isdigit() or not row[5].isdigit():
        raise ValueError(f'CSV line {line}: missing run ID or invalid flow/window ID')
    if int(row[4]) > 2**64-1 or int(row[5]) > 2**64-1:
        raise ValueError(f'CSV line {line}: flow/window ID exceeds uint64 range')
    if row[6]:
        raise ValueError(f'CSV line {line}: online num_packets must be blank')
    if any(not v.isdigit() or int(v)<1 for v in row[7:7+n]):
        raise ValueError(f'CSV line {line}: invalid packet length')
    for i,v in enumerate(row[7+n:7+2*n]):
        if len(v.split('.'))!=2 or not v.replace('.','').isdigit() or len(v.split('.')[1])!=6:
            raise ValueError(f'CSV line {line}: IAT must be seconds with six fractional digits')
        if i==0 and v!='0.000000':
            raise ValueError(f'CSV line {line}: iat_1 must be 0.000000')
    if any(v not in ('0','1') for v in row[7+2*n:]):
        raise ValueError(f'CSV line {line}: direction must be 0 or 1')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input',required=True,type=Path)
    parser.add_argument('--output',required=True,type=Path)
    args=parser.parse_args()
    if args.input.resolve()==args.output.resolve():
        parser.error('input and output must differ (preserve original evidence)')
    if not args.input.is_file():
        parser.error('input not found')
    args.output.parent.mkdir(parents=True,exist_ok=True)
    dbfd,dbname=tempfile.mkstemp(prefix='.flow_final_',suffix='.sqlite',dir=args.output.parent)
    os.close(dbfd)
    tmpfd,tmpname=tempfile.mkstemp(prefix='.flow_final_',suffix='.csv',dir=args.output.parent)
    os.close(tmpfd)
    conn=None
    try:
        conn=sqlite3.connect(dbname)
        conn.execute('PRAGMA journal_mode=DELETE')
        conn.execute('PRAGMA synchronous=FULL')
        conn.execute('CREATE TABLE packets (run TEXT NOT NULL, fid TEXT NOT NULL, idx TEXT NOT NULL, payload TEXT NOT NULL, PRIMARY KEY(run, fid, idx)) WITHOUT ROWID')
        total=unique=duplicates=0
        with args.input.open('r',newline='',encoding='utf-8') as src:
            reader=csv.reader(src,strict=True)
            header=next(reader)
            n=infer_n(header)
            for line,row in enumerate(reader,2):
                validate(row,n,line)
                total+=1
                # Serialize as proper CSV even when labels become populated.
                import io
                buf=io.StringIO();csv.writer(buf,lineterminator='\n').writerow(row)
                payload=buf.getvalue()
                cur=conn.execute('INSERT OR IGNORE INTO packets VALUES (?,?,?,?)',
                                 (row[0],row[4],row[5],payload))
                if cur.rowcount==1:
                    unique+=1
                else:
                    found=conn.execute('SELECT payload FROM packets WHERE run=? AND fid=? AND idx=?',
                                       (row[0],row[4],row[5])).fetchone()
                    if found is None or found[0]!=payload:
                        raise ValueError(f'CSV line {line}: CONFLICT: same window identity has different payload')
                    duplicates+=1
                if total%20000==0:
                    conn.commit()
        conn.commit()
        with open(tmpname,'w',newline='',encoding='utf-8') as dest:
            writer=csv.writer(dest,lineterminator='\n');writer.writerow(header)
            for (payload,) in conn.execute('SELECT payload FROM packets ORDER BY run, length(fid), fid, length(idx), idx'):
                dest.write(payload)
            dest.flush();os.fsync(dest.fileno())
        conn.close();conn=None
        os.replace(tmpname,args.output)
        parent_fd=os.open(args.output.parent,os.O_RDONLY|os.O_DIRECTORY)
        try:os.fsync(parent_fd)
        finally:os.close(parent_fd)
        print(f'PASS final CSV: input={total} unique={unique} duplicates_removed={duplicates} N={n} output={args.output}')
    finally:
        if conn is not None:conn.close()
        for path in (dbname,tmpname):
            try:os.unlink(path)
            except FileNotFoundError:pass


if __name__=='__main__':
    try:main()
    except (OSError,ValueError,sqlite3.Error,csv.Error) as exc:
        print(f'FAIL finalize_csv: {exc}',file=sys.stderr)
        sys.exit(1)
