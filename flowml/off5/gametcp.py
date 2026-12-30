from data5 import *
L = load5(); la = L["last"]; b = pd.Series(L["base"]); gk = set(b[(L["y"] == 1)]); print("game captures", len(gk)); ks = pd.read_csv("/home/user/vnpt/data/fil_relabeling/manifest.csv"); print(list(ks.columns)); X = L["X"]
gapp = set(L["app"][L["y"] == 1]); k = la[(L["y"][la] == 0) & np.isin(L["app"][la], list(gapp)) & (L["T"][la] > 20) & (L["tot"][la] >= 2e4)]
d = pd.DataFrame(dict(app=L["app"][k], id=L["id"][k], T=L["T"][k], kB=L["tot"][k] / 1e3, rate=np.expm1(X[k, 14]), dn=X[k, 11], up=X[k, 10], upshare=X[k, 13], idle=X[k, 15 + 27 + 5], pk_s=(np.expm1(X[k, 6]) + np.expm1(X[k, 8])) / L["T"][k]))
d = d[(d.dn < 700)].sort_values("pk_s", ascending=False); print(len(k), "long Other flows in game captures; small-packet ones:", len(d)); print(d.head(45).round(2).to_string())
print(pd.Series(L["app"][la][L["y"][la] == 1]).value_counts().to_string())
