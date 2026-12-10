"""xxHash64 (XXH64) in pure Python, checked against the official test values."""
M=(1<<64)-1
P1=11400714785074694791;P2=14029467366897019727;P3=1609587929392839161;P4=9650029242287828579;P5=2870177450012600261
def rotl(x,r):return ((x<<r)|(x>>(64-r)))&M
def rnd(acc,inp):acc=(acc+inp*P2)&M;acc=rotl(acc,31);return (acc*P1)&M
def merge(acc,v):v=rnd(0,v);acc^=v;return (acc*P1+P4)&M
def xxh64(data,seed=0):
    n=len(data);p=0
    if n>=32:
        v1=(seed+P1+P2)&M;v2=(seed+P2)&M;v3=seed;v4=(seed-P1)&M
        while p+32<=n:
            v1=rnd(v1,int.from_bytes(data[p:p+8],'little'));v2=rnd(v2,int.from_bytes(data[p+8:p+16],'little'))
            v3=rnd(v3,int.from_bytes(data[p+16:p+24],'little'));v4=rnd(v4,int.from_bytes(data[p+24:p+32],'little'));p+=32
        h=(rotl(v1,1)+rotl(v2,7)+rotl(v3,12)+rotl(v4,18))&M
        for v in(v1,v2,v3,v4):h=merge(h,v)
    else:h=(seed+P5)&M
    h=(h+n)&M
    while p+8<=n:
        k=rnd(0,int.from_bytes(data[p:p+8],'little'));h^=k;h=(rotl(h,27)*P1+P4)&M;p+=8
    if p+4<=n:
        h^=(int.from_bytes(data[p:p+4],'little')*P1)&M;h=(rotl(h,23)*P2+P3)&M;p+=4
    while p<n:
        h^=(data[p]*P5)&M;h=(rotl(h,11)*P1)&M;p+=1
    h^=h>>33;h=(h*P2)&M;h^=h>>29;h=(h*P3)&M;h^=h>>32
    return h
if __name__=='__main__':
    assert xxh64(b'')==0xEF46DB3751D8E999, hex(xxh64(b''))
    assert xxh64(b'a')==0xD24EC4F1A98C6E5B, hex(xxh64(b'a'))
    assert xxh64(b'abc')==0x44BC2CF5AD770999, hex(xxh64(b'abc'))
    print(hex(xxh64(b'Nobody inspects the spammish repetition')), hex(xxh64(bytes(range(100)))))
    print('ok')
