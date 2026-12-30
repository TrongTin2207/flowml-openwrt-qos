"""probe_flow.py MODEL.fcm ROWS.csv SUBSTR: class probabilities of the rows of one flow, without the class offsets"""
import sys, numpy as np; from swapdiag import load, prob
M = load(sys.argv[1]); R = [l.rstrip("\n").split(",") for l in open(sys.argv[2])]; R = [r for r in R if len(r) == 222 and sys.argv[3] in r[0]]
X = np.array([[float(v) for v in r[2:]] for r in R], "f4"); X[:, [2, 3, 4, 5, 152, 157, 158, 159]] = 0; T = np.array([float(r[1]) for r in R]); P = prob(M, X)
print("offsets", M[0].tolist()); print("age  Other Game RTVideo VStream Voice | up B/pkt, down B/pkt, down bytes/s")
for t, p, x in zip(T, P, X): print(f"{t:6.1f}", p.round(2), round(float(x[10])), round(float(x[11])), round(float(np.expm1(x[14]))))
