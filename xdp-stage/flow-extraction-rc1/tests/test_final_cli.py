#!/usr/bin/env python3
"""Final release CLI regression for CIDR bounds and explicit run identification."""
import subprocess
from pathlib import Path
p=Path(__file__).resolve().parents[1]
config=p/'build/configure_flow'
exporter=p/'build/export_windows'
for bad in ('192.168.180.0/0','192.168.180.0/33','abc/24','192.168.180.0/24/1'):
    result=subprocess.run([str(config),'--map','/not/existing','--n','8',
                           '--lan-cidr',bad],capture_output=True,text=True)
    assert result.returncode==2,(bad,result.stderr)
for invalid in ('-1','999999999999','8garbage'):
    result=subprocess.run([str(config),'--map','/not/existing','--n',invalid],
                          capture_output=True,text=True)
    assert result.returncode==2,(invalid,result.stderr)
result=subprocess.run([str(config),'--map','/not/existing','--n','8',
                       '--lan-cidr','192.168.180.0/24'],capture_output=True,text=True)
assert result.returncode==1,(result.returncode,result.stderr)
result=subprocess.run([str(exporter),'--map','/not/existing','--out','/tmp/no.csv','--n','8'],
                      capture_output=True,text=True)
assert result.returncode==2,(result.returncode,result.stderr)
print('PASS release CLI: invalid CIDRs and numbers rejected, valid CIDR parsed, explicit run-id required')
