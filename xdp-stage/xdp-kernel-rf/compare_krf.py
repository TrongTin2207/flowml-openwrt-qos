"""Doi chieu nhan cua RF trong kernel (krf_dump.csv) voi rf_agent chay thu tren CUNG cua so (agent_krf.log).
Dung: python3 -I compare_krf.py krf_dump.csv agent_krf.log"""
import csv, re, sys
k = {}
for r in csv.DictReader(open(sys.argv[1])):
    key = frozenset([(r['a_ip'], r['a_port']), (r['b_ip'], r['b_port'])]), r['proto']
    k[key] = r
pat = re.compile(r'(\d+\.\d+\.\d+\.\d+):(\d+) <-> (\d+\.\d+\.\d+\.\d+):(\d+) proto=(\d+).*?=> (\w+) p=([\d.]+)')
a = {}
for line in open(sys.argv[2], errors='replace'):
    m = pat.search(line)
    if m:
        a[(frozenset([(m[1], m[2]), (m[3], m[4])]), m[5])] = (m[6], float(m[7]))
both = set(k) & set(a)
same = [x for x in both if k[x]['label'] == a[x][0]]
print(f'kernel: {len(k)} flow, agent: {len(a)} flow, chung: {len(both)}')
if both:
    print(f'nhan trung: {len(same)}/{len(both)} = {100*len(same)/len(both):.2f}%')
    dp = [abs(float(k[x]["p_max"]) - a[x][1]) for x in same]
    print(f'lech xac suat lon nhat (flow cung nhan): {max(dp):.4f}' if dp else '')
    for x in sorted(both - set(same), key=str)[:20]:
        print('  LECH', sorted(x[0]), x[1], 'kernel', k[x]['label'], k[x]['p_max'], 'agent', a[x])
only_k = set(k) - set(a); only_a = set(a) - set(k)
print(f'chi kernel co: {len(only_k)}, chi agent co: {len(only_a)}')
lat = sorted(float(k[x]['classify_us']) for x in k)
if lat:
    print(f'phan loai trong kernel (us): p50 {lat[len(lat)//2]:.1f}  p95 {lat[int(len(lat)*0.95)]:.1f}  max {lat[-1]:.1f}')
