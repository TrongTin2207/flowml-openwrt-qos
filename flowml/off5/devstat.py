from data5 import *
L = load5(); X, y = L["X"], L["y"]; la = L["last"]; k = la[(L["tot"][la] > 3e6) & (y[la] >= 0)]
d = pd.DataFrame(dict(src=L["src"][k], cls=[CL[c] for c in y[k]], dn=X[k, 161 + 1], up=X[k, 171], ack=X[k, 166]))
print(d.groupby(["src", "cls"]).agg(n=("dn", "size"), dn50=("dn", "median"), dn10=("dn", lambda v: v.quantile(.1)), dn90=("dn", lambda v: v.quantile(.9)), up10=("up", lambda v: v.quantile(.1)), up50=("up", "median"), ack10=("ack", lambda v: v.quantile(.1)), ack50=("ack", "median"), ack90=("ack", lambda v: v.quantile(.9))).round(3).to_string())
