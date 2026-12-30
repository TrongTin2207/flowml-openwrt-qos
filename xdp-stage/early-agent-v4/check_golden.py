"""So xac suat agent (replay) voi sklearn: phai trung toi sai so lam tron."""
import sys, csv
a = list(csv.reader(open(sys.argv[1])))[1:]; b = list(csv.reader(open(sys.argv[2])))[1:]
assert len(a) == len(b), f"so dong khac: {len(a)} / {len(b)}"
worst = 0.0; same = 0
for x, y in zip(a, b):
    assert x[0].split('.')[0] == y[0] and x[1].split('.')[0] == y[1], (x[:2], y[:2])
    px = [float(v) for v in x[2:]]; py = [float(v) for v in y[2:]]
    worst = max(worst, max(abs(u - v) for u, v in zip(px, py)))
    same += px.index(max(px)) == py.index(max(py))
print(f"golden: {len(a)} su kien, lop trung {same}/{len(a)}, sai lech xac suat lon nhat {worst:.2e}")
sys.exit(0 if same == len(a) and worst < 1e-9 else 1)
