from data5 import *
for b,o,_ in LIVE:
    id_,T,tot,now,X=rows(D/f"live/off/{b}.txt","live_"+b); k=np.array([("|41641" in i.rsplit("|",1)[0]) or ("|40000|" in i) for i in id_])&(tot>=15000); u=pd.Series(tot[k]).groupby(id_[k]).first(); print(b,k.sum(),len(u),u.sort_values(ascending=False).head(6).to_dict())
